// Training+ : a modern training mode on top of the game's own Training (offline only).
//
// Opened with Back (Select) while the Training pause menu is up (a hint is drawn under the pause
// box), or Back alone during the fight (it pauses first). A panel in the game's look with a
// category list on the left and the options on the right (Tekken 8 style):
//   Practice       opponent actions (game setting / stand / jump / CPU / playback / player 2),
//                  neutral guard (none / all / after first hit / random), wake-up / after-block /
//                  after-hit reversal (a recording slot), health and ki per player
//   Transformation player and opponent form, applied by restarting the fight (the game's own loader
//                  loads the forms; ~6 s, no character select)
//   Recording      5 slots, record (player 1's controller drives the dummy), playback once / loop,
//                  random slot; saved in <user data>\training\
//   Position       default / swapped sides, reset now, restart fight
//   Display        info panels (damage, combo, startup and frame advantage measured live), status
// In the fight: Back + X record (1st: control the dummy, 2nd: start, 3rd: stop and save),
// Back + Y play / stop, Back + A reset position, Back + B cancel, Back + LB / RB slot.
//
// Inert outside offline Training (a game session open, any other mode); with the options at their
// defaults the game behaves as before (only the Back tap and the hint are new).
//
// Engine facts used (C:\rex\_training\progress.md):
// - battle 0x841B5130 (+260 bit 0 paused), match request 0x841B5138 (+196 mode, 2 Training; per
//   player 0x50: +0 character, +4 highest form, +6 start form), phase 0x841B5228.
// - Players at 0x84239C10, fighter = [player + 44]: +0x90 position, +1236 hp, +1238 hp max,
//   +1240 hp (copy), +1244 ki, +1246 ki max, +1872 action, +2128 state, +2148 in the air.
// - CPU settings bytes at 0x841B5414: behavior (0 nothing, 1 guard all, 2 guard after the first
//   hit, 3/4 attack, 5 battle, 6 player control), level, ki blast reaction, counter, roll, offense,
//   defense. In player control the dummy's command word is built by the local input task of slot 1
//   (sub_821721D8, hook 0x82172340 through burstlimit_kicharge.cpp): recordings are those words.
//   The words are facing-relative (right = forward for both sides), so no mirroring is needed.
// - Pause menu choice (sub_821DA1B8): 0 Continue, 1 Reset Standing Position, 3 Character Select
//   (calls sub_8224E768(1)); a restart replaces that call by "queue game mode 6" = the fight starts
//   again with the committed settings, the start forms put in by burstlimit_forms.cpp's loader hook.

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include <fmt/format.h>
#include <imgui.h>
#include <nlohmann/json.hpp>
#include <thread>

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/session.h>
#include <rex/ppc.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/overlay/quick_menu.h>

#include "burstlimit_menuart.h"

REXCVAR_DEFINE_BOOL(training_plus, true, "Patches",
                    "Training+: the extended training options (Back in the Training pause menu), recording / "
                    "playback, info panels. Offline Training only.");
REXCVAR_DEFINE_BOOL(training_pause_item, true, "Patches",
                    "Training+: a \"Training+\" entry in the Training pause menu (opens the panel)");
REXCVAR_DEFINE_BOOL(training_probe, false, "Debug", "Training+: log fighter state changes");
REXCVAR_DEFINE_STRING(training_dummy_word, "", "Debug", "Training+ test: the dummy's consumed word (hex)");
REXCVAR_DEFINE_INT32(training_test_on_attack, -1, "Debug",
                     "Training+ test: start training_test_action this many ticks after player 1 starts an attack");
REXCVAR_DEFINE_STRING(training_test_action, "", "Debug",
                      "Training+ test: replaces every built-in action's words (hexword:ticks,hexword:ticks...)");

// burstlimit_forms.cpp
int BurstLimitFormCount(uint32_t character);
const char* BurstLimitFormName(uint32_t character, int form);
void BurstLimitSetStartForm(uint32_t side, uint32_t character, int form);
// burstlimit_stagechange.cpp: Reset Location Ground / Sky.
int32_t BurstLimitStageCurrent();
int32_t BurstLimitStagePartner(int32_t stage);
void BurstLimitStageTrainingTransition(bool on, int32_t target = -1);
std::string BurstLimitStagePostTransition();
// burstlimit_launcher.cpp: the lobby's /v1/rooms answer for this version ("" = no lobby / error).
std::string BurstLimitLobbyRoomsJson(int timeout_ms);
// burstlimit_menusound.cpp: 0 move, 1 confirm, 2 back, 3 not possible, 5 open, 6 close.
void BurstLimitPlayMenuSound(int sound);

REX_EXTERN(__imp__sub_8224E768);
REX_EXTERN(__imp__sub_821DA1B8);
REX_EXTERN(__imp__sub_821DD248);
REX_EXTERN(__imp__sub_82141F20);
REX_EXTERN(sub_82232AD8);
REX_EXTERN(__imp__sub_82181A08);
REX_EXTERN(__imp__sub_82181AE0);
REX_EXTERN(sub_8217C690);  // Reset Standing Position (the pause menu's choice 1)  // queue game mode r3 (6 = start the battle with the committed settings)

namespace {

// ------------------------------------------------------------------ addresses
constexpr uint32_t kBattlePointer = 0x841B5130;
constexpr uint32_t kRequestPointer = 0x841B5138;
constexpr uint32_t kPhase = 0x841B5228;
constexpr uint32_t kPlayers = 0x84239C10;
constexpr uint32_t kCpuSettings = 0x841B5414;
constexpr uint32_t kCpuSettingsSize = 7;
constexpr uint32_t kPauseObject = 0x8423DC98;
// The pause menu's Training+ entry (see sub_821DD248 below): its texts and its choice.
constexpr uint32_t kPauseText = 0x7F0, kPauseHelp = 0x7F1;
constexpr int kPauseChoicePlus = 0x63;
constexpr uint32_t kPads = 0x8413F5F0;
constexpr uint32_t kPadSize = 212;
constexpr uint32_t kSlotTable = 0x8424DB58 + 28;

constexpr uint32_t kFighterPos = 0x90;
constexpr uint32_t kFighterHp = 1236;
constexpr uint32_t kFighterHpMax = 1238;
constexpr uint32_t kFighterHp2 = 1240;
constexpr uint32_t kFighterKi = 1244;
constexpr uint32_t kFighterKiMax = 1246;
// The gray stun gauge above the health bar (float, 0..1000; measured 2026-12-08: ~3-15 per jab, slow decay,
// the fighter is stunned when it is full).
constexpr uint32_t kFighterStun = 0x4E0;
constexpr uint32_t kFighterAction = 1872;
constexpr uint32_t kFighterForm = 1202;  // s16, the form the fighter is in now
constexpr uint32_t kFighterState = 2128;
constexpr uint32_t kFighterAir = 2148;
constexpr uint32_t kFighterYaw = 0x458;  // s32 (s16 angle), copy at +0x45C

constexpr uint8_t kBehaviorNothing = 0, kBehaviorGuardAll = 1, kBehaviorGuardAfterHit = 2,
                  kBehaviorBattle = 5, kBehaviorPlayer = 6;

// XInput buttons.
constexpr uint16_t kPadUp = 0x0001, kPadDown = 0x0002, kPadLeft = 0x0004, kPadRight = 0x0008,
                   kPadStart = 0x0010, kPadBack = 0x0020, kPadLB = 0x0100, kPadRB = 0x0200,
                   kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadY = 0x8000;
// Player types (match request entry +8, battle +0x58 for player 2, the input object +156, the player
// object +4): 3 CPU / dummy, 1 second player. The pause menu's Player Control sets 1 in all four.
constexpr uint32_t kInputObject = 0x841B4F90;  // the local input task's object (two 80-byte halves)
constexpr uint32_t kTypeHuman = 1, kTypeCpu = 3;

// Command word horizontal bits (sub_821706B0 / sub_82170480, measured 2026-12-01): 46 / 48 and 32 / 34 are
// "away from / toward the opponent" (the input task builds them from the stick / D-pad and where the opponent
// is on screen: player 1 on the left side pressing left gives 46, on the right side 48); 58 / 60 are the raw
// D-pad left / right. For the dummy, player 1's toward / away is the other way round, so 46 <-> 48 and
// 32 <-> 34 are swapped; the raw D-pad stays as pressed. Up / down are not changed.
uint64_t MirrorHorizontal(uint64_t w) {
  auto swap = [&w](int a, int b) {
    const uint64_t ba = (w >> a) & 1, bb = (w >> b) & 1;
    w &= ~((1ull << a) | (1ull << b));
    w |= (ba << b) | (bb << a);
  };
  swap(46, 48);
  swap(32, 34);
  return w;
}

constexpr int kSlots = 5;

// Built-in dummy actions (Opponent Actions "Repeat Action" and the reversals), as command-word sequences in
// the dummy's own (opponent-relative) bits. Measured on player 1 (2026-12-01): up / down tap = side step
// (states 4 / 5), up / down double tap = side dash (12-13 / 14-15), forward double tap = dash (8-9), back
// double tap = back dash (10-11), B + RT = Mega Crush (action 1160), Y + RT = Heavy Smash (1098), LB = Aura
// Spark (state 40). Teleports (measured 2026-12-01, the manual's "Vanishing Move"): only in Aura Spark mode
// (fighter +0xC1C != 0 while it lasts; LB with a full Ki gauge enters it, LB with less charges Ki): LB alone =
// teleport behind the opponent and strike (state 41 action 390, then an attack 27 / 396), LB + left / right =
// teleport behind without the attack (41 / 390, then free). Up / down with LB strike too.
constexpr uint64_t kWFwd = 0x1001000000000000ull, kWBack = 0x0400400000000000ull, kWUp = 0x2002002000000000ull,
                   kWDown = 0x0800801000000000ull, kWMegaCrush = 0x0050044000000000ull,
                   kWHeavySmash = 0x0060084000000000ull, kWAuraSpark = 0x0200200000000000ull;
struct Action {
  const char* name;
  std::vector<std::pair<uint64_t, int>> steps;  // word, ticks
};
const std::vector<Action>& Actions() {
  static const std::vector<Action> actions = {
      {"Mega Crush", {{kWMegaCrush, 6}, {0, 4}}},
      {"Heavy Smash", {{kWHeavySmash, 6}, {0, 4}}},
      {"Aura Spark", {{0, 2}, {kWAuraSpark, 6}, {0, 4}}},  // (2 free ticks first: from the guard stance LB alone did nothing)
      {"Side Step Up", {{kWUp, 4}, {0, 6}}},
      {"Side Step Down", {{kWDown, 4}, {0, 6}}},
      {"Side Dash Up", {{kWUp, 4}, {0, 3}, {kWUp, 4}, {0, 6}}},
      {"Side Dash Down", {{kWDown, 4}, {0, 3}, {kWDown, 4}, {0, 6}}},
      {"Dash Forward", {{kWFwd, 4}, {0, 3}, {kWFwd, 4}, {0, 6}}},
      {"Back Dash", {{kWBack, 4}, {0, 3}, {kWBack, 4}, {0, 6}}},
      {"Teleport", {{kWAuraSpark | kWBack, 4}, {0, 6}}},
      {"Teleport + Attack", {{kWAuraSpark, 4}, {0, 6}}},
  };
  return actions;
}
int ActionCount() { return int(Actions().size()); }
constexpr int kActTeleport = 9, kActTeleportAttack = 10, kActAuraSpark = 2;
constexpr uint32_t kFighterAuraMode = 0xC1C;  // != 0 while the fighter is in Aura Spark mode
std::vector<uint64_t> ActionWords(int index) {
  std::vector<uint64_t> words;
  if (const std::string& test = REXCVAR_GET(training_test_action); !test.empty()) {
    size_t at = 0;
    while (at < test.size()) {
      size_t end = test.find(',', at);
      if (end == std::string::npos) end = test.size();
      const std::string item = test.substr(at, end - at);
      const size_t colon = item.find(':');
      const uint64_t w = std::strtoull(item.c_str(), nullptr, 16);
      const int n = colon == std::string::npos ? 1 : std::atoi(item.c_str() + colon + 1);
      words.insert(words.end(), size_t(std::clamp(n, 1, 600)), w);
      at = end + 1;
    }
    return words;
  }
  if (index < 0 || index >= ActionCount()) return words;
  for (const auto& [w, n] : Actions()[size_t(index)].steps) words.insert(words.end(), size_t(n), w);
  return words;
}
// Reversal / playback choice values: 0 off, 1-5 slot, 6 random slot, 7 + i action i.
constexpr int kChoiceAction = kSlots + 2;
int ChoiceCount() { return kChoiceAction + ActionCount(); }
// Playback "slot" of an action (its words in g_action_words).
constexpr int kActionSlot = 1000;
constexpr size_t kMaxRecordTicks = 60 * 20;  // 20 s
// Frame disadvantage on block at which the panels say "Punishable": the fastest move measured, Goku's X jab,
// starts in 7 frames (7F, +6 on hit, +0 on block; progress.md), so at -7 or worse a jab hits first.
constexpr int kPunish = 7;

// ------------------------------------------------------------------ settings
enum OppAction { kOppGame, kOppStand, kOppRepeat, kOppCpu, kOppPlayback, kOppCount };
enum Guard { kGuardGame, kGuardNone, kGuardAll, kGuardAfterHit, kGuardRandom, kGuardCount };
enum Gauge { kGaugeNormal, kGaugeInfinite, kGaugeCount };

struct Settings {
  std::atomic<int> opp_action{kOppGame};
  std::atomic<int> guard{kGuardGame};
  std::atomic<int> wake_slot{0};  // 0 off, 1-5 slot, 6 random
  std::atomic<int> block_slot{0};
  std::atomic<int> hit_slot{0};
  std::atomic<int> hit_n{0};      // Action After Hit: 0 on recovery, 1-5 at that hit of a combo, 6 random 1-5
  std::atomic<int> opp_move{0};   // Repeat Action: the action
  std::atomic<int> hp[2] = {kGaugeNormal, kGaugeNormal};
  std::atomic<int> ki[2] = {kGaugeNormal, kGaugeNormal};
  std::atomic<int> stun[2] = {0, 0};  // Stun Gauge: 0 normal, 1 never stun (the gauge kept empty)
  std::atomic<int> form[2] = {0, 0};
  std::atomic<int> slot{1};       // the recording slot 1-5
  std::atomic<int> play_slot{0};  // 0 = the recording slot, 1 = random
  std::atomic<int> play_loop{0};  // 0 once, 1 loop
  std::atomic<int> swapped{0};
  std::atomic<int> reset_loc{0};  // Reset Location: 0 current, 1 ground, 2 sky
  std::atomic<int> info{3};       // 0 off, 1 player, 2 opponent, 3 both
  std::atomic<int> frames{1};
  std::atomic<int> hud{1};
  std::atomic<int> online_watch{0};  // Online Rooms: 0 off, 1 watch the lobby's open rooms while training
};
Settings g_set;

std::filesystem::path g_dir;  // <user data>\training
std::mutex g_file_mutex;

// ------------------------------------------------------------------ recordings
std::mutex g_rec_mutex;
std::array<std::vector<uint64_t>, kSlots> g_recs;  // under g_rec_mutex

enum class RecState { kIdle, kControl, kRecording };
std::atomic<int> g_rec_state{int(RecState::kIdle)};
std::vector<uint64_t> g_rec_buffer;  // game thread
std::atomic<uint64_t> g_p1_word{0};
std::atomic<int> g_rec_ticks{0};

struct Playback {
  bool active = false;
  int slot = 0;  // 0-4
  size_t index = 0;
  size_t length = 0;
  bool loop = false;
};
Playback g_play;  // game thread
std::vector<uint64_t> g_action_words;  // game thread: the action being played (slot kActionSlot)
std::atomic<int> g_play_action_shown{-1};
std::atomic<int> g_play_slot_shown{-1};
std::atomic<bool> g_play_random_shown{false};  // the slot playing was picked by Playback Slot: Random
std::atomic<int> g_play_tick_shown{0};
std::atomic<int> g_play_len_shown{0};

// ------------------------------------------------------------------ requests
std::atomic<bool> g_req_record{false};
std::atomic<bool> g_req_play{false};
// Per player: the start form an instant reset keeps (0 = the game's own way, back to the base form).
std::atomic<int> g_keep_form[2] = {0, 0};
std::atomic<bool> g_req_reset{false};
std::atomic<bool> g_req_restart{false};
std::atomic<bool> g_req_save{false};
std::atomic<bool> g_req_save_settings{false};  // settings.txt only (a slot picked with Back + LB / RB)
std::atomic<bool> g_open_panel{false};
std::atomic<bool> g_plus_reopen{false};  // the pause menu's Training+ entry was picked
std::atomic<bool> g_panel_open{false};
// When the panel last closed: the Back that closed it must not open it again when it's released.
std::atomic<int64_t> g_panel_closed_ms{0};
std::atomic<bool> g_paused_menu{false};
std::atomic<int64_t> g_notice_until{0};
std::mutex g_notice_mutex;
std::string g_notice;
std::atomic<bool> g_restart_armed{false};
std::atomic<int> g_force_choice{-100};
std::atomic<bool> g_force_applied{false};
std::atomic<int64_t> g_force_set_ms{0};  // when a choice was forced (dropped after 8 s)

// ------------------------------------------------------------------ live info
struct SideInfo {
  int total_damage = 0;
  int combo_damage = 0;
  int max_combo_damage = 0;
  int combo_hits = 0;
  int def_max_hp = 3000;
  int startup = -1;
  int advantage = 0;
  bool advantage_valid = false;
  bool advantage_block = false;
  int state = 0;
  bool air = false;
  // The fighter's last defense, from its own side: what it did (Guard / Hit / Evade / Aura Guard) and the
  // frames it got back (+ = it could act first).
  const char* def_context = nullptr;
  int def_advantage = 0;
  bool def_approx = false;
  // The last attack's hit properties (Guard Break / Launch / Knockdown / Hit Stun / Blocked; ~ = a string).
  std::string props;
};
std::mutex g_info_mutex;
SideInfo g_info[2];
float g_distance = 0.0f;
bool g_info_valid = false;
std::atomic<int> g_chars[2] = {0, 0};
std::atomic<int> g_max_form[2] = {0, 0};

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

void Notice(std::string text, int ms = 1800) {
  std::lock_guard<std::mutex> lock(g_notice_mutex);
  g_notice = std::move(text);
  g_notice_until.store(NowMs() + ms);
}

rex::memory::Memory* Mem() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}
rex::input::InputSystem* Input() {
  auto* rt = rex::Runtime::instance();
  return rt ? static_cast<rex::input::InputSystem*>(rt->input_system()) : nullptr;
}

bool Readable(rex::memory::Memory* memory, uint32_t address, uint32_t size) {
  if (address < 0x10000) {
    return false;
  }
  auto* heap = memory->LookupHeap(address);
  rex::memory::HeapAllocationInfo info = {};
  return heap && heap->QueryRegionInfo(address, &info) &&
         (info.state & rex::memory::kMemoryAllocationCommit) &&
         uint64_t(address) + size <= uint64_t(info.base_address) + info.region_size;
}
template <typename T>
T Load(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<T>(m->TranslateVirtual<uint8_t*>(a));
}
template <typename T>
void Store(rex::memory::Memory* m, uint32_t a, T v) {
  rex::memory::store_and_swap<T>(m->TranslateVirtual<uint8_t*>(a), v);
}
float LoadF(rex::memory::Memory* m, uint32_t a) {
  const uint32_t u = Load<uint32_t>(m, a);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
void StoreF(rex::memory::Memory* m, uint32_t a, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  Store<uint32_t>(m, a, u);
}

// Offline Training with a battle up.
bool InTraining(rex::memory::Memory* m) {
  if (!m || !REXCVAR_GET(training_plus) || rex::net::IsGameSessionOpen()) {
    return false;
  }
  const uint32_t battle = Load<uint32_t>(m, kBattlePointer);
  const uint32_t request = Load<uint32_t>(m, kRequestPointer);
  if (!battle || !request || !Readable(m, request, 0xD0) || !Readable(m, battle, 0x300)) {
    return false;
  }
  return Load<uint32_t>(m, request + 196) == 2;
}

uint32_t Fighter(rex::memory::Memory* m, int p) {
  const uint32_t player = Load<uint32_t>(m, kPlayers + uint32_t(p) * 4);
  if (!player || !Readable(m, player + 44, 4)) {
    return 0;
  }
  const uint32_t f = Load<uint32_t>(m, player + 44);
  return (f && Readable(m, f, 0xE00)) ? f : 0;
}

bool Paused(rex::memory::Memory* m) {
  const uint32_t battle = Load<uint32_t>(m, kBattlePointer);
  return battle && Readable(m, battle + 260, 4) && (Load<uint32_t>(m, battle + 260) & 1);
}
bool PauseMenuOpen(rex::memory::Memory* m) {
  return Load<uint32_t>(m, kPauseObject + 956) == 2;
}

using Pad = rex::input::X_INPUT_GAMEPAD;
// Player 1's real controller (the host's view, not what the guest is shown), with test injections.
Pad HostPad() {
  Pad pad = {};
  rex::input::X_INPUT_STATE st = {};
  if (auto* in = Input(); in && in->GetStateForUI(0, &st) == rex::X_RESULT(0)) {
    pad = st.gamepad;
  }
  return pad;
}

// States a fighter can act from (measured: 0 neutral, 1 guard stance, 2/3 walking, 6/7 moving
// forward / back, 52 taunt).
bool Actionable(int state) {
  return state == 0 || state == 1 || state == 2 || state == 3 || state == 6 || state == 7 || state == 52;
}
bool HitState(int state) { return state >= 29 && state <= 37; }  // 29 / 30: hit by a ki blast
bool BlockState(int state) { return state == 38; }

const char* StatusName(int state, bool air) {
  if (state == 31 || state == 32) return "Knockdown";
  if (state >= 33 && state <= 36) return "Launched";
  if (state == 37) return air ? "Hit (Airborne)" : "Hit";
  if (state == 38) return "Blocking";
  if (state == 1) return "Guard";
  if (Actionable(state)) return air ? "Airborne" : "Standing";
  return air ? "Attacking (Air)" : "Attacking / Moving";
}

// ------------------------------------------------------------------ files
void SaveSettingsFile() {
  if (g_dir.empty()) return;
  std::lock_guard<std::mutex> lock(g_file_mutex);
  std::error_code ec;
  std::filesystem::create_directories(g_dir, ec);
  std::ofstream f(g_dir / "settings.txt", std::ios::trunc);
  if (!f) return;
  f << "opp_action=" << g_set.opp_action << "\nguard=" << g_set.guard << "\nwake_slot=" << g_set.wake_slot
    << "\nblock_slot=" << g_set.block_slot << "\nhit_slot=" << g_set.hit_slot << "\nhit_n=" << g_set.hit_n
    << "\nopp_move=" << g_set.opp_move << "\nhp0=" << g_set.hp[0]
    << "\nhp1=" << g_set.hp[1] << "\nki0=" << g_set.ki[0] << "\nki1=" << g_set.ki[1]
    << "\nslot=" << g_set.slot << "\nplay_slot=" << g_set.play_slot << "\nplay_loop=" << g_set.play_loop
    << "\nswapped=" << g_set.swapped << "\nreset_loc=" << g_set.reset_loc << "\ninfo=" << g_set.info << "\nframes=" << g_set.frames
    << "\nhud=" << g_set.hud << "\nonline_watch=" << g_set.online_watch << "\nstun0=" << g_set.stun[0]
    << "\nstun1=" << g_set.stun[1] << "\n";
}

// One "key=value" settings line (the settings file, and the training_set test command).
void ApplySettingLine(const std::string& line) {
  auto set = [](std::atomic<int>& a, int v, int lo, int hi) { a.store(std::clamp(v, lo, hi)); };
  {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) return;
    const std::string k = line.substr(0, eq);
    const int v = std::atoi(line.c_str() + eq + 1);
    if (k == "opp_action") set(g_set.opp_action, v, 0, kOppCount - 1);
    else if (k == "guard") set(g_set.guard, v, 0, kGuardCount - 1);
    else if (k == "wake_slot") set(g_set.wake_slot, v, 0, ChoiceCount() - 1);
    else if (k == "block_slot") set(g_set.block_slot, v, 0, ChoiceCount() - 1);
    else if (k == "hit_slot") set(g_set.hit_slot, v, 0, ChoiceCount() - 1);
    else if (k == "hit_n") set(g_set.hit_n, v, 0, 6);
    else if (k == "opp_move") set(g_set.opp_move, v, 0, ActionCount() - 1);
    else if (k == "hp0") set(g_set.hp[0], v, 0, kGaugeCount - 1);
    else if (k == "hp1") set(g_set.hp[1], v, 0, kGaugeCount - 1);
    else if (k == "ki0") set(g_set.ki[0], v, 0, kGaugeCount - 1);
    else if (k == "ki1") set(g_set.ki[1], v, 0, kGaugeCount - 1);
    else if (k == "stun0") set(g_set.stun[0], v, 0, 1);
    else if (k == "stun1") set(g_set.stun[1], v, 0, 1);
    else if (k == "slot") set(g_set.slot, v, 1, kSlots);
    else if (k == "play_slot") set(g_set.play_slot, v, 0, 1);
    else if (k == "play_loop") set(g_set.play_loop, v, 0, 1);
    else if (k == "swapped") set(g_set.swapped, v, 0, 1);
    else if (k == "reset_loc") set(g_set.reset_loc, v, 0, 2);
    else if (k == "info") set(g_set.info, v, 0, 3);
    else if (k == "frames") set(g_set.frames, v, 0, 1);
    else if (k == "hud") set(g_set.hud, v, 0, 1);
    else if (k == "online_watch") set(g_set.online_watch, v, 0, 1);
    else if (k == "test_form0") set(g_set.form[0], v, 0, 7);  // (training_set only: the next restart's forms)
    else if (k == "test_form1") set(g_set.form[1], v, 0, 7);
  }
}

void LoadSettingsFile() {
  std::ifstream f(g_dir / "settings.txt");
  std::string line;
  bool has_opp_move = false;
  bool any = false;
  while (std::getline(f, line)) {
    ApplySettingLine(line);
    any = true;
    has_opp_move |= line.rfind("opp_move=", 0) == 0;
  }
  // A settings file from 0.8.3 (no opp_move line yet): its Opponent Actions 2 was "Jump", now "Repeat Action"
  // (Mega Crush every 1.5 s) - Stand instead.
  if (any && !has_opp_move && g_set.opp_action.load() == kOppRepeat) {
    g_set.opp_action.store(kOppStand);
    REXLOG_INFO("[Training] settings from 0.8.3: Opponent Actions Jump (removed) -> Stand");
  }
}

constexpr uint32_t kRecMagic = 0x52544C42;  // "BLTR"

void SaveRecording(int slot) {
  if (g_dir.empty() || slot < 0 || slot >= kSlots) return;
  std::vector<uint64_t> words;
  {
    std::lock_guard<std::mutex> lock(g_rec_mutex);
    words = g_recs[size_t(slot)];
  }
  std::lock_guard<std::mutex> lock(g_file_mutex);
  std::error_code ec;
  std::filesystem::create_directories(g_dir, ec);
  const auto path = g_dir / fmt::format("slot{}.rec", slot + 1);
  if (words.empty()) {
    std::filesystem::remove(path, ec);
    return;
  }
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  const uint32_t header[3] = {kRecMagic, 3, uint32_t(words.size())};
  f.write(reinterpret_cast<const char*>(header), sizeof(header));
  f.write(reinterpret_cast<const char*>(words.data()), std::streamsize(words.size() * 8));
  REXLOG_INFO("[Training] slot {} written ({} ticks) to {}", slot + 1, words.size(), path.string());
}

void LoadRecordings() {
  for (int s = 0; s < kSlots; ++s) {
    std::ifstream f(g_dir / fmt::format("slot{}.rec", s + 1), std::ios::binary);
    uint32_t header[3] = {};
    if (!f.read(reinterpret_cast<char*>(header), sizeof(header)) || header[0] != kRecMagic || header[1] != 3 ||
        header[2] > kMaxRecordTicks) {
      continue;
    }
    std::vector<uint64_t> words(header[2]);
    if (f.read(reinterpret_cast<char*>(words.data()), std::streamsize(words.size() * 8))) {
      std::lock_guard<std::mutex> lock(g_rec_mutex);
      g_recs[size_t(s)] = std::move(words);
    }
  }
}

size_t RecordingLength(int slot) {
  std::lock_guard<std::mutex> lock(g_rec_mutex);
  return (slot >= 0 && slot < kSlots) ? g_recs[size_t(slot)].size() : 0;
}

// ------------------------------------------------------------------ online watch
// Training while waiting for an online match: with Online Rooms on, a worker reads the lobby's open rooms of
// this version (GET /v1/rooms, what the start screen shows; read only, no lobby socket, no session) every
// 10 s while Training+ is up, shows them at the top, and announces a new one ("Pause > Main Menu > Online
// to join"). The match itself still goes through the game's own Player Match screens.
struct OnlineWatch {
  bool valid = false;   // a successful read
  bool error = false;   // the last read failed
  int online = 0, open = 0;
  std::vector<std::string> hosts;  // open listed rooms of this version (their hosts)
};
std::mutex g_online_mutex;
OnlineWatch g_online;
std::atomic<bool> g_online_active{false};  // Training+ is up (set by the game thread)
std::atomic<bool> g_online_thread{false};

void OnlineWatchThread() {
  std::vector<std::string> seen;
  bool first = true;
  int64_t next = 0;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    if (!g_online_active.load() || !g_set.online_watch.load()) {
      first = true;  // a new watch: the rooms already open aren't "new"
      next = 0;
      continue;
    }
    if (NowMs() < next) continue;
    next = NowMs() + 10000;
    const std::string body = BurstLimitLobbyRoomsJson(5000);
    OnlineWatch w;
    try {
      const nlohmann::json j = nlohmann::json::parse(body);
      w.valid = true;
      w.online = j.value("online_version", 0);
      w.open = 0;
      for (const auto& room : j.value("rooms", nlohmann::json::array())) {
        if (!room.is_object() || room.value("players", 1) >= room.value("max", 2)) continue;
        ++w.open;
        w.hosts.push_back(room.value("host", std::string("?")));
      }
    } catch (...) {
      w.error = true;
    }
    if (w.valid) {
      for (const std::string& h : w.hosts) {
        if (!first && std::find(seen.begin(), seen.end(), h) == seen.end()) {
          Notice(fmt::format("Online: {} opened a room - Pause > Main Menu > Online to join", h), 6000);
          BurstLimitPlayMenuSound(5);
          REXLOG_INFO("[Training] online watch: new room by {}", h);
        }
      }
      seen = w.hosts;
      first = false;
    }
    std::lock_guard<std::mutex> lock(g_online_mutex);
    if (w.valid || !g_online.valid) g_online = w;
    else g_online.error = true;
  }
}

// ------------------------------------------------------------------ game thread
struct Measure {
  int64_t attack_start = -1;  // tick the attacker left a free state
  int64_t contact = -1;       // tick of the last contact
  bool contact_block = false;
  bool waiting = false;       // after a contact, until both are free
  int64_t att_free = -1, def_free = -1;
  int startup = -1;
  bool evaded = false;       // the defender stepped / dashed during this attack
  bool aura_guard = false;   // the defender was in Aura Spark (state 40) at the contact
  int contacts = 0;          // contacts of this attack (a string: the reading is for the last one)
  // Hit properties, from the defender's reaction (measured 2026-12-01): a hit while it was guarding (guard
  // stance 1 / block 38 just before) = Guard Break (Heavy Smash Y + RT: guard 1 -> hit 37); launched states
  // 33-36 = Launch (LT, Mega Crush); down state 31 before it is free again = Knockdown (Y smash, Mega Crush).
  int def_guard_state = 0;   // the defender's last state that wasn't a hit state, during this attack
  bool guard_break = false, launch = false, knockdown = false, any_hit = false, any_block = false;
};

struct GameState {
  uint32_t battle = 0;
  bool active = false;
  uint16_t last_buttons = 0;
  bool back_down = false;
  bool back_combo_used = false;
  int prev_state[2] = {0, 0};
  int prev_action[2] = {0, 0};
  int prev_hp[2] = {-1, -1};
  int64_t tick = 0;      // unpaused fight ticks
  int64_t tick_any = 0;  // every Training tick
  int game_behavior = -1;
  int written_behavior = -1;
  int guard_neutral_ticks = 0;
  int random_guard = 0;
  int64_t aura_prep_tick = -1000;  // the last automatic Aura Spark for a teleport action
  std::mt19937 rng{12345};
  bool restore_cpu = false;    // a restart is on its way
  int restore_ready = 0;       // the new fight is loaded: restore (at READY? and again at FIGHT!)
  uint8_t saved_cpu[kCpuSettingsSize] = {};
  int swap_in = 0;
  int open_after_pause = 0;
  int plus_reopen_wait = 0;
  int64_t restart_wait_until = -1;  // a restart waiting for a stage transition to end (tick_any)
  int64_t start_seen_tick = -1000;  // the last tick player 1's own Start was down
  int start_ticks = 0;
  // Reset Location Ground / Sky: the transition on its way, then the reset.
  int loc_want = -1;          // 0 ground, 1 air; -1 none
  int64_t loc_deadline = 0;   // tick
  bool loc_posted = false;
  int64_t loc_arrived = -1;   // tick the fight was on the wanted stage with no cinematic
  int32_t ground_stage = -1;  // the fight's own ground stage (its stage at the start, when a ground one)
  int loaded_form[2] = {0, 0};  // the start forms this fight was loaded with
  Measure meas[2];
  int dummy_hits = 0;  // hits of the current combo on the dummy
  int hit_target = 0;  // the hit that starts Action After Hit (hit_n)
};
GameState g;

int PickSlot(int setting) {
  if (setting >= 1 && setting <= kSlots) {
    return RecordingLength(setting - 1) ? setting - 1 : -1;
  }
  if (setting == kSlots + 1) {
    std::vector<int> filled;
    for (int s = 0; s < kSlots; ++s) {
      if (RecordingLength(s)) filled.push_back(s);
    }
    if (filled.empty()) return -1;
    return filled[size_t(g.rng() % filled.size())];
  }
  return -1;
}

int PlaybackSlot() { return g_set.play_slot.load() ? PickSlot(kSlots + 1) : g_set.slot.load() - 1; }

void StartAction(int action, const char* why) {
  // A teleport only exists in Aura Spark mode: out of it, the dummy enters Aura Spark first (full Ki), or
  // nothing happens (with less Ki, LB would only charge).
  if ((action == kActTeleport || action == kActTeleportAttack) && REXCVAR_GET(training_test_action).empty()) {
    auto* m = Mem();
    const uint32_t f = m ? Fighter(m, 1) : 0;
    if (f && Load<uint32_t>(m, f + kFighterAuraMode) == 0) {
      if (Load<int16_t>(m, f + kFighterKi) >= Load<int16_t>(m, f + kFighterKiMax)) {
        Notice("Teleport needs Aura Spark: the opponent enters it first", 2500);
        action = kActAuraSpark;
      } else {
        Notice("Teleport needs Aura Spark (full Ki) - set Opponent Ki: Infinite", 2500);
        REXLOG_INFO("[Training] action {} skipped: no Aura Spark, Ki not full ({})", Actions()[size_t(action)].name, why);
        return;
      }
    }
  }
  g_action_words = ActionWords(action);
  if (g_action_words.empty()) return;
  g_play = Playback{true, kActionSlot, 0, g_action_words.size(), false};
  g_play_slot_shown.store(-1);
  g_play_action_shown.store(action);
  REXLOG_INFO("[Training] action {} ({})", Actions()[size_t(action)].name, why);
}

void StartPlayback(int slot, bool loop, const char* why, bool random = false) {
  const size_t length = slot >= 0 ? RecordingLength(slot) : 0;
  if (slot < 0 || !length) {
    Notice(slot < 0 ? std::string("Every recording slot is empty")
                    : fmt::format("Slot {} is empty - Back + X records it", slot + 1),
           2500);
    return;
  }
  g_play = Playback{true, slot, 0, length, loop};
  g_play_random_shown.store(random);
  g_play_slot_shown.store(slot);
  g_play_tick_shown.store(0);
  g_play_len_shown.store(int(length));
  REXLOG_INFO("[Training] playback slot {} ({} ticks, {}, {}{})", slot + 1, length, loop ? "loop" : "once", why,
              random ? ", Playback Slot: Random" : "");
}

void StopPlayback(const char* why) {
  if (g_play.active) {
    REXLOG_INFO("[Training] playback stopped ({})", why);
  }
  g_play.active = false;
  g_play_slot_shown.store(-1);
  g_play_action_shown.store(-1);
}

// Play / Back + Y / Opponent Action: Playback. Random (Playback Slot) says which slot it picked, so a slot other than
// the selected one never plays without a word (issue #39: Random was on, Back + LB / RB only changed the Recording
// Slot, and Back + Y kept playing other slots).
void StartSelectedPlayback(bool loop, const char* why) {
  const bool random = g_set.play_slot.load() != 0;
  const int slot = PlaybackSlot();
  StartPlayback(slot, loop, why, random);
  if (random && slot >= 0) Notice(fmt::format("Random slot: slot {} (Playback Slot: Random)", slot + 1), 2500);
}

// A reversal / playback choice (0 off, slots, random slot, actions).
void StartChoice(int choice, const char* why) {
  if (choice >= kChoiceAction) {
    StartAction(choice - kChoiceAction, why);
    return;
  }
  const int slot = PickSlot(choice);
  if (slot >= 0) StartPlayback(slot, false, why, choice == kSlots + 1);
}

void RecordButton() {
  const RecState st = RecState(g_rec_state.load());
  if (st == RecState::kIdle) {
    StopPlayback("record");
    g_rec_state.store(int(RecState::kControl));
    Notice(fmt::format("You control the dummy - Back + X starts recording slot {}", g_set.slot.load()), 3000);
    REXLOG_INFO("[Training] dummy control (record slot {})", g_set.slot.load());
  } else if (st == RecState::kControl) {
    g_rec_buffer.clear();
    g_rec_ticks.store(0);
    g_rec_state.store(int(RecState::kRecording));
    REXLOG_INFO("[Training] recording slot {}", g_set.slot.load());
  } else {
    const int slot = g_set.slot.load() - 1;
    {
      std::lock_guard<std::mutex> lock(g_rec_mutex);
      g_recs[size_t(slot)] = g_rec_buffer;
    }
    g_rec_state.store(int(RecState::kIdle));
    REXLOG_INFO("[Training] recorded slot {}: {} ticks", slot + 1, g_rec_buffer.size());
    Notice(fmt::format("Slot {} saved ({:.1f} s)", slot + 1, double(g_rec_buffer.size()) / 60.0));
    g_req_save.store(true);
  }
}

void CancelRecording() {
  if (g_rec_state.load() != int(RecState::kIdle)) {
    g_rec_state.store(int(RecState::kIdle));
    Notice("Recording cancelled");
    REXLOG_INFO("[Training] recording cancelled");
  }
}

void SetBehavior(rex::memory::Memory* m, int value) {
  if (Load<uint8_t>(m, kCpuSettings) != value) {
    Store<uint8_t>(m, kCpuSettings, uint8_t(value));
  }
  g.written_behavior = value;
}

// The CPU behavior byte from the options; the game's own setting when they are at "Game Setting".
void UpdateBehavior(rex::memory::Memory* m, int dummy_state) {
  const int current = Load<uint8_t>(m, kCpuSettings);
  if (g.written_behavior < 0 || current != g.written_behavior) {
    g.game_behavior = current;  // set by the pause menu or the battle's start
    g.written_behavior = -1;
  }
  const bool driving = g_play.active || g_rec_state.load() != int(RecState::kIdle) ||
                       !REXCVAR_GET(training_dummy_word).empty();
  const int opp = g_set.opp_action.load();
  if (driving || opp == kOppRepeat || opp == kOppPlayback) {
    SetBehavior(m, kBehaviorPlayer);
    return;
  }
  if (opp == kOppCpu) {
    SetBehavior(m, kBehaviorBattle);
    return;
  }
  const int guard = g_set.guard.load();
  if (guard == kGuardGame) {
    if (opp == kOppStand) {
      SetBehavior(m, kBehaviorNothing);
    } else if (g.written_behavior >= 0 && g.game_behavior >= 0) {
      SetBehavior(m, g.game_behavior);  // back to the game's own value once
      g.written_behavior = -1;
    }
    return;
  }
  if (guard == kGuardNone) {
    SetBehavior(m, kBehaviorNothing);
  } else if (guard == kGuardAll) {
    SetBehavior(m, kBehaviorGuardAll);
  } else if (guard == kGuardAfterHit) {
    SetBehavior(m, kBehaviorGuardAfterHit);
  } else {
    if (Actionable(dummy_state)) {
      if (++g.guard_neutral_ticks == 20) {
        g.random_guard = int(g.rng() % 2);
      }
    } else {
      g.guard_neutral_ticks = 0;
    }
    SetBehavior(m, g.random_guard ? kBehaviorGuardAll : kBehaviorNothing);
  }
}

void ApplyGauges(rex::memory::Memory* m, uint32_t f, int p) {
  if (g_set.hp[p].load() == kGaugeInfinite) {
    const uint16_t max = Load<uint16_t>(m, f + kFighterHpMax);
    if (max && Load<uint16_t>(m, f + kFighterHp) != max) {
      Store<uint16_t>(m, f + kFighterHp, max);
      Store<uint16_t>(m, f + kFighterHp2, max);
    }
  }
  if (g_set.ki[p].load() == kGaugeInfinite) {
    const int16_t max = Load<int16_t>(m, f + kFighterKiMax);
    if (max > 0 && Load<int16_t>(m, f + kFighterKi) != max) {
      Store<int16_t>(m, f + kFighterKi, max);
    }
  }
  if (g_set.stun[p].load() && Load<uint32_t>(m, f + kFighterStun) != 0) {
    Store<uint32_t>(m, f + kFighterStun, 0);  // Never Stun: the gauge stays empty (0.0f)
  }
}

// Frame data for attacker `att`: startup = ticks from leaving a free state to the first contact
// (+1: the first active frame counts); advantage = tick the defender is free again minus the tick
// the attacker is free again, after the last contact.
bool EvadeState(int state) { return (state >= 4 && state <= 5) || (state >= 8 && state <= 15); }

void UpdateMeasure(int att, int s_att, int s_def, int p_att, int p_def, bool hit_contact, bool block_contact) {
  Measure& ms = g.meas[att];
  const int def = 1 - att;
  if (Actionable(p_att) && !Actionable(s_att) && !HitState(s_att) && !BlockState(s_att)) {
    ms.attack_start = g.tick;
    ms.startup = -1;
    ms.evaded = false;
    ms.contacts = 0;
    ms.def_guard_state = p_def;
    ms.guard_break = ms.launch = ms.knockdown = ms.any_hit = ms.any_block = false;
  }
  if (ms.attack_start >= 0 || ms.waiting) {
    if (hit_contact && (ms.def_guard_state == 1 || BlockState(ms.def_guard_state))) ms.guard_break = true;
    if (!HitState(s_def)) ms.def_guard_state = s_def;
    if (ms.contacts > 0 || hit_contact) {
      if (s_def >= 33 && s_def <= 36) ms.launch = true;
      if (s_def == 31) ms.knockdown = true;
    }
    ms.any_hit |= hit_contact;
    ms.any_block |= block_contact;
  }
  if (ms.attack_start >= 0 && !ms.waiting && EvadeState(s_def)) ms.evaded = true;
  // An attack that ends with no contact while the defender stepped / dashed away: an evade, measured from the
  // attacker's free frame to the defender's.
  if (ms.attack_start >= 0 && !ms.waiting && ms.contacts == 0 && ms.evaded && Actionable(s_att) && !Actionable(p_att)) {
    ms.waiting = true;
    ms.contact = g.tick;
    ms.contact_block = false;
    ms.att_free = g.tick;
    ms.def_free = Actionable(s_def) ? g.tick : -1;
    ms.aura_guard = false;
  }
  if (hit_contact || block_contact) {
    if (ms.attack_start >= 0 && ms.startup < 0) {
      ms.startup = int(g.tick - ms.attack_start + 1);
      std::lock_guard<std::mutex> lock(g_info_mutex);
      g_info[att].startup = ms.startup;
    }
    ms.contact = g.tick;
    ms.contact_block = block_contact;
    ms.waiting = true;
    ms.att_free = -1;
    ms.def_free = -1;
    ms.aura_guard = s_def == 40;
    ms.evaded = false;
    ++ms.contacts;
  }
  (void)p_def;
  // The hit properties so far (shown from the first contact on: a Heavy Smash's guard crush or a launch can
  // take seconds to end).
  if (ms.contacts > 0 && (ms.attack_start >= 0 || ms.waiting)) {
    std::string props;
    auto add = [&props](const char* t) { props += (props.empty() ? "" : " / ") + std::string(t); };
    if (ms.guard_break) add("Guard Break");
    if (ms.launch) add("Launch");
    if (ms.knockdown) add("Knockdown");
    if (props.empty()) props = ms.any_hit ? "Hit Stun" : "Blocked";
    if (ms.contacts > 1) props += " ~";
    std::lock_guard<std::mutex> lock(g_info_mutex);
    if (g_info[att].props != props) g_info[att].props = props;
  }
  if (ms.waiting) {
    if (ms.att_free < 0 && Actionable(s_att)) ms.att_free = g.tick;
    if (ms.def_free < 0 && Actionable(s_def)) ms.def_free = g.tick;
    if (ms.att_free >= 0 && ms.def_free >= 0) {
      ms.waiting = false;
      const int adv = int(ms.def_free - ms.att_free);
      const bool evade = ms.contacts == 0;
      {
        std::lock_guard<std::mutex> lock(g_info_mutex);
        if (!evade) {
          g_info[att].advantage = adv;
          g_info[att].advantage_valid = true;
          g_info[att].advantage_block = ms.contact_block;
        }
        // The defender's own view: frames it gets back (+ = it acts first).
        g_info[def].def_context = evade ? "Evade" : ms.aura_guard ? "Aura Guard" : ms.contact_block ? "Guard" : "Hit";
        g_info[def].def_advantage = -adv;
        g_info[def].def_approx = evade || ms.aura_guard || ms.contacts > 1;
      }
      REXLOG_INFO("[Training] frames: P{} startup {} on {} advantage {:+d}", att + 1, ms.startup,
                  ms.contact_block ? "block" : "hit", adv);
    } else if (g.tick - ms.contact > 600) {
      ms.waiting = false;
    }
  }
  if (Actionable(s_att) && !ms.waiting) {
    ms.attack_start = -1;
  }
}

void ResetInfo() {
  std::lock_guard<std::mutex> lock(g_info_mutex);
  g_info[0] = SideInfo{};
  g_info[1] = SideInfo{};
  g_info_valid = false;
}

void ForgetDummyType();
void NewBattle(rex::memory::Memory* m) {
  ForgetDummyType();
  g.ground_stage = -1;
  g.loc_want = -1;
  BurstLimitStageTrainingTransition(false);
  if (g.restore_cpu) {
    g.restore_cpu = false;
    g.restore_ready = 2;
  }
  g.prev_state[0] = g.prev_state[1] = 0;
  g.prev_action[0] = g.prev_action[1] = 0;
  g.prev_hp[0] = g.prev_hp[1] = -1;
  g.written_behavior = -1;
  g.game_behavior = -1;
  g.meas[0] = Measure{};
  g.meas[1] = Measure{};
  StopPlayback("new battle");
  g_rec_state.store(int(RecState::kIdle));
  ResetInfo();
  const uint32_t request = Load<uint32_t>(m, kRequestPointer);
  for (int p = 0; p < 2; ++p) {
    g_chars[p].store(Load<uint16_t>(m, request + uint32_t(p) * 0x50));
    g_max_form[p].store(Load<uint16_t>(m, request + uint32_t(p) * 0x50 + 4));
    g_set.form[p].store(Load<uint16_t>(m, request + uint32_t(p) * 0x50 + 6));
    g.loaded_form[p] = g_set.form[p].load();
  }
  REXLOG_INFO("[Training] Training+ on: P1 character {} form {} (max {}), P2 character {} form {} (max {}), stage {}",
              g_chars[0].load(), g_set.form[0].load(), g_max_form[0].load(), g_chars[1].load(),
              g_set.form[1].load(), g_max_form[1].load(), BurstLimitStageCurrent());
  g.restart_wait_until = -1;
}

void Reversals(int dummy_state, int prev_state) {
  if (g_play.active || g_rec_state.load() != int(RecState::kIdle) || !Actionable(dummy_state) ||
      Actionable(prev_state)) {
    return;
  }
  int setting = 0;
  const char* why = "";
  if (prev_state == 31 || prev_state == 32) {
    setting = g_set.wake_slot.load();
    why = "wake-up";
  } else if (BlockState(prev_state)) {
    setting = g_set.block_slot.load();
    why = "after block";
  } else if (HitState(prev_state)) {
    setting = g_set.hit_slot.load();
    why = "after hit";
  }
  // (Action After Hit at a chosen hit of the combo is started by HitReversal instead.)
  if (setting && !(HitState(prev_state) && g_set.hit_n.load() != 0)) StartChoice(setting, why);
}

// Action After Hit at the Nth hit of a combo (hit_n 1-5, 6 = random 1-5 picked per combo): started on that
// hit, while the dummy is still in hit stun - only what the game lets a hit fighter do comes out.
void HitReversal(bool hit_now, bool combo_over) {
  if (combo_over) {
    g.dummy_hits = 0;
    g.hit_target = 0;
  }
  const int n = g_set.hit_n.load();
  if (!hit_now || n == 0 || !g_set.hit_slot.load()) return;
  if (g.dummy_hits == 0) g.hit_target = n == 6 ? 1 + int(g.rng() % 5) : n;
  ++g.dummy_hits;
  if (g.dummy_hits == g.hit_target && !g_play.active && g_rec_state.load() == int(RecState::kIdle)) {
    REXLOG_INFO("[Training] after hit {} of the combo", g.dummy_hits);
    StartChoice(g_set.hit_slot.load(), "after hit N");
  }
}

// Opens the game's pause menu with a Start press - unless it is open or on its way (player 1 pressed
// Start in the last second, or the fight is paused): a second Start would close it again
// and leave its menu on screen over a running fight (seen when Back followed Start quickly).
void PressStart() {
  auto* m = Mem();
  // (The pause object's state stays 2 after the menu closes: not a sign of a pause on its way.)
  const bool pausing = g.tick_any - g.start_seen_tick < 60 || (m && Paused(m));
  if (pausing) {
    REXLOG_INFO("[Training] pause already on its way: no Start press");
    return;
  }
  if (auto* in = Input()) {
    in->InjectButtons(0, kPadStart, 100);
  }
}

}  // namespace

namespace {
void DummyPadForTick(rex::memory::Memory* memory, const Pad& host);
void ClearOverrides();
}
// Every game tick (0x822198F8 hook, before the task scheduler runs the battle).
void BurstLimitTrainingTick(rex::memory::Memory* memory) {
  if (g_req_save.exchange(false)) {
    SaveRecording(g_set.slot.load() - 1);
    SaveSettingsFile();
  }
  if (g_req_save_settings.exchange(false)) SaveSettingsFile();
  if (!InTraining(memory)) {
    if (g.active) {
      ClearOverrides();
      g.loc_want = -1;
      BurstLimitStageTrainingTransition(false);
      g.active = false;
      g_online_active.store(false);
      g_paused_menu.store(false);
      StopPlayback("left training");
      g_rec_state.store(int(RecState::kIdle));
      ResetInfo();
    }
    g.battle = 0;
    return;
  }
  const uint32_t battle = Load<uint32_t>(memory, kBattlePointer);
  if (!g.active || battle != g.battle) {
    g.active = true;
    g_online_active.store(true);
    g.battle = battle;
    NewBattle(memory);
  }
  if (g.restore_ready > 0) {
    const uint32_t phase = Load<uint32_t>(memory, kPhase);
    if ((g.restore_ready == 2 && phase >= 1) || (g.restore_ready == 1 && phase >= 2)) {
      for (uint32_t i = 0; i < kCpuSettingsSize; ++i) {
        Store<uint8_t>(memory, kCpuSettings + i, g.saved_cpu[i]);
      }
      --g.restore_ready;
      g.written_behavior = -1;
      REXLOG_INFO("[Training] CPU settings restored after the restart (behavior {})", g.saved_cpu[0]);
    }
  }
  const bool paused = Paused(memory);
  const bool menu = paused && PauseMenuOpen(memory);
  g_paused_menu.store(menu && !g_panel_open.load());
  const Pad host = HostPad();
  const uint16_t buttons = uint16_t(host.buttons);
  ++g.tick_any;
  if ((buttons & kPadStart) && !g_panel_open.load()) {
    g.start_seen_tick = g.tick_any;
  }
  const uint16_t pressed = buttons & ~g.last_buttons;
  g.last_buttons = buttons;

  // Back: a modifier in the fight; a tap (no other button) opens the panel.
  if (pressed & kPadBack) {
    g.back_down = true;
    // A Back pressed while the panel is open (or that just closed it) is the panel's own Close.
    g.back_combo_used = g_panel_open.load() || NowMs() - g_panel_closed_ms.load() < 500;
  }
  if (g.back_down && (pressed & ~kPadBack)) {
    g.back_combo_used = true;
  }
  if (g.back_down && !(buttons & kPadBack)) {
    g.back_down = false;
    if (!g.back_combo_used && !g_panel_open.load()) {
      if (menu) {
        g_open_panel.store(true);
      } else if (!paused) {
        PressStart();
        g.open_after_pause = 90;
      }
    }
  }
  // (the game takes no Start for a moment after the pause menu closes: wait 20 ticks of fight first)
  if (!g_plus_reopen.load() || paused) g.plus_reopen_wait = 0;
  if (g_plus_reopen.load() && !paused && ++g.plus_reopen_wait >= 20) {
    g_plus_reopen.store(false);
    REXLOG_INFO("[Training] pause menu again for the Training+ panel");
    g.start_seen_tick = -1000;  // (the Start that opened the pause menu doesn't hold this one back)
    PressStart();
    g.open_after_pause = 90;
  }
  if (g.open_after_pause > 0) {
    --g.open_after_pause;
    if (menu) {
      g.open_after_pause = 0;
      g_open_panel.store(true);
    }
  }
  if (!paused && (buttons & kPadBack)) {
    if (pressed & kPadX) RecordButton();
    if (pressed & kPadY) {
      if (g_play.active) {
        StopPlayback("Back + Y");
      } else {
        StartSelectedPlayback(g_set.play_loop.load() != 0, "Back + Y");
      }
    }
    if (pressed & kPadA) g_req_reset.store(true);
    if (pressed & kPadB) {
      const bool playing = g_play.active;
      CancelRecording();
      StopPlayback("Back + B");
      if (playing) Notice("Playback stopped", 1500);
    }
    if (pressed & (kPadLB | kPadRB)) {
      // Back + LB / RB picks THE slot: Record writes it and Play / Back + Y play it. A pick turns Playback Slot:
      // Random off (issue #39), and a slot playing now switches to the new one at once.
      int s = g_set.slot.load() + ((pressed & kPadRB) ? 1 : -1);
      s = (s + kSlots - 1) % kSlots + 1;
      g_set.slot.store(s);
      const bool was_random = g_set.play_slot.exchange(0) != 0;
      const size_t n = RecordingLength(s - 1);
      std::string msg = n ? fmt::format("Slot {} ({:.1f} s)", s, double(n) / 60.0) : fmt::format("Slot {} (empty)", s);
      if (g_play.active && g_play.slot != kActionSlot && RecState(g_rec_state.load()) == RecState::kIdle) {
        if (n) {
          StartPlayback(s - 1, g_play.loop, "Back + LB / RB");
          msg += " - playing";
        } else {
          StopPlayback("Back + LB / RB, empty slot");
          msg += " - playback stopped";
        }
      } else if (RecState(g_rec_state.load()) == RecState::kIdle) {
        msg += n ? " - Back + Y plays it" : " - Back + X records it";
      }
      // (kept on the next picks for a moment: RB then LB back to the same slot still shows it)
      static int64_t random_off_ms = -100000;
      if (was_random) random_off_ms = int64_t(NowMs());
      if (int64_t(NowMs()) - random_off_ms < 3000) msg += "   (Playback Slot: Random off)";
      REXLOG_INFO("[Training] slot {} selected (Back + LB / RB){}", s, was_random ? ", Playback Slot Random -> off" : "");
      Notice(msg, 2500);
      g_req_save_settings.store(true);
    }
  }
  if (g_req_record.exchange(false)) RecordButton();
  if (g_req_play.exchange(false)) StartSelectedPlayback(g_set.play_loop.load() != 0, "panel");
  // A restart in the middle of a stage transition (Reset Location Ground / Sky on its way, or any stage cinematic in
  // the fight) waits for it to end first (user report 2026-12-08: Restart With Forms picked while the Ground reset's
  // transition was still running - the restarted Plains fight showed only the sky). Paused in the menu: Continue,
  // so the transition can finish. At most 15 s.
  bool restart_go = true;
  if (g_req_restart.load()) {
    const uint32_t bt = Load<uint32_t>(memory, kBattlePointer);
    const bool cine = bt && Load<uint32_t>(memory, kPhase) >= 2 && Load<uint16_t>(memory, bt + 574) != 0;
    if (g.loc_want >= 0 || cine) {
      if (g.restart_wait_until < 0) {
        g.restart_wait_until = g.tick_any + 60 * 15;
        REXLOG_INFO("[Training] restart waits for the stage transition (location reset {}, cinematic {})", g.loc_want, cine);
        Notice("Restart after the stage transition...", 2500);
        if (menu) {
          g_force_set_ms.store(NowMs());
          g_force_choice.store(0);  // Continue: the transition runs on
        }
      }
      if (g.tick_any < g.restart_wait_until) {
        restart_go = false;
      } else {
        REXLOG_WARN("[Training] restart: the stage transition didn't end in 15 s - restarting anyway");
      }
    }
  }
  if (restart_go && g_req_restart.exchange(false)) {
    g.restart_wait_until = -1;
    if (g.loc_want >= 0) {
      g.loc_want = -1;
      BurstLimitStageTrainingTransition(false);
    }
    for (uint32_t i = 0; i < kCpuSettingsSize; ++i) {
      g.saved_cpu[i] = Load<uint8_t>(memory, kCpuSettings + i);
    }
    if (g.written_behavior >= 0 && g.game_behavior >= 0) g.saved_cpu[0] = uint8_t(g.game_behavior);
    for (int p = 0; p < 2; ++p) {
      BurstLimitSetStartForm(uint32_t(p), uint32_t(g_chars[p].load()), g_set.form[p].load());
    }
    g.restore_cpu = true;
    g_restart_armed.store(true);
    if (!menu) PressStart();
    g_force_set_ms.store(NowMs());
    g_force_choice.store(3);
    REXLOG_INFO("[Training] restart requested: forms P1 {} P2 {}", g_set.form[0].load(), g_set.form[1].load());
  }

  const uint32_t f0 = Fighter(memory, 0), f1 = Fighter(memory, 1);
  if (!f0 || !f1 || paused) {
    return;
  }
  ++g.tick;
  {
    // Test hook: a new training_test_action string starts it once at once (the dummy otherwise as set).
    static std::string last_test;
    const std::string& test = REXCVAR_GET(training_test_action);
    if (test != last_test) {
      last_test = test;
      if (!test.empty() && !g_play.active && REXCVAR_GET(training_test_on_attack) < 0) StartAction(0, "test");
    }
    static int64_t test_at = -1;
    if (!test.empty() && REXCVAR_GET(training_test_on_attack) >= 0) {
      const int s0 = int(Load<uint32_t>(memory, f0 + kFighterState));
      if (s0 == 27 && Actionable(g.prev_state[0])) test_at = g.tick + REXCVAR_GET(training_test_on_attack);
      if (test_at == g.tick && !g_play.active) StartAction(0, "test on attack");
    }
  }
  // Instant reset (Back + A): the game's own Reset Standing Position routine - what the pause menu's
  // choice 1 runs (sub_8217C690 -> sub_8217BE00) - called here on the game thread, before the battle
  // runs this tick. No pause menu, no forced choice.
  auto reset_now = [&]() {
    const uint32_t battle = Load<uint32_t>(memory, kBattlePointer);
    REXLOG_INFO("[Training] reset position (direct) on stage {}, battle state +224 = {}", BurstLimitStageCurrent(),
                Load<uint32_t>(memory, battle + 224));
    // The reset re-reads the players' types from the match request: the dummy must be the CPU there (with
    // type 1 it ends up driven by nothing - no command step any more); DummyPadForTick sets 1 again next tick.
    const uint32_t request = Load<uint32_t>(memory, kRequestPointer);
    if (request && Readable(memory, request + 0x58, 4)) Store<uint32_t>(memory, request + 0x58, kTypeCpu);
    // A chosen start form stays on: the round start only clears it (sub_82183498) - see KeepFormOnReset.
    for (int p = 0; p < 2; ++p) {
      const uint32_t f = Fighter(memory, p);
      const int form = g_set.form[p].load();
      g_keep_form[p] = f && form > 0 && int(Load<int16_t>(memory, f + kFighterForm)) == form ? form : 0;
    }
    rex::ppc::GuestToHostFunction<void>(sub_8217C690);
    if (g_set.swapped.load()) g.swap_in = 3;
    // A new start: no reading carried over from before the reset (an attack still "waiting" gave -105 frames).
    g.meas[0] = Measure{};
    g.meas[1] = Measure{};
  };
  if (g.ground_stage < 0) {
    const int32_t st = BurstLimitStageCurrent();
    if (st >= 0 && !(st & 1)) g.ground_stage = st;
  }
  if (g_req_reset.exchange(false)) {
    StopPlayback("reset");
    CancelRecording();
    // The chosen start forms (Transformation) differ from the forms the fighters are in now: the reset is
    // the forms restart (the engine can't change a form without loading it - about 6 s).
    {
      const uint32_t f0 = Fighter(memory, 0), f1 = Fighter(memory, 1);
      bool differ = false;
      for (int p = 0; p < 2; ++p) {
        const uint32_t f = p ? f1 : f0;
        // Only when forms are in use for that fighter (a start form other than Normal chosen, or the choice
        // differs from what the fight was loaded with): a fighter that transformed with RB during a Normal
        // start keeps the game's plain reset.
        const bool active = g_set.form[p].load() != 0 || g_set.form[p].load() != g.loaded_form[p];
        if (f && active && int(Load<int16_t>(memory, f + kFighterForm)) != g_set.form[p].load()) differ = true;
      }
      if (differ) {
        REXLOG_INFO("[Training] reset: forms {} / {} wanted, {} / {} on: restart with forms", g_set.form[0].load(),
                    g_set.form[1].load(), f0 ? Load<int16_t>(memory, f0 + kFighterForm) : -1,
                    f1 ? Load<int16_t>(memory, f1 + kFighterForm) : -1);
        Notice("Applying the chosen forms (restart)...", 3000);
        g_req_restart.store(true);
        return;
      }
    }
    const int loc = g_set.reset_loc.load();
    const int32_t cur = BurstLimitStageCurrent();
    const int cur_air = cur >= 0 ? (cur & 1) : -1;
    if (loc == 0 || cur < 0 || cur_air == loc - 1) {
      g.loc_want = -1;
      reset_now();
      return;
    }
    if (BurstLimitStagePartner(cur) < 0) {
      Notice(loc == 2 ? "This stage has no sky version - reset here" : "This stage has no ground version - reset here");
      reset_now();
      return;
    }
    // Ground <-> sky first: the stage's own transition (its cinematic), then the reset.
    g.loc_want = loc - 1;
    g.loc_deadline = g.tick + 60 * 25;
    g.loc_posted = false;
    g.loc_arrived = -1;
    BurstLimitStageTrainingTransition(true, loc == 1 ? g.ground_stage : -1);
    Notice(loc == 2 ? "To the sky..." : "Back to the ground...", 2500);
    REXLOG_INFO("[Training] reset to the {} from stage {}", loc == 2 ? "sky" : "ground", cur);
  }
  if (g.loc_want >= 0) {
    const int32_t cur = BurstLimitStageCurrent();
    const uint32_t battle = Load<uint32_t>(memory, kBattlePointer);
    const bool cinematic = battle && Load<uint16_t>(memory, battle + 574) != 0;
    if (!g.loc_posted) {
      const std::string why = BurstLimitStagePostTransition();
      if (why.empty()) {
        g.loc_posted = true;
      } else if (g.tick > g.loc_deadline) {
        REXLOG_WARN("[Training] reset location: no transition ({})", why);
        g.loc_want = -1;
        BurstLimitStageTrainingTransition(false);
        reset_now();
        return;
      }
    } else if (cur >= 0 && (cur & 1) == g.loc_want && !cinematic) {
      // On the new stage, cinematic over: reset once both fighters are free (a fighter still flying from the
      // transition's blow can hit the new stage's transition wall and send the fight back), at most 3 s later.
      const uint32_t f0 = Fighter(memory, 0), f1 = Fighter(memory, 1);
      const bool free = f0 && f1 && Actionable(int(Load<uint32_t>(memory, f0 + kFighterState))) &&
                        Actionable(int(Load<uint32_t>(memory, f1 + kFighterState)));
      if (g.loc_arrived < 0) g.loc_arrived = g.tick;
      if (free || g.tick - g.loc_arrived > 180) {
        g.loc_want = -1;
        g.loc_arrived = -1;
        BurstLimitStageTrainingTransition(false);
        reset_now();
        return;
      }
    } else if (g.tick > g.loc_deadline) {
      REXLOG_WARN("[Training] reset location: the transition didn't finish (stage {})", cur);
      g.loc_want = -1;
      BurstLimitStageTrainingTransition(false);
    }
  }
  if (g.swap_in > 0 && --g.swap_in == 0) {
    for (uint32_t k = 0; k < 3; ++k) {
      const float a = LoadF(memory, f0 + kFighterPos + k * 4), b = LoadF(memory, f1 + kFighterPos + k * 4);
      StoreF(memory, f0 + kFighterPos + k * 4, b);
      StoreF(memory, f1 + kFighterPos + k * 4, a);
    }
    // The facing: the yaw (s16 angle sign-extended, 0x4001 = facing +x, 0xC001 = -x) at +0x458 and its copy at
    // +0x45C (measured 2026-12-01: a turn animates both; the rotation matrices at +0x10 / +0x50 are rebuilt
    // from them). Swapped with the positions, each fighter faces the other at once (before, both faced away
    // until their first input).
    for (uint32_t o : {kFighterYaw, kFighterYaw + 4}) {
      const uint32_t a = Load<uint32_t>(memory, f0 + o), b = Load<uint32_t>(memory, f1 + o);
      Store<uint32_t>(memory, f0 + o, b);
      Store<uint32_t>(memory, f1 + o, a);
    }
    REXLOG_INFO("[Training] sides swapped");
  }

  const int s[2] = {int(Load<uint32_t>(memory, f0 + kFighterState)), int(Load<uint32_t>(memory, f1 + kFighterState))};
  const int act[2] = {int(Load<uint32_t>(memory, f0 + kFighterAction)), int(Load<uint32_t>(memory, f1 + kFighterAction))};
  const uint32_t f[2] = {f0, f1};
  int hp[2], hp_max[2];
  bool hit_contact[2] = {false, false}, block_contact[2] = {false, false};  // indexed by attacker
  for (int d = 0; d < 2; ++d) {
    hp[d] = Load<uint16_t>(memory, f[d] + kFighterHp);
    hp_max[d] = std::max<int>(1, Load<uint16_t>(memory, f[d] + kFighterHpMax));
    const int att = 1 - d;
    const int drop = g.prev_hp[d] >= 0 ? g.prev_hp[d] - hp[d] : 0;
    if (drop > 0 && HitState(s[d])) {
      hit_contact[att] = true;
      std::lock_guard<std::mutex> lock(g_info_mutex);
      SideInfo& a = g_info[att];
      if (Actionable(g.prev_state[d]) || a.combo_hits == 0) {
        a.combo_damage = 0;
        a.combo_hits = 0;
      }
      a.combo_damage += drop;
      a.combo_hits += 1;
      a.total_damage += drop;
      a.max_combo_damage = std::max(a.max_combo_damage, a.combo_damage);
      a.def_max_hp = hp_max[d];
    }
    if (BlockState(s[d]) && (!BlockState(g.prev_state[d]) || act[d] != g.prev_action[d])) {
      block_contact[att] = true;
    }
    if (Actionable(s[d]) && HitState(g.prev_state[d])) {
      std::lock_guard<std::mutex> lock(g_info_mutex);
      g_info[att].combo_hits = 0;  // the next hit starts a new combo
    }
  }
  HitReversal(hit_contact[0], Actionable(s[1]) && !Actionable(g.prev_state[1]));
  UpdateMeasure(0, s[0], s[1], g.prev_state[0], g.prev_state[1], hit_contact[0], block_contact[0]);
  UpdateMeasure(1, s[1], s[0], g.prev_state[1], g.prev_state[0], hit_contact[1], block_contact[1]);
  // A teleport action is set somewhere: the dummy goes into Aura Spark by itself whenever it is free and its Ki is
  // full (a reset / new fight ends Aura Spark mode; otherwise the first teleport would only start it).
  {
    auto teleport = [](int choice) {
      return choice == kChoiceAction + kActTeleport || choice == kChoiceAction + kActTeleportAttack;
    };
    const int mv = g_set.opp_move.load();
    const bool wanted = (g_set.opp_action.load() == kOppRepeat && (mv == kActTeleport || mv == kActTeleportAttack)) ||
                        teleport(g_set.wake_slot.load()) || teleport(g_set.block_slot.load()) ||
                        teleport(g_set.hit_slot.load());
    if (wanted && !g_play.active && g_rec_state.load() == int(RecState::kIdle) && Actionable(s[1]) &&
        Actionable(g.prev_state[1]) && Load<uint32_t>(memory, f1 + kFighterAuraMode) == 0 &&
        Load<int16_t>(memory, f1 + kFighterKi) >= Load<int16_t>(memory, f1 + kFighterKiMax) &&
        g.tick - g.aura_prep_tick > 120 && REXCVAR_GET(training_test_action).empty()) {
      g.aura_prep_tick = g.tick;
      StartAction(kActAuraSpark, "teleport needs Aura Spark");
    }
  }
  Reversals(s[1], g.prev_state[1]);
  UpdateBehavior(memory, s[1]);
  DummyPadForTick(memory, host);
  ApplyGauges(memory, f0, 0);
  ApplyGauges(memory, f1, 1);
  {
    std::lock_guard<std::mutex> lock(g_info_mutex);
    for (int p = 0; p < 2; ++p) {
      g_info[p].state = s[p];
      g_info[p].air = Load<uint32_t>(memory, f[p] + kFighterAir) != 0;
    }
    float d2 = 0;
    for (uint32_t k = 0; k < 3; ++k) {
      const float d = LoadF(memory, f0 + kFighterPos + k * 4) - LoadF(memory, f1 + kFighterPos + k * 4);
      d2 += d * d;
    }
    g_distance = std::sqrt(d2);
    g_info_valid = true;
  }
  if (REXCVAR_GET(training_probe) && (g_play.active || s[0] != g.prev_state[0] || s[1] != g.prev_state[1] ||
                                      act[0] != g.prev_action[0] || act[1] != g.prev_action[1])) {
    REXLOG_INFO("[TrainProbe] tick {} P1 state {} action {} hp {} x {:.1f} z {:.1f} | P2 state {} action {} hp {} ki {} x {:.1f} z {:.1f}",
                g.tick, s[0], act[0], Load<uint16_t>(memory, f0 + kFighterHp), LoadF(memory, f0 + kFighterPos),
                LoadF(memory, f0 + kFighterPos + 8), s[1], act[1], Load<uint16_t>(memory, f1 + kFighterHp),
                Load<int16_t>(memory, f1 + kFighterKi), LoadF(memory, f1 + kFighterPos), LoadF(memory, f1 + kFighterPos + 8));
  }
  for (int p = 0; p < 2; ++p) {
    g.prev_state[p] = s[p];
    g.prev_action[p] = act[p];
    g.prev_hp[p] = Load<uint16_t>(memory, f[p] + kFighterHp);
  }
}

namespace {
// While Training+ drives the dummy (dummy control, recording, playback, jump) it is a second player in
// the match request (type 1), its CPU behavior is 6 and it runs the human command step (dispatch hook)
// with the command word given at its command step (hook 0x82172AA4): player 1's word captured in the
// local input task (dummy control / recording) or the recording's.
bool g_human = false;
std::atomic<bool> g_dummy_override{false};
std::atomic<uint64_t> g_dummy_word{0};

// The match request's player type of player 2 (+0x50 + 8): 3 CPU / dummy, 1 second player. With 1
// (and CPU behavior 6) the dummy's fighter follows the command word of its command step - measured:
// no CPU movement of its own, walks / jumps / attacks exactly as the word says.
void SetDummyType(rex::memory::Memory* m, uint32_t type) {
  const uint32_t request = Load<uint32_t>(m, kRequestPointer);
  if (request && Readable(m, request + 0x58, 4)) {
    Store<uint32_t>(m, request + 0x50 + 8, type);
  }
  REXLOG_INFO("[Training] dummy player type {}", type);
}

void ForgetDummyType() {
  g_human = false;
  g_dummy_override.store(false);
}

void ClearOverrides() {
  auto* m = Mem();
  if (g_human && m) {
    SetDummyType(m, kTypeCpu);
  }
  g_human = false;
  g_dummy_override.store(false);
}

void DummyPadForTick(rex::memory::Memory* memory, const Pad& host) {
  (void)host;
  const RecState st = RecState(g_rec_state.load());
  const bool control = st != RecState::kIdle;
  bool drive = control;
  uint64_t word = 0;
  if (!REXCVAR_GET(training_dummy_word).empty()) {
    drive = true;
    word = std::strtoull(REXCVAR_GET(training_dummy_word).c_str(), nullptr, 16);
  } else if (control) {
    word = g_p1_word.load();
    if (st == RecState::kRecording) {
      g_rec_buffer.push_back(word);
      g_rec_ticks.store(int(g_rec_buffer.size()));
      if (g_rec_buffer.size() >= kMaxRecordTicks) {
        RecordButton();  // stop and save at the limit
      }
    }
  } else {
    if (!g_play.active && g_set.opp_action.load() == kOppPlayback) {
      StartPlayback(PlaybackSlot(), true, "opponent action", g_set.play_slot.load() != 0);
    }
    if (g_play.active) {
      drive = true;
      {
        std::lock_guard<std::mutex> lock(g_rec_mutex);
        const auto& words = g_play.slot == kActionSlot ? g_action_words : g_recs[size_t(g_play.slot)];
        if (g_play.index < words.size()) word = words[g_play.index];
      }
      ++g_play.index;
      g_play_tick_shown.store(int(g_play.index));
      if (g_play.index >= g_play.length) {
        if (g_play.loop) {
          g_play.index = 0;
        } else {
          StopPlayback("end");
        }
      }
    } else if (g_set.opp_action.load() == kOppRepeat) {
      // Repeat Action: the chosen action about every 1.5 s (the dummy stands between).
      drive = true;
      if (g.tick % 90 == 0) StartAction(g_set.opp_move.load(), "repeat");
    }
  }
  const bool human = drive;
  if (human != g_human) {
    g_human = human;
    SetDummyType(memory, human ? kTypeHuman : kTypeCpu);
  } else if (human) {
    // The game's reset (Back + A) puts the request's player type back to 3: keep it at 1 while driven.
    const uint32_t request = Load<uint32_t>(memory, kRequestPointer);
    if (request && Readable(memory, request + 0x58, 4) && Load<uint32_t>(memory, request + 0x58) != kTypeHuman) {
      Store<uint32_t>(memory, request + 0x58, kTypeHuman);
    }
  }
  g_dummy_word.store(word);
  g_dummy_override.store(drive);
}
}  // namespace

// The local input task's command word (input + 64) for each half of its object (0x82172340 hook
// through burstlimit_kicharge.cpp): player 1's half (+76 slot 0) and, while the dummy is a second
// player, its half (input = object + 80).
void BurstLimitTrainingInput(rex::memory::Memory* memory, uint32_t input) {
  if (!g.active || !Readable(memory, input + 64, 16)) {
    return;
  }
  if (REXCVAR_GET(training_probe)) {
    static uint32_t seen[4] = {};
    static int n = 0;
    bool known = false;
    for (int i = 0; i < n; ++i) known |= seen[i] == input;
    if (!known && n < 4) {
      seen[n++] = input;
      REXLOG_INFO("[TrainProbe] input task object {:08X} slot {}", input, int32_t(Load<uint32_t>(memory, input + 76)));
    }
  }
  if (input == kInputObject) {
    const bool control = g_rec_state.load() != int(RecState::kIdle);
    const uint64_t word = Load<uint64_t>(memory, input + 64);
    const bool back = (uint16_t(HostPad().buttons) & kPadBack) != 0;
    if (control) {
      // A shortcut's buttons aren't the dummy's. The words are facing-relative (the input task builds the
      // horizontal bits from the stick / D-pad as seen by the fighter that reads them): player 1's "right" is
      // the dummy's "back", so the horizontal bits are mirrored - pressing toward the opponent on screen moves
      // the dummy toward player 1, like Tekken / SF6. Recordings keep the dummy's own (mirrored) words, so they
      // stay forward / back whatever side the dummy is on later.
      g_p1_word.store(back ? 0 : MirrorHorizontal(word));
    }
    // The dummy under control, or Back held now (the shortcuts): player 1 stands still.
    if (control || back) {
      Store<uint64_t>(memory, input + 64, 0);
    }
  }
}

// A fighter's command step (0x82172AA4 through burstlimit_kicharge.cpp): the dummy's word.
void BurstLimitTrainingCommand(rex::memory::Memory* memory, uint32_t fighter, int32_t player, uint32_t word) {
  (void)fighter;
  if (g.active && player == 1 && g_dummy_override.load()) {
    if (REXCVAR_GET(training_probe)) {
      static int64_t last = 0;
      if (g.tick - last > 120) {
        last = g.tick;
        REXLOG_INFO("[TrainProbe] dummy command step tick {} word {:016X}", g.tick, g_dummy_word.load());
      }
    }
    Store<uint64_t>(memory, word, g_dummy_word.load());
  }
}
void BurstLimitTrainingDummyDispatch(PPCCRRegister& cr6, PPCRegister& r31) {
  (void)r31;
  if (cr6.eq && g.active && g_dummy_override.load()) {
    cr6.eq = 0;  // the dummy runs the human command step while Training+ drives it
  }
}

// The pause menu's choice: the panel's restart / reset / resume pick it while the menu is open.
// Continue (0) and Reset Standing Position (1) act on the first read, so they are given once; the
// restart's Character Select (3) is given until sub_8224E768 runs (the screen fades out first).
// NOTE: the pause object's state (+956) stays 2 after the menu has closed, so it can't tell when a
// forced choice is done - a choice left set made every later pause continue at once (user report:
// the pause menu stayed on screen over a running fight and Back no longer opened the panel).
extern "C" REX_FUNC(sub_821DA1B8) {
  __imp__sub_821DA1B8(ctx, base);
  if (ctx.r3.s32 == kPauseChoicePlus) {
    // The Training+ entry. The menu has closed itself on the pick (holding the pause with no menu left the
    // game stuck), so the game gets Continue and the panel opens the way Back does in the fight: the pause
    // menu comes up again (a Start press) with the panel over it.
    REXLOG_INFO("[Training] pause menu: Training+ picked");
    g_plus_reopen.store(true);
    ctx.r3.s64 = 0;
    return;
  }
  const int forced = g_force_choice.load();
  if (forced == -100) {
    return;
  }
  auto* m = Mem();
  if (!m) return;
  if (NowMs() - g_force_set_ms.load() > 8000) {
    REXLOG_WARN("[Training] forced pause choice {} dropped (not used in 8 s)", forced);
    g_force_choice.store(-100);
    g_force_applied.store(false);
    return;
  }
  if (PauseMenuOpen(m) && Paused(m)) {
    ctx.r3.s64 = forced;
    if (!g_force_applied.exchange(true) && forced == 1 && g_set.swapped.load()) {
      g.swap_in = 3;
    }
    if (forced != 3) {
      g_force_choice.store(-100);
      g_force_applied.store(false);
      REXLOG_INFO("[Training] pause choice {} given", forced);
    }
  }
}

// ---------------------------------------------------------------- pause menu entry
// The pause menu (object 0x8423ED00, opened by sub_821DD248) shows the menu definition at +8: {items, title
// text, count, ...}, items of 16 bytes {text index, sub menu / confirm (-1 none), choice, help index}; the
// texts are table 2 of sub_82141F20. Training's definition (0x826C6A74, 6 items) is replaced by a copy with
// a "Training+" item after Training Settings (choice kPauseChoicePlus, its texts kPauseText / kPauseHelp,
// answered by the sub_82141F20 wrapper); picking it opens the panel.
namespace {
constexpr uint32_t kPauseMenu = 0x8423ED00;
constexpr uint32_t kTrainingPauseDef = 0x826C6A74;
uint32_t g_pause_def = 0;  // guest copy (game thread)
uint32_t g_pause_text = 0, g_pause_help = 0;

uint32_t GuestUtf16(rex::memory::Memory* m, const char* text) {
  const uint32_t n = uint32_t(std::strlen(text));
  const uint32_t a = m->SystemHeapAlloc((n + 1) * 2);
  if (!a) return 0;
  for (uint32_t i = 0; i <= n; ++i) Store<uint16_t>(m, a + i * 2, uint16_t(uint8_t(text[i])));
  return a;
}

uint32_t PlusPauseDef(rex::memory::Memory* m) {
  if (g_pause_def) return g_pause_def;
  const uint32_t items = Load<uint32_t>(m, kTrainingPauseDef);
  const uint32_t count = Load<uint32_t>(m, kTrainingPauseDef + 8);
  if (count != 6 || !items) return 0;
  const uint32_t def = m->SystemHeapAlloc(32 + 7 * 16);
  if (!def) return 0;
  const uint32_t copy = def + 32;
  for (uint32_t k = 0; k < 20; k += 4) Store<uint32_t>(m, def + k, Load<uint32_t>(m, kTrainingPauseDef + k));
  uint32_t out = 0;
  for (uint32_t i = 0; i < 6; ++i) {
    for (uint32_t k = 0; k < 16; k += 4) Store<uint32_t>(m, copy + out * 16 + k, Load<uint32_t>(m, items + i * 16 + k));
    ++out;
    if (i == 0) {  // after Training Settings
      Store<uint32_t>(m, copy + out * 16 + 0, kPauseText);
      Store<uint32_t>(m, copy + out * 16 + 4, 0xFFFFFFFFu);
      Store<uint32_t>(m, copy + out * 16 + 8, uint32_t(kPauseChoicePlus));
      Store<uint32_t>(m, copy + out * 16 + 12, kPauseHelp);
      ++out;
    }
  }
  Store<uint32_t>(m, def + 0, copy);
  Store<uint32_t>(m, def + 8, 7);
  g_pause_text = GuestUtf16(m, "Training+");
  g_pause_help = GuestUtf16(m, "Recording, playback, dummy actions, frame data and more.");
  g_pause_def = def;
  REXLOG_INFO("[Training] pause menu entry: definition {:08X}", def);
  return def;
}
}  // namespace

extern "C" REX_FUNC(sub_821DD248) {
  __imp__sub_821DD248(ctx, base);
  auto* m = Mem();
  if (!m || !REXCVAR_GET(training_pause_item) || !InTraining(m)) return;
  if (Load<uint32_t>(m, kPauseMenu + 8) == kTrainingPauseDef) {
    if (const uint32_t def = PlusPauseDef(m)) Store<uint32_t>(m, kPauseMenu + 8, def);
  }
}

extern "C" REX_FUNC(sub_82141F20) {
  const uint32_t table = ctx.r3.u32 & 0xFF, index = ctx.r4.u32;
  if (table == 2 && (index == kPauseText || index == kPauseHelp)) {
    const uint32_t t = index == kPauseText ? g_pause_text : g_pause_help;
    if (t) {
      ctx.r3.u64 = t;
      return;
    }
  }
  __imp__sub_82141F20(ctx, base);
}

// Round start of the Training reset: these put player 1 / 2 back in the base form (model, +1200 and the match
// request's start form +6). Skipped for a fighter whose chosen start form stays on, the way the game itself skips
// them for mode 6; sub_82181FB0 then starts the round in the form the request names.
namespace {
bool KeepFormOnReset(int p) {
  const int form = g_keep_form[p].exchange(0);
  auto* m = Mem();
  if (!form || !m || !InTraining(m)) return false;
  const uint32_t f = Fighter(m, p);
  if (!f || int(Load<int16_t>(m, f + kFighterForm)) != form) return false;
  const uint32_t player = Load<uint32_t>(m, f + 4);
  const uint32_t entry = player && Readable(m, player + 56, 4) ? Load<uint32_t>(m, player + 56) : 0;
  if (!entry || !Readable(m, entry, 0x14)) return false;
  Store<uint16_t>(m, entry + 6, uint16_t(form));
  REXLOG_INFO("[Training] reset: player {} stays in form {}", p + 1, form);
  return true;
}
}  // namespace

extern "C" REX_FUNC(sub_82181A08) {
  if (!KeepFormOnReset(0)) __imp__sub_82181A08(ctx, base);
}

extern "C" REX_FUNC(sub_82181AE0) {
  if (!KeepFormOnReset(1)) __imp__sub_82181AE0(ctx, base);
}

// Leaving the fight for the character select: a restart queues the fight again instead.
extern "C" REX_FUNC(sub_8224E768) {
  if (ctx.r3.u32 == 1 && g_restart_armed.exchange(false)) {
    g_force_choice.store(-100);
    g_force_applied.store(false);
    REXLOG_INFO("[Training] restart: the fight starts again (same characters and stage, forms P1 {} P2 {})",
                g_set.form[0].load(), g_set.form[1].load());
    ctx.r3.u64 = 6;
    ctx.r4.u64 = 0;
    sub_82232AD8(ctx, base);
    return;
  }
  __imp__sub_8224E768(ctx, base);
}

// ======================================================================== UI
namespace {

constexpr ImU32 kWhite = IM_COL32(255, 255, 255, 255);
constexpr ImU32 kDim = IM_COL32(175, 165, 145, 255);
constexpr ImU32 kGold = IM_COL32(255, 205, 60, 255);
constexpr ImU32 kCyan = IM_COL32(120, 225, 255, 255);
constexpr ImU32 kGreen = IM_COL32(90, 235, 110, 255);
constexpr ImU32 kYellow = IM_COL32(255, 220, 60, 255);
constexpr ImU32 kRed = IM_COL32(255, 80, 70, 255);

enum class RowKind { kChoice, kAction, kText };
struct Row {
  RowKind kind = RowKind::kChoice;
  std::string label, value, help;
  std::function<void(int)> change;
  std::function<void()> activate;
};

std::string SlotName(int v) {
  if (v == 0) return "Off";
  if (v >= kChoiceAction && v - kChoiceAction < ActionCount()) return Actions()[size_t(v - kChoiceAction)].name;
  if (v == kSlots + 1) return "Random Slot";
  const size_t n = RecordingLength(v - 1);
  return n ? fmt::format("Slot {} ({:.1f} s)", v, double(n) / 60.0) : fmt::format("Slot {} (empty)", v);
}

void Cycle(std::atomic<int>& a, int dir, int count) { a.store(((a.load() + dir) % count + count) % count); }

class TrainingPanel final : public rex::ui::ImGuiDialog {
 public:
  TrainingPanel(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate,
                std::function<void(std::function<void()>)> defer)
      : ImGuiDialog(drawer), immediate_(immediate), defer_(std::move(defer)), pad_(std::make_shared<SharedPad>()) {}
  ~TrainingPanel() override {
    if (open_) Close();
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    ImGui::SetCurrentContext(io.Ctx);
    auto* m = Mem();
    const bool training = g.active && m;
    if (!open_ && g_open_panel.exchange(false) && training) {
      Open();
    }
    if (!open_ && !training) return;
    art_ = BurstLimitSharedMenuArt();
    if (art_ && !art_->Ready(immediate_)) art_ = nullptr;
    const float width = std::min(io.DisplaySize.x, io.DisplaySize.y * 16.0f / 9.0f);
    const float height = width * 9.0f / 16.0f;
    origin_ = ImVec2((io.DisplaySize.x - width) * 0.5f, (io.DisplaySize.y - height) * 0.5f);
    u_ = height / 720.0f;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (open_) {
      // The pause flag can read clear for a frame while the pause menu settles (seen right after a
      // recording): only a fight that runs on for a while (or no Training at all) closes the panel.
      const double now = ImGui::GetTime();
      if (Paused(m)) {
        unpaused_since_ = -1.0;
      } else if (unpaused_since_ < 0.0) {
        unpaused_since_ = now;
      }
      if (!training || (unpaused_since_ >= 0.0 && now - unpaused_since_ > 0.4 && now - opened_at_ > 0.6)) {
        Close(!training ? "not training" : "the fight runs again");
        return;
      }
      if (!pad_->pending && defer_) {
        pad_->pending = true;
        defer_([pad = pad_]() {
          pad->state = ReadPad();
          pad->valid = true;
          pad->pending = false;
        });
      }
      HandleInput(ImGui::GetTime());
      if (open_) DrawPanel(dl);
      return;
    }
    if (rex::ui::QuickMenuDialog::IsOpen()) return;  // the settings menu (F1) is on top: nothing over it
    if (g_paused_menu.load()) {
      DrawPauseHint(dl);
    } else if (!Paused(m)) {
      DrawHud(dl);
    }
  }

 private:
  struct SharedPad {
    uint16_t state = 0;
    bool valid = false;
    bool pending = false;
  };
  static uint16_t ReadPad() {
    auto* input = Input();
    if (!input) return 0;
    uint16_t buttons = 0;
    for (uint32_t user = 0; user < rex::input::kMaxGuestUsers; ++user) {
      rex::input::X_INPUT_STATE st = {};
      if (input->GetStateForUI(user, &st) != rex::X_RESULT(0)) continue;
      buttons |= uint16_t(st.gamepad.buttons);
      if (st.gamepad.thumb_ly > 16000) buttons |= kPadUp;
      if (st.gamepad.thumb_ly < -16000) buttons |= kPadDown;
      if (st.gamepad.thumb_lx > 16000) buttons |= kPadRight;
      if (st.gamepad.thumb_lx < -16000) buttons |= kPadLeft;
    }
    return buttons;
  }

  ImVec2 At(float x, float y) const { return ImVec2(origin_.x + x * u_, origin_.y + y * u_); }

  float Text(ImDrawList* dl, float x, float y, float size, const std::string& text, ImU32 color) {
    if (art_) return art_->Text(dl, At(x, y), size * u_, text, color) / u_;
    dl->AddText(nullptr, size * u_, At(x, y), color, text.c_str());
    return TextWidth(size, text);
  }
  float TextWidth(float size, const std::string& text) {
    if (art_) return art_->Text(nullptr, ImVec2(), size * u_, text, 0) / u_;
    return ImGui::CalcTextSize(text.c_str()).x * size / std::max(1.0f, ImGui::GetFontSize());
  }
  void Quad(ImDrawList* dl, float x0, float y0, float x1, float y1, ImU32 top, ImU32 bottom) {
    dl->AddRectFilledMultiColor(At(x0, y0), At(x1, y1), top, top, bottom, bottom);
  }

  void Open() {
    open_ = true;
    opened_at_ = ImGui::GetTime();
    unpaused_since_ = -1.0;
    g_panel_open.store(true);
    focus_right_ = false;
    pad_seen_ = false;
    pad_->valid = false;
    back_held_ = false;
    if (auto* in = Input()) {
      in->AddUIInputBlocker();
      blocking_ = true;
    }
    BurstLimitPlayMenuSound(5);
    REXLOG_INFO("[Training] panel opened");
  }
  void Close(const char* why = "") {
    REXLOG_INFO("[Training] panel close: {}", why);
    open_ = false;
    g_panel_closed_ms.store(NowMs());
    g_panel_open.store(false);
    if (blocking_) {
      blocking_ = false;
      if (auto* in = Input()) in->RemoveUIInputBlocker();
    }
    SaveSettingsFile();
    REXLOG_INFO("[Training] panel closed");
  }
  // Close the panel and the pause menu (Continue).
  void Resume() {
    Close();
    g_force_applied.store(false);
    g_force_set_ms.store(NowMs());
    g_force_choice.store(0);
  }

  static std::vector<std::string> Categories() {
    return {"Practice Settings", "Transformation", "Recording", "Restart / Position", "Display Settings",
            "Shortcuts", "Restore All Defaults"};
  }

  std::vector<Row> Rows(int cat) {
    std::vector<Row> rows;
    auto choice = [&](std::string label, std::string value, std::string help, std::function<void(int)> change) {
      Row r;
      r.label = std::move(label);
      r.value = std::move(value);
      r.help = std::move(help);
      r.change = std::move(change);
      rows.push_back(std::move(r));
    };
    auto action = [&](std::string label, std::string help, std::function<void()> act) {
      Row r;
      r.kind = RowKind::kAction;
      r.label = std::move(label);
      r.help = std::move(help);
      r.activate = std::move(act);
      rows.push_back(std::move(r));
    };
    auto text = [&](std::string label, std::string value) {
      Row r;
      r.kind = RowKind::kText;
      r.label = std::move(label);
      r.value = std::move(value);
      rows.push_back(std::move(r));
    };
    static const char* kOpp[] = {"Game Setting", "Stand", "Repeat Action", "CPU (Battle)", "Recording Playback"};
    static const char* kGuard[] = {"Game Setting", "No Guard", "Guard All", "After First Hit", "Random"};
    static const char* kGauge[] = {"Normal", "Infinite"};
    switch (cat) {
      case 0:
        choice("Opponent Actions", kOpp[g_set.opp_action.load()],
               "What the dummy does. Game Setting = the game's own CPU Settings (Training Settings > CPU "
               "Settings). Repeat Action = the action below about every 1.5 s. Recording Playback loops the "
               "playback slot.",
               [](int d) { Cycle(g_set.opp_action, d, kOppCount); });
        choice("Repeated Action", Actions()[size_t(std::clamp(g_set.opp_move.load(), 0, ActionCount() - 1))].name,
               "The action for Repeat Action: Mega Crush, Heavy Smash, Aura Spark, side steps / side dashes, "
               "dashes, Teleport (behind you, no attack) / Teleport + Attack. Teleports need Aura Spark: the dummy "
               "enters it first when its Ki is full (Opponent Ki: Infinite keeps it on).",
               [](int d) { Cycle(g_set.opp_move, d, ActionCount()); });
        choice("Neutral Guard", kGuard[g_set.guard.load()],
               "The dummy's guard. After First Hit = takes the first hit, guards the rest. Random picks again "
               "each time the dummy recovers.",
               [](int d) { Cycle(g_set.guard, d, kGuardCount); });
        choice("Wake Up Action", SlotName(g_set.wake_slot.load()),
               "What the dummy does on its first free frame after a knockdown (reversal): a recording or a "
               "built-in action.",
               [](int d) { Cycle(g_set.wake_slot, d, ChoiceCount()); });
        choice("Action After Block", SlotName(g_set.block_slot.load()),
               "What the dummy does on its first free frame after blocking: a recording or a built-in action.",
               [](int d) { Cycle(g_set.block_slot, d, ChoiceCount()); });
        choice("Action After Hit", SlotName(g_set.hit_slot.load()),
               "What the dummy does after being hit: a recording or a built-in action. When: After Hit Timing.",
               [](int d) { Cycle(g_set.hit_slot, d, ChoiceCount()); });
        {
          static const char* kHitN[] = {"On Recovery", "1st Hit", "2nd Hit", "3rd Hit", "4th Hit", "5th Hit",
                                        "Random 1-5"};
          choice("After Hit Timing", kHitN[std::clamp(g_set.hit_n.load(), 0, 6)],
                 "On Recovery = the first free frame after the combo. Nth Hit = right on that hit of your combo, "
                 "while the dummy is still hit (train against Mega Crush and other combo breakers); only what the "
                 "game lets a hit fighter do comes out - Mega Crush needs the dummy's Ki (Opponent Ki: Infinite).",
                 [](int d) { Cycle(g_set.hit_n, d, 7); });
        }
        choice("Player Health", kGauge[g_set.hp[0].load()], "Infinite keeps your health full.",
               [](int d) { Cycle(g_set.hp[0], d, kGaugeCount); });
        choice("Opponent Health", kGauge[g_set.hp[1].load()],
               "Normal = the game's Training refill after each combo. Infinite keeps it full on every frame.",
               [](int d) { Cycle(g_set.hp[1], d, kGaugeCount); });
        choice("Player Ki", kGauge[g_set.ki[0].load()], "Infinite keeps your Ki gauge full.",
               [](int d) { Cycle(g_set.ki[0], d, kGaugeCount); });
        choice("Opponent Ki", kGauge[g_set.ki[1].load()], "Infinite keeps the dummy's Ki gauge full.",
               [](int d) { Cycle(g_set.ki[1], d, kGaugeCount); });
        choice("Player Stun Gauge", g_set.stun[0].load() ? "Never Stun" : "Normal",
               "The gray gauge above your health bar. Never Stun keeps it empty: you never get stunned (dizzy).",
               [](int d) { Cycle(g_set.stun[0], d, 2); });
        choice("Opponent Stun Gauge", g_set.stun[1].load() ? "Never Stun" : "Normal",
               "The gray gauge above the dummy's health bar fills with your hits; full = the dummy is stunned. "
               "Never Stun keeps it empty, so long combos never stun the dummy.",
               [](int d) { Cycle(g_set.stun[1], d, 2); });
        break;
      case 1: {
        for (int p = 0; p < 2; ++p) {
          const int c = g_chars[p].load();
          const int count = std::max(1, std::min(BurstLimitFormCount(uint32_t(c)), g_max_form[p].load() + 1));
          if (g_set.form[p].load() >= count) g_set.form[p].store(0);
          const char* name = BurstLimitFormName(uint32_t(c), g_set.form[p].load());
          choice(p == 0 ? "Player Transformation" : "Opponent Transformation", name ? name : "Normal",
                 count > 1 ? "The form this fighter starts in. Apply it with Restart With Forms."
                           : "This character has no other forms (or none unlocked yet).",
                 [p, count](int d) { Cycle(g_set.form[p], d, count); });
        }
        action("Restart With Forms",
               "Starts the fight again with these forms - no character select (about 6 s). The CPU settings "
               "are kept.",
               [this]() {
                 g_req_restart.store(true);
                 Close();
               });
        break;
      }
      case 2:
        choice("Recording Slot", SlotName(g_set.slot.load()),
               "The slot Record writes and Play uses. In the fight: Back + LB / RB.", [](int d) {
                 g_set.slot.store(((g_set.slot.load() - 1 + d) % kSlots + kSlots) % kSlots + 1);
               });
        action("Record",
               "Back to the fight with the dummy under your control. Back + X starts recording, Back + X "
               "again stops and saves. Back + B cancels.",
               [this]() {
                 g_req_record.store(true);
                 Resume();
               });
        action("Play", "Back to the fight and play the slot once / in a loop (Back + Y in the fight).", [this]() {
          g_req_play.store(true);
          Resume();
        });
        choice("Playback Slot", g_set.play_slot.load() ? "Random (filled slots)" : "Recording Slot",
               "Which slot Play and Back + Y use: the Recording Slot above, or a random filled slot each time. "
               "Back + LB / RB in the fight picks a slot and turns Random off.",
               [](int d) { Cycle(g_set.play_slot, d, 2); });
        choice("Playback Repeat", g_set.play_loop.load() ? "Loop" : "Once", "Play once or over and over.",
               [](int d) { Cycle(g_set.play_loop, d, 2); });
        action("Clear Slot", "Deletes the recording in this slot.", []() {
          const int s = g_set.slot.load() - 1;
          {
            std::lock_guard<std::mutex> lock(g_rec_mutex);
            g_recs[size_t(s)].clear();
          }
          SaveRecording(s);
        });
        break;
      case 3:
        {
          static const char* kLoc[] = {"Current", "Ground", "Sky"};
          choice("Reset Location", kLoc[g_set.reset_loc.load()],
                 "Where Reset Position puts the fight: Current = the stage you are on; Ground / Sky = the stage's own "
                 "transition (its cinematic) first when needed. Stages without a sky version stay where they are.",
                 [](int d) { Cycle(g_set.reset_loc, d, 3); });
        }
        choice("Position", g_set.swapped.load() ? "Swapped Sides" : "Default",
               "Where Reset Position puts the fighters.", [](int d) { Cycle(g_set.swapped, d, 2); });
        action("Reset Position", "Back to the fight with the fighters at their start positions (sides swapped if set). "
               "Back + A in the fight does it instantly.",
               [this]() {
                 g_req_reset.store(true);  // runs on the first fight tick after the pause closes
                 Resume();
               });
        action("Restart Fight", "Starts the fight again (with the Transformation settings).", [this]() {
          g_req_restart.store(true);
          Close();
        });
        break;
      case 4: {
        static const char* kInfo[] = {"Hide", "Player", "Opponent", "Both"};
        choice("Attack Info", kInfo[g_set.info.load()],
               "Panels with damage, combo damage, startup and frame advantage, measured live in the fight.",
               [](int d) { Cycle(g_set.info, d, 4); });
        choice("Frame Info", g_set.frames.load() ? "Show" : "Hide",
               "Startup, frame advantage (+ green, - yellow, punishable red) and Defense: the fighter's own "
               "frames back after Guard / Hit / Evade / Aura Guard (+ = it acts first). ~ = approximate (an evade, "
               "Aura Guard, or the last hit of a string). Frames = game ticks (60/s).",
               [](int d) { Cycle(g_set.frames, d, 2); });
        choice("Recording Status", g_set.hud.load() ? "Show" : "Hide", "The REC / PLAY line at the top.",
               [](int d) { Cycle(g_set.hud, d, 2); });
        choice("Online Rooms", g_set.online_watch.load() ? "Watch" : "Off",
               "Train while you wait for an online match: Watch shows the open Player Match rooms of this version "
               "at the top (read from the online lobby every 10 s) and tells you when one opens. Join it from "
               "Pause > Main Menu > Online > Player Match.",
               [](int d) { Cycle(g_set.online_watch, d, 2); });
        text("Command History", "Training Settings > Display");
        text("Damage Numbers", "Training Settings > Damage");
        break;
      }
      case 5:
        text("Back (pause menu)", "Training+ options");
        text("Back (fight)", "Pause + Training+");
        text("Back + X", "Control dummy / Record / Save");
        text("Back + Y", "Play / Stop");
        text("Back + A", "Reset Position");
        text("Back + B", "Cancel");
        text("Back + LB / RB", "Slot (record + play)");
        break;
      case 6:
        action("Restore All Defaults", "Every Training+ option back to its default (recordings are kept).", []() {
          g_set.opp_action = kOppGame;
          g_set.guard = kGuardGame;
          g_set.wake_slot = 0;
          g_set.block_slot = 0;
          g_set.hit_slot = 0;
          g_set.hit_n = 0;
          g_set.opp_move = 0;
          g_set.hp[0] = kGaugeNormal;
          g_set.hp[1] = kGaugeNormal;
          g_set.ki[0] = kGaugeNormal;
          g_set.ki[1] = kGaugeNormal;
          g_set.stun[0] = 0;
          g_set.stun[1] = 0;
          g_set.play_slot = 0;
          g_set.play_loop = 0;
          g_set.swapped = 0;
          g_set.reset_loc = 0;
          g_set.info = 3;
          g_set.frames = 1;
          g_set.hud = 1;
          g_set.online_watch = 0;
          SaveSettingsFile();
        });
        break;
    }
    return rows;
  }

  void Enter(const std::vector<Row>& rows) {
    int r = 0;
    while (r < int(rows.size()) && rows[size_t(r)].kind == RowKind::kText) ++r;
    if (r >= int(rows.size())) return;
    focus_right_ = true;
    row_ = r;
    BurstLimitPlayMenuSound(1);
  }

  void HandleInput(double now) {
    if (!pad_->valid) return;
    const uint16_t buttons = pad_->state;
    if (!pad_seen_) {
      pad_seen_ = true;
      last_ = buttons;
      return;
    }
    const uint16_t pressed = buttons & ~last_;
    last_ = buttons;
    int dir = 0;
    if (buttons & kPadUp) dir = 1;
    else if (buttons & kPadDown) dir = 2;
    else if (buttons & kPadLeft) dir = 3;
    else if (buttons & kPadRight) dir = 4;
    bool fire = false;
    if (dir != rep_dir_) {
      rep_dir_ = dir;
      rep_time_ = now + 0.4;
      fire = dir != 0;
    } else if (dir && now >= rep_time_) {
      rep_time_ = now + 0.09;
      fire = true;
    }
    const int cats = int(Categories().size());
    std::vector<Row> rows = Rows(cat_);
    if (fire) {
      if (dir == 1 || dir == 2) {
        const int step = dir == 1 ? -1 : 1;
        if (!focus_right_) {
          cat_ = (cat_ + step + cats) % cats;
          row_ = 0;
          scroll_ = 0;
        } else if (!rows.empty()) {
          int r = row_;
          for (size_t i = 0; i < rows.size(); ++i) {
            r = (r + step + int(rows.size())) % int(rows.size());
            if (rows[size_t(r)].kind != RowKind::kText) break;
          }
          row_ = r;
        }
        BurstLimitPlayMenuSound(0);
      } else if (focus_right_ && row_ < int(rows.size()) && rows[size_t(row_)].change) {
        rows[size_t(row_)].change(dir == 3 ? -1 : 1);
        BurstLimitPlayMenuSound(0);
      } else if (!focus_right_ && dir == 4) {
        Enter(rows);
      } else if (focus_right_ && dir == 3) {
        focus_right_ = false;
        BurstLimitPlayMenuSound(2);
      }
    }
    if (pressed & kPadA) {
      if (!focus_right_) {
        Enter(rows);
      } else if (row_ < int(rows.size()) && rows[size_t(row_)].activate) {
        BurstLimitPlayMenuSound(1);
        REXLOG_INFO("[Training] panel: {}", rows[size_t(row_)].label);
        rows[size_t(row_)].activate();
        return;
      }
    }
    if (pressed & kPadB) back_held_ = true;
    if (back_held_ && !(buttons & kPadB)) {
      back_held_ = false;
      BurstLimitPlayMenuSound(2);
      if (focus_right_) {
        focus_right_ = false;
      } else {
        Close("B");
        return;
      }
    }
    if (pressed & kPadBack) {
      Close("Back");
    }
  }

  void DrawPanel(ImDrawList* dl) {
    const auto cats = Categories();
    const std::vector<Row> rows = Rows(cat_);
    if (row_ >= int(rows.size())) row_ = 0;
    const float x0 = 60, x1 = 1220, y0 = 66, y1 = 640;
    const float header = 54, footer = 50;
    // Solid under the game-style panel (its body is slightly see-through over the pause menu).
    dl->AddRectFilled(At(x0 + 6, y0 + 6), At(x1 - 6, y1 - 6), IM_COL32(18, 8, 14, 255), 14 * u_);
    if (art_) {
      art_->Panel(dl, At(x0, y0), At(x1, y1), At(0, y0 + header).y, At(0, y1 - footer).y, u_ * 1.5f, 0.97f);
    } else {
      dl->AddRectFilled(At(x0, y0), At(x1, y1), IM_COL32(20, 12, 30, 240), 12 * u_);
    }
    // The pause menu's gold over the body.
    Quad(dl, x0 + 4, y0 + header, x1 - 4, y1 - footer, IM_COL32(120, 70, 0, 120), IM_COL32(70, 30, 0, 150));
    float tx = x0 + 24;
    tx += Text(dl, tx, y0 + 8, 38, "TRAINING+", kWhite);
    Text(dl, tx + 18, y0 + 20, 22, "recomp training options", kDim);
    const float split = 390;
    for (size_t i = 0; i < cats.size(); ++i) {
      const float y = y0 + header + 14 + float(i) * 42;
      const bool sel = int(i) == cat_;
      if (sel) {
        Quad(dl, x0 + 14, y - 3, split - 10, y + 35, focus_right_ ? IM_COL32(150, 90, 10, 190) : IM_COL32(255, 160, 20, 240),
             focus_right_ ? IM_COL32(110, 60, 0, 190) : IM_COL32(200, 95, 0, 240));
      }
      Text(dl, x0 + 28, y + 1, 28, cats[i], sel ? kWhite : IM_COL32(230, 220, 200, 255));
    }
    dl->AddLine(At(split, y0 + header + 8), At(split, y1 - footer - 74), IM_COL32(194, 180, 142, 170), 2 * u_);
    const int visible = 10;
    if (row_ < scroll_) scroll_ = row_;
    if (row_ >= scroll_ + visible) scroll_ = row_ - visible + 1;
    if (int(rows.size()) <= visible) scroll_ = 0;
    for (int i = scroll_; i < int(rows.size()) && i < scroll_ + visible; ++i) {
      const Row& r = rows[size_t(i)];
      const float y = y0 + header + 14 + float(i - scroll_) * 40;
      const bool sel = focus_right_ && i == row_;
      if (sel) {
        Quad(dl, split + 12, y - 3, x1 - 18, y + 33, IM_COL32(255, 160, 20, 240), IM_COL32(200, 95, 0, 240));
      } else {
        Quad(dl, split + 12, y - 3, x1 - 18, y + 33, IM_COL32(0, 0, 0, (i % 2) ? 40 : 70), IM_COL32(0, 0, 0, (i % 2) ? 40 : 70));
      }
      Text(dl, split + 26, y + 1, 26, r.label, r.kind == RowKind::kText ? kDim : kWhite);
      if (!r.value.empty()) {
        const float w = TextWidth(26, r.value);
        const float vx = x1 - 56 - w;
        Text(dl, vx, y + 1, 26, r.value, r.kind == RowKind::kText ? kDim : (sel ? kWhite : kCyan));
        if (sel && r.change) {
          Text(dl, vx - 24, y + 1, 26, "<", kWhite);
          Text(dl, x1 - 44, y + 1, 26, ">", kWhite);
        }
      }
    }
    if (scroll_ + visible < int(rows.size())) Text(dl, x1 - 46, y1 - footer - 100, 22, "more", kGold);
    std::string help;
    if (focus_right_ && row_ < int(rows.size())) {
      help = rows[size_t(row_)].help;
    } else {
      static const char* kCatHelp[] = {"Dummy actions, guard, reversals and gauges.",
                                       "Start the fight again in other forms - no character select.",
                                       "Record the dummy and play it back (5 slots, kept between sessions).",
                                       "Reset the positions or restart the fight.",
                                       "Info panels with live damage and frame data.",
                                       "Controller shortcuts in the fight.",
                                       "Every Training+ option back to its default."};
      help = kCatHelp[std::clamp(cat_, 0, 6)];
    }
    float hy = y1 - footer - 66;
    dl->AddLine(At(x0 + 20, hy - 6), At(x1 - 20, hy - 6), IM_COL32(194, 180, 142, 120), 1.5f * u_);
    if (art_) {
      const auto lines = art_->Wrap(22 * u_, help, (x1 - x0 - 60) * u_);
      for (size_t i = 0; i < lines.size() && i < 2; ++i, hy += 26) Text(dl, x0 + 30, hy, 22, lines[i], kGold);
    } else {
      Text(dl, x0 + 30, hy, 22, help, kGold);
    }
    float px = x0 + 30;
    const float py = y1 - footer + 10;
    auto prompt = [&](int icon, const std::string& label) {
      if (art_) {
        art_->Icon(dl, icon, At(px, py), 30 * u_, kWhite);
        px += 34;
      }
      px += Text(dl, px, py + 1, 26, label, kWhite) + 28;
    };
    prompt(BurstLimitMenuArt::kButtonA, "Confirm");
    prompt(BurstLimitMenuArt::kButtonB, "Back");
    px += Text(dl, px, py + 1, 26, "Left / Right  Change", kWhite) + 28;
    Text(dl, px, py + 1, 26, "BACK  Close", kWhite);
  }

  void DrawPauseHint(ImDrawList* dl) {
    const std::string a = "BACK", b = "Training+ options";
    const float w = TextWidth(26, a) + 12 + TextWidth(26, b);
    const float x0 = 640 - w * 0.5f - 18, x1 = 640 + w * 0.5f + 18, y0 = 632, y1 = 668;
    Quad(dl, x0, y0, x1, y1, IM_COL32(0, 0, 0, 210), IM_COL32(40, 20, 0, 210));
    dl->AddRect(At(x0, y0), At(x1, y1), IM_COL32(194, 180, 142, 255), 6 * u_, 0, 2 * u_);
    float x = x0 + 18;
    x += Text(dl, x, y0 + 4, 26, a, kGold) + 12;
    Text(dl, x, y0 + 4, 26, b, kWhite);
  }

  void DrawOnline(ImDrawList* dl) {
    if (!g_set.online_watch.load()) return;
    OnlineWatch w;
    {
      std::lock_guard<std::mutex> lock(g_online_mutex);
      w = g_online;
    }
    std::string line;
    ImU32 color = kDim;
    if (!w.valid) {
      line = w.error ? "ONLINE  lobby not reachable" : "ONLINE  checking...";
    } else if (w.open == 0) {
      line = fmt::format("ONLINE  no open room   ({} on this version)", w.online);
    } else {
      line = fmt::format("ONLINE  {} open room{}: ", w.open, w.open == 1 ? "" : "s");
      for (size_t i = 0; i < w.hosts.size() && i < 3; ++i) line += (i ? ", " : "") + w.hosts[i];
      if (w.hosts.size() > 3) line += ", ...";
      color = kGreen;
    }
    const float tw = TextWidth(18, line);
    const float x = 640 - tw * 0.5f;
    Quad(dl, x - 12, 182, x + tw + 12, 206, IM_COL32(0, 0, 0, 150), IM_COL32(0, 0, 0, 150));
    Text(dl, x, 184, 18, line, color);
  }

  void DrawHud(ImDrawList* dl) {
    DrawOnline(dl);
    std::string status;
    ImU32 color = kWhite;
    const RecState st = RecState(g_rec_state.load());
    if (g_set.hud.load()) {
      if (st == RecState::kControl) {
        status = fmt::format("DUMMY CONTROL  -  Back + X: record slot {}", g_set.slot.load());
        color = kYellow;
      } else if (st == RecState::kRecording) {
        status = fmt::format("REC  slot {}   {:.1f} s   (Back + X: save)", g_set.slot.load(), g_rec_ticks.load() / 60.0);
        color = kRed;
      } else if (g_play_action_shown.load() >= 0 && g_play_action_shown.load() < ActionCount()) {
        status = fmt::format("ACTION  {}", Actions()[size_t(g_play_action_shown.load())].name);
        color = kGreen;
      } else if (g_play_slot_shown.load() >= 0) {
        status = fmt::format("PLAY  slot {}{}   {:.1f} / {:.1f} s", g_play_slot_shown.load() + 1,
                             g_play_random_shown.load() ? " (random)" : "", g_play_tick_shown.load() / 60.0,
                             g_play_len_shown.load() / 60.0);
        color = kGreen;
      }
    }
    {
      std::lock_guard<std::mutex> lock(g_notice_mutex);
      if (NowMs() < g_notice_until.load() && !g_notice.empty()) {
        if (status.empty()) color = kWhite;
        status = status.empty() ? g_notice : status + "   |   " + g_notice;
      }
    }
    if (!status.empty()) {
      const float w = TextWidth(24, status);
      const float x = 640 - w * 0.5f;
      Quad(dl, x - 16, 142, x + w + 16, 174, IM_COL32(0, 0, 0, 170), IM_COL32(0, 0, 0, 170));
      Text(dl, x, 145, 24, status, color);
    }
    const int info = g_set.info.load();
    if (!info) return;
    SideInfo s[2];
    float dist;
    {
      std::lock_guard<std::mutex> lock(g_info_mutex);
      if (!g_info_valid) return;
      s[0] = g_info[0];
      s[1] = g_info[1];
      dist = g_distance;
    }
    for (int p = 0; p < 2; ++p) {
      if (info & (1 << p)) DrawInfo(dl, p == 0 ? 16.0f : 1280.0f - 16.0f - 300.0f, s[p], dist);
    }
  }

  void DrawInfo(ImDrawList* dl, float x, const SideInfo& me, float dist) {
    struct Line {
      std::string label, value;
      ImU32 color;
    };
    std::vector<Line> lines;
    lines.push_back({"Total Damage", std::to_string(me.total_damage), kWhite});
    lines.push_back({"Combo Damage", fmt::format("{} ({:.0f}%)", me.combo_damage, 100.0 * me.combo_damage / std::max(1, me.def_max_hp)), kWhite});
    lines.push_back({"Max Combo Damage", std::to_string(me.max_combo_damage), kWhite});
    if (g_set.frames.load()) {
      lines.push_back({"Attack Startup", me.startup > 0 ? fmt::format("{}F", me.startup) : "---", kWhite});
      std::string adv = "---";
      ImU32 c = kWhite;
      if (me.advantage_valid) {
        const int a = me.advantage;
        if (me.advantage_block) {
          adv = fmt::format("{:+d} block {}", a, a <= -kPunish ? "Punishable" : "Safe");
        } else {
          adv = fmt::format("{:+d} hit", a);
        }
        c = a > 0 ? kGreen : (a <= -kPunish ? kRed : (a < 0 ? kYellow : kWhite));
      }
      lines.push_back({"Frame Advantage", adv, c});
      std::string def = "---";
      ImU32 dc = kWhite;
      if (me.def_context) {
        def = fmt::format("{} {:+d}{}", me.def_context, me.def_advantage, me.def_approx ? " ~" : "");
        dc = me.def_advantage > 0 ? kGreen : (me.def_advantage < 0 ? kYellow : kWhite);
      }
      lines.push_back({"Defense", def, dc});
      lines.push_back({"Hit Property", me.props.empty() ? "---" : me.props, kWhite});
    }
    lines.push_back({"Status", StatusName(me.state, me.air), kWhite});
    lines.push_back({"Distance", fmt::format("{:.1f}", dist / 10.0f), kWhite});
    const float w = 300, lh = 20;
    const float y0 = 292;  // under the game's own damage numbers
    const float h = float(lines.size()) * lh + 12;
    Quad(dl, x, y0, x + w, y0 + h, IM_COL32(8, 8, 16, 140), IM_COL32(8, 8, 16, 140));
    float y = y0 + 6;
    for (const Line& l : lines) {
      Text(dl, x + 10, y, 18, l.label, IM_COL32(215, 215, 225, 255));
      // A long value (hit properties of a string) is drawn smaller so it never runs into its label.
      const float room = w - 30 - TextWidth(18, l.label);
      const float size = TextWidth(18, l.value) > room ? 14.0f : 18.0f;
      Text(dl, x + w - 10 - TextWidth(size, l.value), y + (18 - size) * 0.5f, size, l.value, l.color);
      y += lh;
    }
  }

  rex::ui::ImmediateDrawer* immediate_;
  std::function<void(std::function<void()>)> defer_;
  std::shared_ptr<SharedPad> pad_;
  BurstLimitMenuArt* art_ = nullptr;
  ImVec2 origin_;
  float u_ = 1.0f;
  bool open_ = false;
  bool blocking_ = false;
  bool pad_seen_ = false;
  uint16_t last_ = 0;
  int rep_dir_ = 0;
  double rep_time_ = 0;
  bool back_held_ = false;
  bool focus_right_ = false;
  int cat_ = 0;
  int row_ = 0;
  int scroll_ = 0;
  double opened_at_ = 0.0;
  double unpaused_since_ = -1.0;
};

void PanelCommand(std::string_view) { g_open_panel.store(true); }
void SetCommand(std::string_view args) { ApplySettingLine(std::string(args)); }
void DoCommand(std::string_view args) {
  if (args == "reset") g_req_reset.store(true);
  else if (args == "restart") g_req_restart.store(true);
}

}  // namespace

REXCVAR_DEFINE_COMMAND_ARGS(training_panel, PanelCommand, "Debug", "Training+: open the panel (test)");
REXCVAR_DEFINE_COMMAND_ARGS(training_set, SetCommand, "Debug", "Training+ test: key=value (a settings.txt line)");
REXCVAR_DEFINE_COMMAND_ARGS(training_do, DoCommand, "Debug", "Training+ test: reset / restart (Back + A / Restart With Forms)");

std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateTrainingPanel(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate,
    std::function<void(std::function<void()>)> defer) {
  return std::make_unique<TrainingPanel>(drawer, immediate, std::move(defer));
}

// A Training fight is on (past FIGHT!) - burstlimit_rb2.cpp's offline frozen-screen dump only fires then (not in
// loading screens, where the render loop legitimately stops swapping).
bool BurstLimitTrainingInFight() {
  auto* m = Mem();
  return g_online_active.load() && m && Load<uint32_t>(m, kPhase) >= 2;
}

void BurstLimitTrainingSetup(const std::filesystem::path& user_data_root) {
  g_dir = user_data_root / "training";
  LoadSettingsFile();
  LoadRecordings();
  int n = 0;
  for (int s = 0; s < kSlots; ++s) n += RecordingLength(s) ? 1 : 0;
  REXLOG_INFO("[Training] Training+ data: {} ({} recordings)", g_dir.string(), n);
  if (!g_online_thread.exchange(true)) std::thread(OnlineWatchThread).detach();
}
