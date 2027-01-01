// Starting a match already transformed (Goku as a Super Saiyan, Frieza in his
// final form, ...), like some Z Chronicles battles do. The form is picked on
// the character select screen: RB / LB change it for the character under the
// cursor, next to Y's "Change Color", and a tag under the name shows it with
// the form's face (the battle HUD's, read from the game's archive).
// Online (lobby mode) each console only sees its own side's RB / LB (the host
// is side 0 / player 1 on both, the guest side 1 / player 2), so each one
// sends its side's forms to the other over the connection's side channel
// (kind 17) while the character select runs, and both load the same forms.
// Both consoles must start every fighter in the same form: a fighter one
// console starts higher can transform on the other console when it can't on
// this one, and the game's transformations wait for both consoles to load the
// new form - the transformation then repeats until the connection is dropped
// (GitHub issue #9). So online the forms come only from this match's
// exchange: the local side's own choice (sent every 250 ms, whatever was
// pressed) and the other side's table received during this character select -
// never what this process kept from earlier offline play or other opponents.
// The older direct LAN / VPN online keeps the normal forms.
//
// The match request (address at 0x841B5138, filled by the character select or
// a Z Chronicles battle) has an entry of 0x50 bytes per player:
//   +0x0 u16 character (0 Goku, 1 Kid Gohan, ... 20 Bardock)
//   +0x4 u16 highest form the character can transform into this match
//   +0x6 u16 form the character starts in - 0 in Versus / Training, set by
//          Z Chronicles battles (Goku vs Frieza: Goku 2 = SS, Frieza 3 = FINAL)
//   +0x12 u16 the start form again in those battles
// and the first entry has the battle mode at +196 (0 Z Chronicles, 2 Training).
// The character loader, sub_82181BB0, loads the model of form 0 and, when +6
// is above 0, the model of the start form too (other forms load when the
// character transforms). So the start form goes in right before it reads +6.
//
// Character select: sub_82249140 runs the screen (state at +0 of its object:
// 2 while the players pick) and each side's cursor (0 = left / 1P, 1 = right /
// 2P or CPU). Its object keeps, as 32-bit words:
//   [3 + side]                   cursor position in the side's list
//   [8 + side * 32 + position]   character in that slot (21 = RANDOM; the game
//                                takes 100 off values of 100 and up)
// The menu task that runs the screen (Versus, Training, ...) keeps a block of
// 0x60 bytes per side at 0x84249080 with the side's step at +8: 0 waiting,
// 1 picking the character, 2-7 the Ultimate / Drama Piece windows, 100 done.

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/online.h>
#include <rex/net/session.h>
#include <rex/ppc.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/overlay/overlay_text.h>

#include "burstlimit_cpk.h"
#include "burstlimit_dragon.h"

// The character data gives Goku 4 costumes, Kid Gohan 4 and Teen Gohan 3, but
// the character select caps them at 2, 3 and 2: the others are only worn in Z
// Chronicles - Goku battle-damaged (vs 100% Frieza) and as Ginyu (green
// scouter), Kid Gohan in his Raditz-saga outfit, Teen Gohan battle-damaged
// (Cell Games). Their models, forms and motions are all in the game.
REXCVAR_DEFINE_BOOL(start_forms, true, "Patches",
                    "RB / LB on the character select pick the form a character starts the match "
                    "in. Online, the host's setting is used by both players");
REXCVAR_DEFINE_BOOL(story_costumes, true, "Patches",
                    "The Z Chronicles-only costumes on the character select (Y / Change Color): "
                    "Goku battle-damaged and as Ginyu, Kid Gohan's Raditz-saga outfit, Teen "
                    "Gohan battle-damaged");

// burstlimit_buttons.cpp: the button icons of the controller in use.
int BurstLimitButtonStyle();
bool BurstLimitRestyleWindowIcon(int index, int style, BurstLimitTexture& image);
// burstlimit_slots.cpp: an extra character's forms (its own highest form,
// start form 0) for a player that is one this match; true then.
bool BurstLimitSlotsStartForm(uint32_t player, uint32_t entry);
// burstlimit_mods.cpp: the file a loaded mod replaces `name` with (the last one wins).
bool BurstLimitModsReadFile(const std::string& name, std::vector<uint8_t>& data);

namespace {

constexpr uint32_t kRequestCharacter = 0x0;
constexpr uint32_t kRequestMaxForm = 0x4;
constexpr uint32_t kRequestStartForm = 0x6;
constexpr uint32_t kRequestStartForm2 = 0x12;
constexpr uint32_t kRequestStride = 0x50;
constexpr uint32_t kRequestMode = 196;
constexpr uint32_t kModeZChronicles = 0;

constexpr uint32_t kScreenPicking = 2;
constexpr uint32_t kSideBlocks = 0x84249080;
constexpr uint32_t kSideBlockStride = 0x60;
constexpr uint32_t kSideStep = 0x8;
constexpr uint32_t kStepPicking = 1;
constexpr uint32_t kStepDone = 100;

constexpr uint32_t kCharacterCount = 21;
constexpr uint32_t kButtonLB = 0x0100;
constexpr uint32_t kButtonRB = 0x0200;

// The forms each character can start in, in the game's order (its own names,
// in the tables at 0x826B9728: NORMAL, KAIOKEN, SS, ...).
constexpr int kMaxForms = 5;
constexpr const char* kForms[kCharacterCount][kMaxForms] = {
    {"Normal", "Kaioken", "Super Saiyan", "Super Saiyan 2", "Super Saiyan 4"},  // Goku (GokuSsj2Active / GokuSsj4Active)
    {"Normal", "Unlocked Potential"},                                         // Kid Gohan
    {"Normal", "Super Saiyan", "Super Saiyan 2"},                             // Teen Gohan
    {"Normal", "Super Saiyan", "Super Vegeta", "Extra Form"},                 // Vegeta (VegetaExtraActive; vegeta_extra_form_name)
    {"Normal", "Unlocked Potential"},                                         // Krillin
    {"Normal", "Super Saiyan", "Super Trunks"},                               // Trunks
    {"Normal", "Fused with Nail", "Fused with Kami"},                         // Piccolo
    {}, {}, {}, {}, {}, {},                                                   // Tien - Recoome
    {"First Form", "Second Form", "Third Form", "Final Form", "Full Power"},  // Frieza
    {}, {}, {},                                                               // Androids
    {"First Form", "Second Form", "Perfect Form", "Super Perfect"},           // Cell
    {}, {}, {},                                                               // Saibamen - Bardock
};

bool GokuSsj2Active();
bool GokuSsj4Active();
bool VegetaExtraActive();
const char* FormName(uint32_t character, int form);

int FormCount(uint32_t character) {
  int count = 0;
  while (character < kCharacterCount && count < kMaxForms && kForms[character][count]) {
    ++count;
  }
  // Goku's 4th form (Super Saiyan 2) only with the mod that brings its model.
  if (character == 0 && count > 3 && !GokuSsj2Active()) {
    count = 3;
  }
  // 5th form (Super Saiyan 4) only with its mod too.
  if (character == 0 && count > 4 && !GokuSsj4Active()) {
    count = 4;
  }
  // Vegeta's 4th form only with the mod that brings its model.
  if (character == 3 && count > 3 && !VegetaExtraActive()) {
    count = 3;
  }
  return count;
}

// The form picked per side and character, kept while the game runs (like the
// colors the game keeps per slot). Offline only for the other side online:
// see RemoteForms.
std::array<std::array<std::atomic<uint8_t>, kCharacterCount>, 2> g_forms{};

constexpr uint8_t kSideForms = rex::net::online::kGameSideKindFirst + 1;  // 17
constexpr uint8_t kFormsVersion = 1;
// How often the local side's forms go out while the character select runs.
constexpr int64_t kFormsSendMs = 250;
// The character select's logic not running for this long = the next frame
// it runs is a new character select.
constexpr int64_t kNewSelectMs = 1500;

// The game's online session block (sub_82211D70 / sub_82211E40): +28 this
// console's player + 1 (1 host, 2 guest), +288 the other console's.
constexpr uint32_t kNetSession = 0x84245E50;
constexpr uint32_t kNetSessionLocalPlayer = 28;

// Online: the other side's forms received during this character select (the
// table of a side is only ever its own console's choice), and when the local
// side's forms were last sent.
std::array<std::atomic<uint8_t>, kCharacterCount> g_remote_forms{};
std::atomic<int> g_remote_side{-1};  // the side g_remote_forms belong to; -1 none received
std::atomic<int64_t> g_forms_sent_ms{0};

// Start forms can be used: switched on (online: the host's start_forms, synced
// to the guest), and offline or online through the lobby (where they're
// exchanged). Not on the direct LAN / VPN online.
bool FormsAllowed() {
  return REXCVAR_GET(start_forms) &&
         (!rex::net::IsGameSessionOpen() || rex::net::online::IsLobbyMode());
}
// The character select's object and when its logic last ran.
std::atomic<uint32_t> g_select_object{0};
std::atomic<int64_t> g_select_seen_ms{0};

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

rex::memory::Memory* GuestMemory() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}

uint32_t LoadU32(rex::memory::Memory* memory, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(address));
}

bool OnlineForms() {
  return rex::net::IsGameSessionOpen() && rex::net::online::IsLobbyMode();
}

// Online: this console's side (0 host, 1 guest) as the game keeps it; -1
// offline or unknown.
int LocalSide(rex::memory::Memory* memory) {
  if (!memory || !OnlineForms()) {
    return -1;
  }
  const uint32_t player = LoadU32(memory, kNetSession + kNetSessionLocalPlayer);
  return (player == 1 || player == 2) ? int(player) - 1 : -1;
}

// The start form a side uses for a character: offline the side's own choice;
// online the local side's own choice, and the other side's only as received
// from its console during this character select (0 until then).
int FormFor(rex::memory::Memory* memory, uint32_t side, uint32_t character) {
  if (side > 1 || character >= kCharacterCount) {
    return 0;
  }
  if (!rex::net::IsGameSessionOpen()) {
    return g_forms[side][character].load(std::memory_order_relaxed);
  }
  const int local = LocalSide(memory);
  if (local < 0) {
    return 0;
  }
  if (int(side) == local) {
    return g_forms[side][character].load(std::memory_order_relaxed);
  }
  return g_remote_side.load(std::memory_order_acquire) == int(side)
             ? g_remote_forms[character].load(std::memory_order_relaxed)
             : 0;
}

void ForgetRemoteForms() {
  g_remote_side.store(-1, std::memory_order_release);
  for (auto& form : g_remote_forms) {
    form.store(0, std::memory_order_relaxed);
  }
}

// Online: the local side's forms to the other console.
void SendLocalForms(int local_side) {
  uint8_t packet[2 + kCharacterCount];
  packet[0] = kFormsVersion;
  packet[1] = uint8_t(local_side);
  for (uint32_t c = 0; c < kCharacterCount; ++c) {
    packet[2 + c] = g_forms[local_side][c].load(std::memory_order_relaxed);
  }
  g_forms_sent_ms.store(NowMs(), std::memory_order_relaxed);
  rex::net::online::SendGameSide(kSideForms, packet, sizeof(packet), 1);
}

// Whether guest memory can be read (the tags read the screen's object from
// the UI thread, which may run a frame after the game freed it).
bool Committed(rex::memory::Memory* memory, uint32_t address, uint32_t size) {
  auto* heap = memory->LookupHeap(address);
  rex::memory::HeapAllocationInfo info = {};
  return heap && heap->QueryRegionInfo(address, &info) &&
         (info.state & rex::memory::kMemoryAllocationCommit) &&
         uint64_t(address) + size <= uint64_t(info.base_address) + info.region_size;
}

// The character under a side's cursor; false on RANDOM or a bad slot.
bool CursorCharacter(rex::memory::Memory* memory, uint32_t object, uint32_t side,
                     uint32_t& character) {
  if (!object || side > 1) {
    return false;
  }
  const uint32_t position = LoadU32(memory, object + (3 + side) * 4);
  if (position >= 32) {
    return false;
  }
  uint32_t value = LoadU32(memory, object + (8 + side * 32 + position) * 4);
  if (value >= 100) {
    value -= 100;
  }
  character = value;
  return value < kCharacterCount;
}

uint32_t SideStep(rex::memory::Memory* memory, uint32_t side) {
  return LoadU32(memory, kSideBlocks + side * kSideBlockStride + kSideStep);
}

}  // namespace

// burstlimit_agree.cpp: the start forms as both PCs confirm them before a match loads.
int BurstLimitFormsLocalPick(uint32_t side, uint32_t character) {
  if (side > 1 || character >= kCharacterCount || !FormsAllowed()) return 0;
  return g_forms[side][character].load(std::memory_order_relaxed);
}
int BurstLimitFormsRemotePick(uint32_t side, uint32_t character) {
  if (character >= kCharacterCount || g_remote_side.load(std::memory_order_acquire) != int(side)) return 0;
  return g_remote_forms[character].load(std::memory_order_relaxed);
}
void BurstLimitFormsSetRemote(uint32_t side, uint32_t character, uint8_t form) {
  if (side > 1 || character >= kCharacterCount) return;
  g_remote_forms[character].store(std::min<uint8_t>(form, uint8_t(std::max(FormCount(character) - 1, 0))),
                                  std::memory_order_relaxed);
  g_remote_side.store(int(side), std::memory_order_release);
}

// Mid-asm hook at 0x82249174 in sub_82249140 (the character select's logic):
// r31 = the screen's object.
void BurstLimitGokuSsj2Ensure();
void BurstLimitGokuUltimatesEnsure();

void BurstLimitCharSelectFrame(PPCRegister& r31) {
  BurstLimitGokuSsj2Ensure();
  BurstLimitGokuUltimatesEnsure();
  const int64_t now = NowMs();
  const int64_t last = g_select_seen_ms.exchange(now, std::memory_order_relaxed);
  g_select_object.store(r31.u32, std::memory_order_relaxed);
  if (!FormsAllowed() || !rex::net::IsGameSessionOpen()) {
    return;
  }
  auto* memory = GuestMemory();
  const int local = LocalSide(memory);
  if (now - last > kNewSelectMs) {
    // A new character select online: only what the other console sends from
    // now on counts for its side (not an earlier opponent's or match's table).
    ForgetRemoteForms();
    REXLOG_INFO("Character select (online): this console is side {}; start forms are exchanged",
                local);
  }
  if (const auto test = rex::cvar::GetFlagByName("online_test_form"); local >= 0 && !test.empty() && test != "0") {
    for (uint32_t c = 0; c < kCharacterCount; ++c)
      g_forms[local][c].store(uint8_t(std::clamp(std::atoi(test.c_str()), 0, std::max(FormCount(c) - 1, 0))), std::memory_order_relaxed);
  }
  // The local side's forms, a few times a second for as long as the screen
  // runs - also when nothing but A was pressed (the other console then loads
  // this side in its normal form, as this console does).
  if (local >= 0 && now - g_forms_sent_ms.load(std::memory_order_relaxed) >= kFormsSendMs) {
    SendLocalForms(local);
  }
}

// Mid-asm hook at 0x8224A860 in sub_82249140, where a side's cursor checks Y
// (Change Color) when up / down weren't pressed: r19 = buttons pressed this
// frame, r30 = side, r31 = the screen's object.
void BurstLimitCharSelectButtons(PPCRegister& r19, PPCRegister& r30, PPCRegister& r31) {
  const uint32_t side = r30.u32;
  const uint32_t pressed = r19.u32;
  if (side > 1 || !FormsAllowed() || !(pressed & (kButtonRB | kButtonLB))) {
    return;
  }
  auto* memory = GuestMemory();
  // Online only this console's side picks its forms here; the other side's
  // come from its console.
  const int local = LocalSide(memory);
  if (rex::net::IsGameSessionOpen() && int(side) != local) {
    return;
  }
  uint32_t character;
  if (!memory || !CursorCharacter(memory, r31.u32, side, character)) {
    return;
  }
  const int count = FormCount(character);
  if (count < 2) {
    return;
  }
  int form = g_forms[side][character].load(std::memory_order_relaxed);
  form = (pressed & kButtonRB) ? (form + 1) % count : (form + count - 1) % count;
  g_forms[side][character].store(uint8_t(form), std::memory_order_relaxed);
  REXLOG_INFO("Character select: side {} character {} start form {} ({})", side, character, form,
              FormName(character, form));
  if (local >= 0) {
    SendLocalForms(local);
  }
}

// burstlimit_netinput.cpp's side-channel handler, for kind 17: the other PC's
// side and its start forms (network thread).
bool BurstLimitFormsOnSide(uint8_t kind, const uint8_t* body, size_t size) {
  if (kind != kSideForms) {
    return false;
  }
  if (rex::cvar::GetFlagByName("online_test_lose_forms") == "true") return true;  // test: as if lost
  const int local = LocalSide(GuestMemory());
  if (size < 2 + kCharacterCount || body[0] != kFormsVersion || local < 0 ||
      int(body[1]) != 1 - local) {
    return true;
  }
  bool changed = g_remote_side.load(std::memory_order_acquire) != int(body[1]);
  for (uint32_t c = 0; c < kCharacterCount; ++c) {
    const uint8_t form = std::min<uint8_t>(body[2 + c], uint8_t(std::max(FormCount(c) - 1, 0)));
    changed |= g_remote_forms[c].exchange(form, std::memory_order_relaxed) != form;
  }
  g_remote_side.store(int(body[1]), std::memory_order_release);
  if (changed) {
    std::string forms;
    for (uint32_t c = 0; c < kCharacterCount; ++c) {
      forms += char('0' + g_remote_forms[c].load(std::memory_order_relaxed));
    }
    REXLOG_INFO("Character select: the other player's (side {}) start forms received: {}", body[1],
                forms);
  }
  return true;
}

// Mid-asm hook at 0x8224530C in sub_82244F60 (the character select's setup),
// after it caps the color counts: r30 = the screen's object, whose words at
// +720 / +724 / +728 are the color counts of Goku, Kid Gohan and Teen Gohan.
void BurstLimitStoryCostumes(PPCRegister& r30) {
  auto* memory = GuestMemory();
  if (!memory || !r30.u32 || !REXCVAR_GET(story_costumes)) {
    return;
  }
  uint8_t* object = memory->TranslateVirtual<uint8_t*>(r30.u32);
  rex::memory::store_and_swap<uint32_t>(object + 720, 4);
  rex::memory::store_and_swap<uint32_t>(object + 724, 4);
  rex::memory::store_and_swap<uint32_t>(object + 728, 3);
}

// The battle mode of the last match loaded, for the Discord presence.
std::atomic<int> g_last_battle_mode{-1};

int BurstLimitLastBattleMode() {
  return g_last_battle_mode.load();
}

// Mid-asm hook at 0x82181E24 in sub_82181BB0 (lhz r28,6(r20)): r20 is the
// player's match request entry, r24 the player (0 or 1).
void BurstLimitStartFormLoad(PPCRegister& r20, PPCRegister& r24) {
  const uint32_t player = r24.u32;
  auto* memory = GuestMemory();
  if (player > 1 || !r20.u32 || !memory) {
    return;
  }
  BurstLimitGokuSsj2Ensure();
  uint8_t* entry = memory->TranslateVirtual<uint8_t*>(r20.u32);
  const uint16_t character = rex::memory::load_and_swap<uint16_t>(entry + kRequestCharacter);
  const uint32_t mode = LoadU32(memory, r20.u32 - player * kRequestStride + kRequestMode);
  g_last_battle_mode.store(int(mode));
  // An extra character (burstlimit_slots.cpp) plays as this character but has
  // its own forms: its RB / LB choice isn't used.
  if (BurstLimitSlotsStartForm(player, r20.u32)) {
    return;
  }
  // Z Chronicles battles set their own forms; the direct LAN / VPN online stays
  // as it is.
  if (mode == kModeZChronicles || character >= kCharacterCount || !FormsAllowed()) {
    return;
  }
  const int wanted = FormFor(memory, player, character);
  if (rex::net::IsGameSessionOpen()) {
    REXLOG_INFO("Start form (online): player {} character {} form {} ({} side)", player + 1,
                character, wanted, int(player) == LocalSide(memory) ? "this console's" : "the other");
  }
  if (wanted <= 0) {
    return;
  }
  uint16_t max_form = rex::memory::load_and_swap<uint16_t>(entry + kRequestMaxForm);
  // The highest form is the player's own (its save's unlocked forms - 0 with a
  // new save; the game exchanges it, so it's the same on both consoles).
  // Online, 0 lets the character's own forms be the limit, like before.
  if (max_form == 0 && rex::net::IsGameSessionOpen()) {
    max_form = uint16_t(std::max(FormCount(character) - 1, 0));
  }
  const uint16_t form = uint16_t(std::min<int>(wanted, max_form));
  rex::memory::store_and_swap<uint16_t>(entry + kRequestStartForm, form);
  // +0x12 is a byte; +0x13 next to it is the CPU AI level (sub_82165260), so write one byte only.
  entry[kRequestStartForm2] = uint8_t(form);
  REXLOG_INFO("Start form: player {} character {} mode {} form {}", player + 1, character, mode,
              form);
}

namespace {

// The battle HUD's faces, one per form (BUFAC_<code>.NUT), for the characters
// with forms.
constexpr const char* kFaceFiles[kCharacterCount] = {
    "GOK", "GHS", "GHM", "VGT", "KLL", "TRX", "PIC", nullptr, nullptr, nullptr, nullptr,
    nullptr, nullptr, "FRZ", nullptr, nullptr, nullptr, "CEL", nullptr, nullptr, nullptr,
};

constexpr const char* kRegions[] = {"US", "UK", "FR", "IT", "SP", "DU", "JP"};

// The game's look: the plates' orange, its outlined italic font
// (RPro_EB_fuchi64_alpha, also in the Drama Piece window) and its RB button
// (UICMN_WINDOW.NUT, beside A, B, X, Y, LB...).
constexpr ImU32 kPlateOrange = IM_COL32(243, 146, 0, 255);
constexpr int kButtonRBTexture = 5;

// The tags under the name plates of the character select: the form's face,
// RB while the side picks, and the form's name.
class StartFormTags : public rex::ui::ImGuiDialog {
 public:
  StartFormTags(rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
                std::filesystem::path game_data_root)
      : ImGuiDialog(drawer),
        immediate_drawer_(immediate_drawer),
        game_data_root_(std::move(game_data_root)) {}

  ~StartFormTags() override {
    if (loader_.joinable()) {
      loader_.join();
    }
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    if (NowMs() - g_select_seen_ms.load(std::memory_order_relaxed) > 150 || !FormsAllowed()) {
      return;
    }
    auto* memory = GuestMemory();
    const uint32_t object = g_select_object.load(std::memory_order_relaxed);
    if (!memory || !object || !Committed(memory, object, 0x400) ||
        LoadU32(memory, object) != kScreenPicking) {
      return;
    }
    LoadArt();
    RefreshButton();
    // ImGui is linked into both the runtime and this exe; draw in the
    // runtime's context (the one being drawn), not this copy's empty one.
    ImGui::SetCurrentContext(io.Ctx);
    // The game's 16:9 picture, letterboxed in the window.
    const float width = std::min(io.DisplaySize.x, io.DisplaySize.y * 16.0f / 9.0f);
    const float height = width * 9.0f / 16.0f;
    const ImVec2 origin((io.DisplaySize.x - width) * 0.5f, (io.DisplaySize.y - height) * 0.5f);
    ImDrawList* draw_list = ImGui::GetForegroundDrawList();
    // Right edge and top of each side's tag, under the name on its plate.
    static constexpr float kAnchors[2][2] = {{0.505f, 0.556f}, {0.812f, 0.648f}};
    for (uint32_t side = 0; side < 2; ++side) {
      // Only while the side picks (with RB to change it) and once it's done,
      // not while it waits its turn or has the Ultimate / Drama Piece windows.
      const uint32_t step = SideStep(memory, side);
      const bool picking = step == kStepPicking;
      uint32_t character;
      if ((!picking && step < kStepDone) || !CursorCharacter(memory, object, side, character) ||
          FormCount(character) < 2) {
        continue;
      }
      const int form = FormFor(memory, side, character);
      if (!picking && form == 0) {
        continue;
      }
      const auto& faces = faces_[character];
      // (Goku's Super Saiyan 2 has no face of its own: Super Saiyan's.)
      rex::ui::ImmediateTexture* face =
          faces.empty() ? nullptr : faces[std::min(size_t(form), faces.size() - 1)].get();
      const ImVec2 anchor(origin.x + width * kAnchors[side][0],
                          origin.y + height * kAnchors[side][1]);
      DrawTag(draw_list, anchor, height, FormName(character, form), face, picking);
    }
  }

 private:
  struct Glyph {
    ImVec2 uv0, uv1;
    float width = 0.0f, height = 0.0f;  // the cell, in pixels
    float left = 0.0f, right = 0.0f;    // the visible glyph in the cell
  };

  bool ReadFixFile(const char* file, bool regional, std::vector<uint8_t>& data) const {
    if (!regional) {
      return BurstLimitReadGameFile(game_data_root_, std::string("PAC/CMN/FIX/") + file, data);
    }
    for (const char* region : kRegions) {
      if (BurstLimitReadGameFile(game_data_root_,
                                 std::string("PAC/") + region + "/FIX/" + file, data)) {
        return true;
      }
    }
    return false;
  }

  // On the loader thread: the faces, the font and the RB button, decoded from
  // the game's archive.
  void DecodeArt() {
    for (uint32_t character = 0; character < kCharacterCount; ++character) {
      if (!kFaceFiles[character]) {
        continue;
      }
      std::vector<uint8_t> nut;
      const std::string file = std::string("BUFAC/BUFAC_") + kFaceFiles[character] + ".NUT";
      // A mod's faces first (Super Saiyan 4's is a 5th picture in Goku's file).
      if (BurstLimitModsReadFile(file, nut) && BurstLimitDecodeNut(nut, decoded_faces_[character]) &&
          !decoded_faces_[character].empty()) {
        continue;
      }
      nut.clear();
      decoded_faces_[character].clear();
      if (!ReadFixFile(file.c_str(), false, nut) ||
          !BurstLimitDecodeNut(nut, decoded_faces_[character])) {
        REXLOG_WARN("Start form tags: can't read {} from the game's files", file);
      }
    }
    std::vector<uint8_t> nfh, nut;
    std::vector<BurstLimitTexture> atlas;
    if (BurstLimitReadGameFile(game_data_root_, "PAC/CMN/CMN/RPRO_EB_FUCHI64_ALPHA.NFH", nfh) &&
        BurstLimitReadGameFile(game_data_root_, "PAC/CMN/CMN/RPRO_EB_FUCHI64_ALPHA.NUT", nut) &&
        BurstLimitParseNfh(nfh, decoded_glyphs_) && BurstLimitDecodeNut(nut, atlas) &&
        !atlas.empty()) {
      decoded_font_ = std::move(atlas[0]);
    }
    std::vector<BurstLimitTexture> window;
    if (ReadFixFile("UICMN_WINDOW.NUT", true, nut) && BurstLimitDecodeNut(nut, window) &&
        window.size() > kButtonRBTexture) {
      decoded_button_ = std::move(window[kButtonRBTexture]);
    }
  }

  std::unique_ptr<rex::ui::ImmediateTexture> MakeTexture(const BurstLimitTexture& image) const {
    if (image.rgba.empty()) {
      return nullptr;
    }
    return immediate_drawer_->CreateTexture(image.width, image.height,
                                            rex::ui::ImmediateTextureFilter::kLinear, false,
                                            image.rgba.data());
  }

  // Starts decoding the first time the screen shows, then makes the textures
  // here on the UI thread.
  void LoadArt() {
    if (!immediate_drawer_) {
      return;
    }
    if (!loader_.joinable() && !art_uploaded_) {
      loader_ = std::thread([this] {
        DecodeArt();
        art_decoded_.store(true, std::memory_order_release);
      });
    }
    if (art_uploaded_ || !art_decoded_.load(std::memory_order_acquire)) {
      return;
    }
    loader_.join();
    art_uploaded_ = true;
    for (uint32_t character = 0; character < kCharacterCount; ++character) {
      for (const BurstLimitTexture& face : decoded_faces_[character]) {
        faces_[character].push_back(MakeTexture(face));
      }
      decoded_faces_[character].clear();
    }
    font_ = MakeTexture(decoded_font_);
    if (font_) {
      for (const BurstLimitGlyph& glyph : decoded_glyphs_) {
        if (glyph.code < glyphs_.size()) {
          Glyph& g = glyphs_[glyph.code];
          g.uv0 = ImVec2(float(glyph.x) / float(font_->width),
                         float(glyph.y) / float(font_->height));
          g.uv1 = ImVec2(float(glyph.x + glyph.width) / float(font_->width),
                         float(glyph.y + glyph.height) / float(font_->height));
          g.width = glyph.width;
          g.height = glyph.height;
          g.left = glyph.left;
          g.right = glyph.right;
        }
      }
    }
    button_ = MakeTexture(decoded_button_);
    button_style_ = -1;
    decoded_font_ = {};
  }

  // RB in the button_icons style (R1, R...); decoded_button_ is the game's.
  void RefreshButton() {
    const int style = BurstLimitButtonStyle();
    if (!art_uploaded_ || style == button_style_ || decoded_button_.rgba.empty()) {
      return;
    }
    button_style_ = style;
    BurstLimitTexture image = decoded_button_;
    BurstLimitRestyleWindowIcon(kButtonRBTexture, style, image);
    if (auto texture = MakeTexture(image)) {
      button_ = std::move(texture);
    }
  }

  // Text in the game's font, `cell` tall (the font's glyph cells); returns its
  // width, drawing it only with a draw list.
  float GameText(ImDrawList* draw_list, ImVec2 position, float cell, const char* text,
                 ImU32 color) const {
    const float scale = cell / 64.0f;
    // The outlines of neighbors overlap a little, like the game's text.
    const float overlap = 3.0f * scale;
    float pen = 0.0f;
    for (const char* c = text; *c; ++c) {
      const uint8_t code = uint8_t(*c);
      if (code == ' ') {
        pen += 14.0f * scale;
        continue;
      }
      if (code >= glyphs_.size() || glyphs_[code].width == 0.0f) {
        continue;
      }
      const Glyph& g = glyphs_[code];
      if (draw_list) {
        const float x = position.x + pen - g.left * scale;
        draw_list->AddImage(reinterpret_cast<ImTextureID>(font_.get()), ImVec2(x, position.y),
                            ImVec2(x + g.width * scale, position.y + g.height * scale), g.uv0,
                            g.uv1, color);
      }
      pen += (g.right - g.left) * scale - overlap;
    }
    return pen + overlap;
  }

  // A small plate: slanted like the game's, orange frame and black outline,
  // the form's face rising out of its left end, the RB button while the side
  // picks, then the form's name.
  void DrawTag(ImDrawList* draw_list, ImVec2 right_top, float screen_height, const char* name,
               rex::ui::ImmediateTexture* face, bool with_button) const {
    const bool game_font = font_ != nullptr;
    const float cell = screen_height * 0.052f;
    const float text_size = screen_height * 0.034f;
    const float name_width = game_font ? GameText(nullptr, ImVec2(), cell, name, 0)
                                       : rex::ui::overlay_text::Measure(text_size, name).x;
    const float tag_height = cell * 0.78f;
    const float pad = tag_height * 0.28f;
    const float skew = tag_height * 0.32f;
    const float face_height = face ? tag_height * 1.95f : 0.0f;
    const float face_width = face ? face_height * float(face->width) / float(face->height) : 0.0f;
    float button_height = tag_height * 0.66f;
    float button_width = 0.0f;
    if (with_button) {
      button_width = button_ ? button_height * float(button_->width) / float(button_->height)
                             : rex::ui::overlay_text::Measure(button_height * 0.8f, "RB").x +
                                   pad * 1.2f;
    }
    const float tag_width = skew + pad + (face ? face_width + pad * 0.5f : 0.0f) +
                            (with_button ? button_width + pad * 0.6f : 0.0f) + name_width + pad +
                            skew * 0.5f;
    const ImVec2 min(right_top.x - tag_width, right_top.y);
    const ImVec2 max(right_top.x, right_top.y + tag_height);
    // Leaning right like the plates: the top edge sits `skew` further right.
    const ImVec2 corners[4] = {ImVec2(min.x + skew, min.y), ImVec2(max.x, min.y),
                               ImVec2(max.x - skew, max.y), ImVec2(min.x, max.y)};
    const float frame = std::max(2.0f, screen_height * 0.0035f);
    draw_list->AddQuad(corners[0], corners[1], corners[2], corners[3], IM_COL32(0, 0, 0, 255),
                       frame * 3.0f);
    draw_list->AddQuadFilled(corners[0], corners[1], corners[2], corners[3],
                             IM_COL32(18, 8, 4, 225));
    draw_list->AddQuad(corners[0], corners[1], corners[2], corners[3], kPlateOrange, frame);

    float x = min.x + skew * 0.5f + pad;
    if (face) {
      const ImVec2 face_max(x + face_width, max.y - frame);
      draw_list->AddImage(reinterpret_cast<ImTextureID>(face),
                          ImVec2(face_max.x - face_width, face_max.y - face_height), face_max);
      x = face_max.x + pad * 0.5f;
    }
    if (with_button) {
      const float top = min.y + (tag_height - button_height) * 0.5f;
      if (button_) {
        draw_list->AddImage(reinterpret_cast<ImTextureID>(button_.get()), ImVec2(x, top),
                            ImVec2(x + button_width, top + button_height));
      } else {
        draw_list->AddRectFilled(ImVec2(x, top), ImVec2(x + button_width, top + button_height),
                                 IM_COL32(70, 70, 70, 255), button_height * 0.45f);
        rex::ui::overlay_text::Draw(draw_list, button_height * 0.8f,
                                    ImVec2(x + pad * 0.6f, top + button_height * 0.1f),
                                    IM_COL32(255, 255, 255, 255), "RB");
      }
      x += button_width + pad * 0.6f;
    }
    if (game_font) {
      GameText(draw_list, ImVec2(x, min.y + (tag_height - cell) * 0.5f), cell, name,
               IM_COL32(255, 255, 255, 255));
    } else {
      rex::ui::overlay_text::Draw(draw_list, text_size,
                                  ImVec2(x, min.y + (tag_height - text_size * 1.2f) * 0.5f),
                                  IM_COL32(255, 255, 255, 255), name);
    }
  }

  rex::ui::ImmediateDrawer* immediate_drawer_;
  std::filesystem::path game_data_root_;
  std::thread loader_;
  std::atomic<bool> art_decoded_{false};
  bool art_uploaded_ = false;
  // Filled by the loader thread, read here once it's done.
  std::array<std::vector<BurstLimitTexture>, kCharacterCount> decoded_faces_;
  std::vector<BurstLimitGlyph> decoded_glyphs_;
  BurstLimitTexture decoded_font_;
  BurstLimitTexture decoded_button_;
  // UI thread.
  std::array<std::vector<std::unique_ptr<rex::ui::ImmediateTexture>>, kCharacterCount> faces_;
  std::unique_ptr<rex::ui::ImmediateTexture> font_;
  std::unique_ptr<rex::ui::ImmediateTexture> button_;
  int button_style_ = -1;  // the button_icons style button_ shows (-1: the game's)
  std::array<Glyph, 128> glyphs_{};
};

}  // namespace

std::unique_ptr<rex::ui::ImGuiDialog> BurstLimitCreateStartFormTags(
    rex::ui::ImGuiDrawer* drawer, rex::ui::ImmediateDrawer* immediate_drawer,
    const std::filesystem::path& game_data_root) {
  return std::make_unique<StartFormTags>(drawer, immediate_drawer, game_data_root);
}

// Whether the character select is on screen (its logic ran in the last 300 ms).
bool BurstLimitCharacterSelectActive() {
  return NowMs() - g_select_seen_ms.load(std::memory_order_relaxed) < 300;
}

// For burstlimit_quickfight.cpp: a character's forms, and the start form of a
// side as if RB / LB had picked it on the character select.
int BurstLimitFormCount(uint32_t character) {
  return FormCount(character);
}

const char* BurstLimitFormName(uint32_t character, int form) {
  return (form >= 0 && form < FormCount(character)) ? FormName(character, form) : nullptr;
}

void BurstLimitSetStartForm(uint32_t side, uint32_t character, int form) {
  if (side > 1 || character >= kCharacterCount) {
    return;
  }
  const int count = FormCount(character);
  form = std::clamp(form, 0, std::max(count - 1, 0));
  g_forms[side][character].store(uint8_t(form), std::memory_order_relaxed);
}

// --- Goku's Super Saiyan 2 (a 4th form: Normal, Kaioken, Super Saiyan, Super
// Saiyan 2), reached with RB from Super Saiyan like every transformation ---
//
// The engine already handles up to 8 forms per character (Frieza has 5); a
// character's forms are described by its 980-byte record (0x826BC2A8 + c *
// 980: +4 u16 form count, +148 + f * 64 lip-pose file, +852 + f * 16 the form:
// +0 body class, +4 size, +5 model index, +8 movement block, +12 stats block)
// and a few per-form tables. With the mod that brings its model (files
// PAC/CMN/CH/BCGOK/BCGOK0<colour>3.NUX / BCGOK003.AMB) Goku gets form 3 = his
// Super Saiyan with model index 3 and Teen Gohan's SSJ2 aura (sparks); it uses
// Super Saiyan's moves, HUD face and stats:
// - data written into the game's tables once (ApplyGokuSsj2Data);
// - model index 3 -> the mod's files (BurstLimitGokuFormModel, called by
//   BurstLimitSlotsModel at 0x8218B8F4; Goku's path tables only have 3 models
//   per colour, so index 3 would read the next colour's);
// - the moves' form masks see form 3 as form 2, and the transformation move
//   (RB, forms 0-1 only) is also allowed in form 2 (BurstLimitGokuFormMask);
// - form 3 takes form 2's override moveset chunk (BurstLimitGokuFormMoveset);
// - the battle HUD shows form 2's face (BurstLimitGokuFormHudFace);
// - form 3 is unlocked when the save has Super Saiyan (BurstLimitGokuFormUnlock).
// Transformations cost all ki (full gauge needed) like the others; a knockdown
// in a transformed form drops back to form 0 (the game's own rule).
// Everything is static data and deterministic hooks: online both PCs need the
// mod (it's part of the online version through the mods tag).

// Goku's Super Saiyan 4 (a 5th form, RB from Super Saiyan 2) works the same way:
// files PAC/CMN/CH/BCGOK/BCGOK0<colour>4.NUX / BCGOK004.AMB, model index 4, Super
// Saiyan's moves / HUD face / stats / lighting, Kaioken's red aura; it needs the
// Super Saiyan 2 mod (the chain is Super Saiyan -> 2 -> 4).
REXCVAR_DEFINE_BOOL(goku_ssj4, true, "Patches",
                    "Goku's Super Saiyan 4 (RB from Super Saiyan 2) when a mod brings its model "
                    "(PAC/CMN/CH/BCGOK/BCGOK004.NUX and .AMB) and the Super Saiyan 2 mod is on")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// Second SSJ4 skin: Goku's colour 1 in form 4 (BCGOK014.NUX) is drawn with the
// transformed (Super Saiyan) lighting and Super Saiyan's render tables, the
// look of the first SSJ4 builds; colour 0 keeps the Normal lighting.
REXCVAR_DEFINE_BOOL(goku_ssj4_skin2, true, "Patches",
                    "Goku's Super Saiyan 4 on colour 1 (second skin) uses the transformed lighting")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(goku_ssj4_aura, "0603000000 0302FF", "Patches",
                      "Goku's Super Saiyan 4 aura entry (8 bytes hex: type, level, ...); level 3 = the "
                      "mod's crimson/gold BAR entries")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(goku_ssj4_glow, "0.42 0.06 0.03 0.16 0.05 0.01", "Patches",
                      "Goku's Super Saiyan 4 outline glow: r g b of the glow, r g b of the weak second "
                      "glow (the Normal form's are blue)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_STRING(goku_fx_swap, "", "Debug",
                      "Super Saiyan 4 Goku's effects: \"bank:index=bank:index ...\" shows another one");
REXCVAR_DEFINE_STRING(goku_dragon_air, "0 6.2 0", "Patches",
                      "Goku's Dragon Fist in the air: offset of the coiling dragon from its ground "
                      "place (x to the side, y up, z along the line to the victim)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

REXCVAR_DEFINE_BOOL(goku_fx_log, false, "Debug",
                    "Log every effect spawn record of Goku's moves (id, effect index, form, action)")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);

REXCVAR_DEFINE_BOOL(goku_ssj2, true, "Patches",
                    "Goku's Super Saiyan 2 (RB from Super Saiyan) when a mod brings its model "
                    "(PAC/CMN/CH/BCGOK/BCGOK003.NUX and .AMB)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// Vegeta's 4th form: whatever model a mod brings. Its name and colours are
// settings, so the engine knows nothing about who it is.
REXCVAR_DEFINE_BOOL(vegeta_extra_form, true, "Patches",
                    "Vegeta's 4th form (RB from Super Vegeta) when a mod brings its model "
                    "(PAC/CMN/CH/BCVGT/BCVGT003.NUX and .AMB)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(vegeta_extra_form_name, "Super Saiyan 4", "Patches", "Name of Vegeta's 4th form")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(vegeta_extra_form_aura, "06030000000302FF", "Patches",
                      "Aura entry of Vegeta's 4th form (8 bytes hex: type, level, ...); empty = Super Vegeta's")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_STRING(vegeta_extra_form_glow, "0.42 0.06 0.03 0.16 0.05 0.01", "Patches",
                      "Outline glow of Vegeta's 4th form: r g b, then r g b of the weak second glow; empty = "
                      "the look's own")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_INT32(vegeta_extra_form_look, 2, "Patches",
                     "Form whose shading (render tables) Vegeta's 4th form takes: 0 Normal, 1 Super Saiyan, "
                     "2 Super Vegeta")
    .range(0, 2)
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

namespace {

constexpr uint32_t kGokuRecord = 0x826BC2A8;
constexpr uint32_t kVegeta = 3;
constexpr uint32_t kVegetaRecord = kGokuRecord + kVegeta * 980;
constexpr uint32_t kVegetaExtraForm = 3;
constexpr uint32_t kGokuSsj2Form = 3;
constexpr uint32_t kGokuSsj4Form = 4;
constexpr uint32_t kGokuSsj4KameText = 0x7FF0;  // no text bank has this id
std::atomic<bool> g_ssj2_files{false};  // the mod's model + skeleton are served
std::atomic<bool> g_ssj4_files{false};  // the SSJ4 mod's model + skeleton are served
std::atomic<bool> g_ssj2_data{false};   // the tables were written
std::atomic<bool> g_vegeta_files{false};  // the 4th form's model + skeleton are served
std::atomic<bool> g_vegeta_data{false};   // its tables were written
std::mutex g_ssj2_mutex;
std::map<std::string, uint32_t> g_ssj2_paths;  // guest copies of the paths handed out
std::set<std::string> g_ssj2_served;           // the BCGOK0c3 names the archive has
constexpr char kPartnerArst[] = "PAC/CMN/CH/BCGOK/ARST_GOP.NUX";
constexpr uint32_t kArstTable = 0x826C5B68;  // path of each character's ARST file, Goku first
uint32_t g_partner_arst = 0, g_fighter_arst = 0;
uint32_t GuestPath(rex::memory::Memory* memory, const std::string& path);
uint32_t g_skin2_tables[2] = {0, 0};           // guest copies of Goku's render tables (form 4 = SSJ's)

// A fighter's character record (0 none).
uint32_t FighterRecord(rex::memory::Memory* memory, uint32_t fighter) {
  const uint32_t player = fighter ? LoadU32(memory, fighter + 4) : 0;
  return player ? LoadU32(memory, player + 60) : 0;
}

bool IsGokuFighter(rex::memory::Memory* memory, uint32_t fighter) {
  return FighterRecord(memory, fighter) == kGokuRecord;
}

bool VegetaExtraActive() {
  return REXCVAR_GET(vegeta_extra_form) && g_vegeta_files.load(std::memory_order_relaxed);
}

const char* FormName(uint32_t character, int form) {
  if (character == kVegeta && form == int(kVegetaExtraForm)) {
    static const std::string name = REXCVAR_GET(vegeta_extra_form_name);
    if (!name.empty()) {
      return name.c_str();
    }
  }
  return kForms[character][form];
}

bool GokuSsj2Active() {
  return REXCVAR_GET(goku_ssj2) && g_ssj2_files.load(std::memory_order_relaxed);
}

bool GokuSsj4Active() {
  return GokuSsj2Active() && REXCVAR_GET(goku_ssj4) && g_ssj4_files.load(std::memory_order_relaxed);
}

// Forms 3 and 4 (SSJ2 / SSJ4) use Super Saiyan's moves, face, AI and lighting.
bool IsGokuExtraForm(uint32_t form) {
  form &= 0xFFFF;
  return (form == kGokuSsj2Form && GokuSsj2Active()) || (form == kGokuSsj4Form && GokuSsj4Active());
}

// Any added form (of the character with this record).
bool IsExtraForm(uint32_t record, uint32_t form) {
  return record == kGokuRecord ? IsGokuExtraForm(form)
                               : record == kVegetaRecord && (form & 0xFFFF) == kVegetaExtraForm &&
                                     VegetaExtraActive();
}

bool AnyExtraForm() {
  return GokuSsj2Active() || VegetaExtraActive();
}

void CopyGuest(rex::memory::Memory* memory, uint32_t to, uint32_t from, uint32_t size) {
  std::memcpy(memory->TranslateVirtual<uint8_t*>(to), memory->TranslateVirtual<uint8_t*>(from),
              size);
}

// 8 bytes of an aura entry from hex text; false = not 8 bytes.
bool ParseAura(const std::string& text, uint8_t (&aura)[8]) {
  std::string hex;
  for (char c : text) {
    if (std::isxdigit(static_cast<unsigned char>(c))) {
      hex += c;
    }
  }
  if (hex.size() != 16) {
    return false;
  }
  for (int i = 0; i < 8; ++i) {
    aura[i] = uint8_t(std::stoul(hex.substr(i * 2, 2), nullptr, 16));
  }
  return true;
}

// The outline glow (+0) and second glow (+16) of a form's first render table.
void WriteGlow(rex::memory::Memory* memory, uint32_t table, const float (&glow)[6]) {
  for (uint32_t i = 0; i < 3; ++i) {
    rex::memory::store_and_swap<float>(memory->TranslateVirtual<uint8_t*>(table + i * 4), glow[i]);
    rex::memory::store_and_swap<float>(memory->TranslateVirtual<uint8_t*>(table + 16 + i * 4), glow[3 + i]);
  }
}

bool ParseGlow(const std::string& text, float (&glow)[6]) {
  float read[6];
  if (std::sscanf(text.c_str(), "%f %f %f %f %f %f", &read[0], &read[1], &read[2], &read[3], &read[4],
                  &read[5]) != 6) {
    return false;
  }
  std::memcpy(glow, read, sizeof(glow));
  return true;
}

// `character`'s form `to` = its form `from`: body class, stats, lip poses,
// aura, name lines and render tables, with the model `to`; and the form count.
void AddFormData(rex::memory::Memory* memory, uint32_t character, uint32_t from, uint32_t to) {
  const uint32_t at = kGokuRecord + character * 980;
  uint8_t* record = memory->TranslateVirtual<uint8_t*>(at);
  std::memcpy(record + 852 + to * 16, record + 852 + from * 16, 16);
  record[852 + to * 16 + 5] = uint8_t(to);
  std::memcpy(record + 148 + to * 64, record + 148 + from * 64, 64);
  CopyGuest(memory, 0x826B1300 + (character * 5 + to) * 8, 0x826B1300 + (character * 5 + from) * 8, 8);
  CopyGuest(memory, 0x826C3070 + (character * 5 + to) * 12, 0x826C3070 + (character * 5 + from) * 12, 12);
  CopyGuest(memory, 0x826CC5F0 + (character * 8 + to) * 224, 0x826CC5F0 + (character * 8 + from) * 224, 224);
  CopyGuest(memory, 0x826C7C70 + (character * 8 + to) * 112, 0x826C7C70 + (character * 8 + from) * 112, 112);
  rex::memory::store_and_swap<uint16_t>(record + 4, uint16_t(to + 1));
}

void ApplyVegetaExtraData(rex::memory::Memory* memory) {
  if (!memory || !VegetaExtraActive() || g_vegeta_data.exchange(true)) {
    return;
  }
  const uint32_t forms = LoadU32(memory, kVegetaRecord + 4) >> 16;
  if (forms != kVegetaExtraForm) {  // not the table this was made for: leave the game alone
    g_vegeta_files.store(false, std::memory_order_relaxed);
    REXLOG_ERROR("Vegeta's 4th form: his record has {} forms, not 3 - off", forms);
    return;
  }
  AddFormData(memory, kVegeta, 2, kVegetaExtraForm);
  // The command list's names of his two specials (BurstLimitGokuSsj4Name).
  for (uint32_t i = 0; i < 2; ++i) {
    rex::memory::store_and_swap<uint32_t>(
        memory->TranslateVirtual<uint8_t*>(0x826C3070 + (kVegeta * 5 + kVegetaExtraForm) * 12 + i * 4),
        kGokuSsj4KameText + 1 + i);
  }
  const uint32_t slot = kVegeta * 8 + kVegetaExtraForm;
  const uint32_t look = kVegeta * 8 + uint32_t(REXCVAR_GET(vegeta_extra_form_look));
  CopyGuest(memory, 0x826CC5F0 + slot * 224, 0x826CC5F0 + look * 224, 224);
  CopyGuest(memory, 0x826C7C70 + slot * 112, 0x826C7C70 + look * 112, 112);
  const uint32_t aura_at = 0x826B1300 + (kVegeta * 5 + kVegetaExtraForm) * 8;
  uint8_t aura[8];
  if (ParseAura(REXCVAR_GET(vegeta_extra_form_aura), aura)) {
    std::memcpy(memory->TranslateVirtual<uint8_t*>(aura_at), aura, 8);
  }
  float glow[6];
  if (ParseGlow(REXCVAR_GET(vegeta_extra_form_glow), glow)) {
    WriteGlow(memory, 0x826C7C70 + slot * 112, glow);
  }
  REXLOG_INFO("Vegeta's 4th form ({}): added (aura {:08X} {:08X})", FormName(kVegeta, kVegetaExtraForm),
              LoadU32(memory, aura_at), LoadU32(memory, aura_at + 4));
}

// The game's tables for form 3 (once; the guest's .data, before any fight
// reads them - called from the character select, the fighter loader and the
// max-form check).
void ApplyGokuSsj2Data(rex::memory::Memory* memory) {
  if (!memory || !GokuSsj2Active() || g_ssj2_data.exchange(true)) {
    return;
  }
  // Form 3 = form 2 (moves, stats, lip poses, name lines, render tables) with model 3.
  AddFormData(memory, 0, 2, 3);
  // Aura: Teen Gohan's Super Saiyan 2 (type 7 = the lightning layer).
  CopyGuest(memory, 0x826B1300 + 3 * 8, 0x826B1300 + (2 * 5 + 2) * 8, 8);
  REXLOG_INFO("Goku Super Saiyan 2: form 3 added (aura {:08X} {:08X})",
              LoadU32(memory, 0x826B1318), LoadU32(memory, 0x826B131C));
  if (!GokuSsj4Active()) {
    return;
  }
  // Super Saiyan 4: form 4 = form 2 with model 4.
  AddFormData(memory, 0, 2, 4);
  // Aura: Super Saiyan's type at level 3 (06 03 00 00 00 03 02 FF): the mod's
  // BAR_GOK.AMB brings level-3 entries ([1.3], [1.19..21]) in crimson/gold.
  {
    uint8_t aura[8] = {0x06, 0x03, 0x00, 0x00, 0x00, 0x03, 0x02, 0xFF};
    ParseAura(REXCVAR_GET(goku_ssj4_aura), aura);
    std::memcpy(memory->TranslateVirtual<uint8_t*>(0x826B1300 + 4 * 8), aura, 8);
  }
  // Its Kamehameha has a name of its own (BurstLimitGokuSsj4Name).
  rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(0x826C3070 + 4 * 12),
                                        kGokuSsj4KameText);
  // Render tables (shading / rim / glow) and lighting of the Normal form:
  // Super Saiyan's gold-hair rim turns the black SSJ4 hair white at the edges.
  CopyGuest(memory, 0x826CC5F0 + 4 * 224, 0x826CC5F0 + 0 * 224, 224);
  CopyGuest(memory, 0x826C7C70 + 4 * 112, 0x826C7C70 + 0 * 112, 112);
  // ... but not its glow: the Normal form's outline glow (+0) and second glow
  // (+16) are blue and showed round the crimson aura (Aura Spark, full ki).
  {
    float glow[6] = {0.42f, 0.06f, 0.03f, 0.16f, 0.05f, 0.01f};
    ParseGlow(REXCVAR_GET(goku_ssj4_glow), glow);
    WriteGlow(memory, 0x826C7C70 + 4 * 112, glow);
  }
  // Second skin (colour 1): copies of Goku's two render-table blocks with form 4
  // = Super Saiyan's, handed to colour-1 fighters (BurstLimitGokuSkin2Tables).
  if (REXCVAR_GET(goku_ssj4_skin2)) {
    const uint32_t blocks[2][2] = {{0x826C7C70, 112}, {0x826CC5F0, 224}};
    for (int i = 0; i < 2; ++i) {
      const uint32_t size = blocks[i][1] * 8;
      const uint32_t copy = memory->SystemHeapAlloc(size);
      if (copy) {
        CopyGuest(memory, copy, blocks[i][0], size);
        CopyGuest(memory, copy + 4 * blocks[i][1], blocks[i][0] + 2 * blocks[i][1], blocks[i][1]);
      }
      g_skin2_tables[i] = copy;
    }
  }
  // A fight without Goku can bring him as a Drama Piece partner, with all his
  // effect files (sub_8213F0A8). The dragon's models (10 MB) don't fit then and
  // a partner never uses them: the ARST table names a small file, the fighters
  // get the full one (BurstLimitFormsArst).
  if (g_ssj2_served.count(kPartnerArst)) {
    if (const uint32_t partner = GuestPath(memory, kPartnerArst)) {
      g_partner_arst = partner;
      g_fighter_arst = LoadU32(memory, kArstTable);
      rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(kArstTable), partner);
    }
  }
  REXLOG_INFO("Goku Super Saiyan 4: form 4 added (aura {:08X} {:08X})",
              LoadU32(memory, 0x826B1320), LoadU32(memory, 0x826B1324));
}

uint32_t GuestPath(rex::memory::Memory* memory, const std::string& path) {
  auto it = g_ssj2_paths.find(path);
  if (it != g_ssj2_paths.end()) {
    return it->second;
  }
  const uint32_t address = memory->SystemHeapAlloc(64);
  if (!address) {
    return 0;
  }
  uint8_t* p = memory->TranslateVirtual<uint8_t*>(address);
  std::memset(p, 0, 64);
  std::memcpy(p, path.data(), std::min<size_t>(path.size(), 63));
  g_ssj2_paths[path] = address;
  return address;
}

std::string GuestText(rex::memory::Memory* memory, uint32_t address) {
  const char* p = memory->TranslateVirtual<const char*>(address);
  return std::string(p, strnlen(p, 64));
}

// Form 3's file for a colour: form 2's path with the model digit 3 when the
// archive has that file, else form 2's own (colours without an SSJ2 model).
// (Colours 0 and 1 share the skeleton BCGOK00m.AMB.)
uint32_t Ssj2Path(rex::memory::Memory* memory, uint32_t form2_path, char digit = '3') {
  std::string path = GuestText(memory, form2_path);
  const size_t dot = path.rfind('.');
  if (dot == std::string::npos || dot == 0 || path[dot - 1] != '2') {
    return form2_path;
  }
  path[dot - 1] = digit;
  std::string upper = path;
  for (char& c : upper) {
    c = char(std::toupper(static_cast<unsigned char>(c)));
  }
  if (!g_ssj2_served.count(upper)) {
    return form2_path;
  }
  const uint32_t copy = GuestPath(memory, path);
  return copy ? copy : form2_path;
}

}  // namespace

// burstlimit_slots.cpp, a fighter's ARST file: Goku as a fighter keeps the full one.
uint32_t BurstLimitFormsArst(uint32_t path) {
  return g_partner_arst && path == g_partner_arst ? g_fighter_arst : path;
}

// burstlimit_mods.cpp (ScanMods): the new archive names a mod may bring.
void BurstLimitFormsDeclared(std::vector<std::string>& archive) {
  archive.push_back("PAC/CMN/CH/BCGOK/BCGOK0{C}3.NUX");
  archive.push_back("PAC/CMN/CH/BCGOK/BCGOK0{C}3.AMB");
  archive.push_back("PAC/CMN/CH/BCGOK/BCGOK0{C}4.NUX");
  archive.push_back("PAC/CMN/CH/BCGOK/BCGOK0{C}4.AMB");
  archive.push_back("PAC/CMN/CH/BCVGT/BCVGT0{C}3.NUX");
  archive.push_back("PAC/CMN/CH/BCVGT/BCVGT0{C}3.AMB");
  archive.push_back(kPartnerArst);
}

// burstlimit_mods.cpp, before the game reads the archive: what it will serve.
void BurstLimitFormsArchive(const std::function<bool(const std::string&)>& served) {
  std::lock_guard<std::mutex> lock(g_ssj2_mutex);
  g_ssj2_served.clear();
  for (int c = 0; c < 4; ++c) {
    for (const char* form : {"3.", "4."}) {
      for (const char* ext : {"NUX", "AMB"}) {
        const std::string name = "PAC/CMN/CH/BCGOK/BCGOK0" + std::to_string(c) + form + ext;
        if (served(name)) {
          g_ssj2_served.insert(name);
        }
      }
    }
  }
  size_t vegeta = 0;
  for (int c = 0; c < 4; ++c) {
    for (const char* ext : {"NUX", "AMB"}) {
      const std::string name = "PAC/CMN/CH/BCVGT/BCVGT0" + std::to_string(c) + "3." + ext;
      if (served(name)) {
        g_ssj2_served.insert(name);
        ++vegeta;
      }
    }
  }
  g_vegeta_files.store(g_ssj2_served.count("PAC/CMN/CH/BCVGT/BCVGT003.NUX") &&
                           g_ssj2_served.count("PAC/CMN/CH/BCVGT/BCVGT003.AMB"),
                       std::memory_order_relaxed);
  if (vegeta) {
    REXLOG_INFO("Vegeta's 4th form: {} ({} of its files in the mods)", VegetaExtraActive() ? "on" : "off", vegeta);
  }
  if (served(kPartnerArst)) {
    g_ssj2_served.insert(kPartnerArst);
  }
  const bool files = g_ssj2_served.count("PAC/CMN/CH/BCGOK/BCGOK003.NUX") &&
                     g_ssj2_served.count("PAC/CMN/CH/BCGOK/BCGOK003.AMB");
  g_ssj2_files.store(files, std::memory_order_relaxed);
  const bool files4 = g_ssj2_served.count("PAC/CMN/CH/BCGOK/BCGOK004.NUX") &&
                      g_ssj2_served.count("PAC/CMN/CH/BCGOK/BCGOK004.AMB");
  g_ssj4_files.store(files4, std::memory_order_relaxed);
  REXLOG_INFO("Goku Super Saiyan 2: {} / Super Saiyan 4: {} ({} of their files in the mods)",
              files && REXCVAR_GET(goku_ssj2) ? "on" : "off",
              files && files4 && REXCVAR_GET(goku_ssj2) && REXCVAR_GET(goku_ssj4) ? "on" : "off",
              g_ssj2_served.size() - vegeta);
}

// burstlimit_slots.cpp: whether a side's Goku on the character select starts as
// Super Saiyan 4 (its own big picture and card are shown then).
bool BurstLimitGokuSelectsSsj4(uint32_t side) {
  auto* memory = GuestMemory();
  return memory && FormsAllowed() && GokuSsj4Active() &&
         FormFor(memory, side, 0) == int(kGokuSsj4Form);
}

// ... and whether its Vegeta starts in his 4th form.
bool BurstLimitVegetaSelectsExtra(uint32_t side) {
  auto* memory = GuestMemory();
  return memory && FormsAllowed() && VegetaExtraActive() &&
         FormFor(memory, side, kVegeta) == int(kVegetaExtraForm);
}

bool BurstLimitGokuSsj2Active() {
  return GokuSsj2Active();
}

void BurstLimitGokuSsj2Ensure() {
  ApplyGokuSsj2Data(GuestMemory());
  ApplyVegetaExtraData(GuestMemory());
}

// From BurstLimitSlotsModel (0x8218B8F4 in sub_8218B818, the costume's model
// and skeleton of a form): r5 = the record, r11 = model index * 64, r21 / r24
// = the model's / skeleton's path. True when it handled Goku's model 3.
bool BurstLimitGokuFormModel(PPCRegister& r5, PPCRegister& r11, PPCRegister& r21,
                             PPCRegister& r24) {
  if (r5.u32 == kVegetaRecord && r11.u32 == kVegetaExtraForm * 64 && VegetaExtraActive()) {
    if (auto* memory = GuestMemory()) {
      std::lock_guard<std::mutex> lock(g_ssj2_mutex);
      r21.u64 = Ssj2Path(memory, r21.u32 - 64);
      r24.u64 = Ssj2Path(memory, r24.u32 - 64);
      REXLOG_INFO("Vegeta's 4th form: model {} + {}", GuestText(memory, r21.u32), GuestText(memory, r24.u32));
      return true;
    }
  }
  if (r5.u32 != kGokuRecord) {
    return false;
  }
  const bool ssj2 = r11.u32 == kGokuSsj2Form * 64 && GokuSsj2Active();
  const bool ssj4 = r11.u32 == kGokuSsj4Form * 64 && GokuSsj4Active();
  if (!ssj2 && !ssj4) {
    return false;
  }
  auto* memory = GuestMemory();
  if (!memory) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_ssj2_mutex);
  // Index 3 / 4 runs past the colour's 3 paths: take index 2's and swap the digit.
  const uint32_t back = ssj4 ? 128 : 64;
  r21.u64 = Ssj2Path(memory, r21.u32 - back, ssj4 ? '4' : '3');
  r24.u64 = Ssj2Path(memory, r24.u32 - back, ssj4 ? '4' : '3');
  REXLOG_INFO("Goku Super Saiyan 2: model {} + {}", GuestText(memory, r21.u32),
              GuestText(memory, r24.u32));
  return true;
}

// A moveset may bring an own command tree for Vegeta's extra form: entries with
// bit 3 in the form mask are the extra form's, entries with 0x80 (0x87) are the
// other forms'. Does this fighter's tree (object + 128 -> +8 the root: +14 the
// number of entries, +64 their pointers, entry + 16 = the mask)?
static bool HasVegetaOwnCommands(rex::memory::Memory* memory, uint32_t fighter) {
  for (uint32_t side = 0; side < 2; ++side) {
    const uint32_t object = LoadU32(memory, 0x84239C10 + side * 4);
    if (!object || LoadU32(memory, object + 44) != fighter) {
      continue;
    }
    const uint32_t tree = LoadU32(memory, object + 128);
    const uint32_t root = tree ? LoadU32(memory, tree + 8) : 0;
    const uint32_t count = root ? LoadU32(memory, root + 12) & 0xFFFF : 0;
    for (uint32_t i = 0; i < count && i < 256; ++i) {
      const uint32_t entry = LoadU32(memory, root + 64 + i * 4);
      if (entry && (LoadU32(memory, entry + 16) >> 16 & 0xFF) == 0x08) {
        return true;
      }
    }
  }
  return false;
}

// Mid-asm hook at 0x82171A94 in sub_82171A50 (can this moveset entry be used
// now): r9 = the fighter's form (lhz 1200(r31), before extsh), r11 = the
// entry's form mask, r30 = its category, r31 = the fighter.
void BurstLimitGokuFormMask(PPCRegister& r9, PPCRegister& r11, PPCRegister& r30,
                            PPCRegister& r31) {
  if (!AnyExtraForm()) {
    return;
  }
  auto* memory = GuestMemory();
  const uint32_t record = memory ? FighterRecord(memory, r31.u32) : 0;
  if (!(record == kGokuRecord && GokuSsj2Active()) && !(record == kVegetaRecord && VegetaExtraActive())) {
    return;
  }
  const uint32_t form = r9.u32 & 0xFFFF;
  if (record == kVegetaRecord && (r11.u32 & 0x88)) {
    return;  // an own command tree: the mask itself says it
  }
  if (IsExtraForm(record, form)) {
    r9.u64 = 2;  // the added forms have form 2's moves
    // The transformation also from Super Saiyan 2 (to 4).
    if (record == kGokuRecord && form == kGokuSsj2Form && GokuSsj4Active() && (r30.u32 & 0x20) &&
        (r11.u32 & 0xFF00) == 0 && (r11.u32 & 0xFF) == 0x03) {
      r11.u64 = r11.u64 | 0x04;
    }
  } else if (form == 2 && (r30.u32 & 0x20) && (r11.u32 & 0xFF00) == 0 &&
             (r11.u32 & 0xFF) == 0x03) {
    // The transformation (forms 0-1): also from Super Saiyan; the game itself
    // checks the next form against the match's highest form.
    r11.u64 = r11.u64 | 0x04;
  }
}

// Mid-asm hook at 0x821A97C8 in sub_821A95D0 (set form; stw r11,1876(r31)):
// r11 = the form's override moveset chunk, r29 = the player, r30 = the form,
// r31 = the fighter. Goku's moveset has none for form 3: form 2's.
void BurstLimitGokuFormMoveset(PPCRegister& r11, PPCRegister& r29, PPCRegister& r30,
                               PPCRegister& r31) {
  if (!AnyExtraForm() || r11.u32) {
    return;
  }
  auto* memory = GuestMemory();
  if (!memory || !r29.u32 || !IsExtraForm(LoadU32(memory, r29.u32 + 60), r30.u32)) {
    return;
  }
  r11.u64 = LoadU32(memory, r29.u32 + 3480 + 2 * 24);
}

// Mid-asm hook at 0x82180654 in sub_82180608 (sth r11,2(r30): the HUD's form,
// which is also the face texture index): r11 = form, r31 = the fighter.
// A mod's BUFAC_GOK.NUT may bring faces for the extra forms (picture = form);
// the game's own has 3, then the extra forms show Super Saiyan's.
namespace {
// How many faces a mod's file for the character has; 3 without one.
uint32_t CountHudFaces(const char* file) {
  std::vector<uint8_t> nut;
  std::vector<BurstLimitNutTexture> textures;
  return BurstLimitModsReadFile(file, nut) && BurstLimitListNut(nut, textures) ? uint32_t(textures.size()) : 3u;
}

uint32_t HudFaces(uint32_t record) {
  static const uint32_t goku = CountHudFaces("BUFAC/BUFAC_GOK.NUT");
  static const uint32_t vegeta = CountHudFaces("BUFAC/BUFAC_VGT.NUT");
  return record == kVegetaRecord ? vegeta : goku;
}
}  // namespace

void BurstLimitGokuFormHudFace(PPCRegister& r11, PPCRegister& r31) {
  auto* memory = AnyExtraForm() ? GuestMemory() : nullptr;
  const uint32_t record = memory ? FighterRecord(memory, r31.u32) : 0;
  if (!IsExtraForm(record, r11.u32)) {
    return;
  }
  const uint32_t faces = rex::net::IsGameSessionOpen() ? 3u : HudFaces(record);
  if ((r11.u32 & 0xFFFF) >= faces) {
    r11.u64 = 2;
  }
}

// Mid-asm hook at 0x82233E38 in sub_82233DF0 (the highest unlocked form, from
// the save), after bl sub_8221A950: r3 = unlocked, r30 = character, r31 =
// form. Super Saiyan 2 is unlocked when Super Saiyan is.
void BurstLimitGokuFormUnlock(PPCRegister& r3, PPCRegister& r30, PPCRegister& r31) {
  auto* memory = GuestMemory();
  BurstLimitGokuSsj2Ensure();
  const uint32_t character = r30.u32;
  if (!memory || (character != 0 && character != kVegeta) ||
      !IsExtraForm(kGokuRecord + character * 980, r31.u32)) {
    return;
  }
  const uint32_t save = LoadU32(memory, 0x825205E8);
  if (save) {
    r3.u64 = *memory->TranslateVirtual<uint8_t*>(save + 2440 + character * 5 + 2) != 0 ? 1 : 0;
  }
}

// Mid-asm hook at 0x821CAF30 in sub_821CACA8 (the command list greys moves of
// other forms): r11 = the fighter's form, r24 = the fighter.
void BurstLimitGokuFormCommandList(PPCRegister& r11, PPCRegister& r24) {
  auto* memory = AnyExtraForm() ? GuestMemory() : nullptr;
  if (memory && IsExtraForm(FighterRecord(memory, r24.u32), r11.u32) &&
      !(FighterRecord(memory, r24.u32) == kVegetaRecord && HasVegetaOwnCommands(memory, r24.u32))) {
    r11.u64 = 2;
  }
}

// The CPU/AI block's script table per form (the moveset's chunk 0, entries at
// +(form + 2) * 4; Goku's moveset has none for form 3): an empty form-3 entry
// takes form 2's. Mid-asm hooks at 0x82166A60 (r10 = table, r11 = offset) and
// 0x82165F60 (r11 = table, r10 = offset), before the lwzx.
namespace {
void AiFormEntry(uint32_t table, PPCRegister& offset) {
  if (!table || offset.u32 < (kGokuSsj2Form + 2) * 4 || offset.u32 > (kGokuSsj4Form + 2) * 4 ||
      (offset.u32 & 3) ||
      !(IsGokuExtraForm(offset.u32 / 4 - 2) || IsExtraForm(kVegetaRecord, offset.u32 / 4 - 2))) {
    return;
  }
  auto* memory = GuestMemory();
  if (memory && LoadU32(memory, table + offset.u32) == 0) {
    offset.u64 = (2 + 2) * 4;
  }
}
}  // namespace

void BurstLimitGokuFormAiFrame(PPCRegister& r10, PPCRegister& r11) {
  AiFormEntry(r10.u32, r11);
}

void BurstLimitGokuFormAiSetup(PPCRegister& r10, PPCRegister& r11) {
  AiFormEntry(r11.u32, r10);
}

// The fighter's lighting (sub_821EF1B0 / sub_821EF4A0 / sub_821EF818 and the
// light colour in sub_821E7A58): the game gives only forms 1-2 of Goku's group
// the transformed lighting, so form 3 would get the plain one and look washed
// out next to Super Saiyan. True: take the transformed path (table entry 3 =
// form 2's, written by ApplyGokuSsj2Data).
namespace {
// Goku's colour 1 (player +38) in a match with the second SSJ4 skin.
bool GokuSsj4Skin2(rex::memory::Memory* memory, uint32_t fighter) {
  if (!REXCVAR_GET(goku_ssj4_skin2) || !GokuSsj4Active() || !IsGokuFighter(memory, fighter) ||
      !g_ssj2_served.count("PAC/CMN/CH/BCGOK/BCGOK014.NUX")) {
    return false;
  }
  const uint32_t player = LoadU32(memory, fighter + 4);
  return rex::memory::load_and_swap<uint16_t>(memory->TranslateVirtual<uint8_t*>(player + 38)) == 1;
}

bool GokuSsj2Lit(uint32_t form, uint32_t fighter) {
  // Super Saiyan 4 keeps the plain (Normal form) lighting: its black hair and
  // red fur are drawn for it (the transformed path's rim whitens the mane) -
  // except the second skin (colour 1), made for the transformed lighting.
  auto* memory = GuestMemory();
  if ((form & 0xFFFF) == kGokuSsj4Form && memory) {
    return GokuSsj4Skin2(memory, fighter);
  }
  if ((form & 0xFFFF) != kGokuSsj2Form || !GokuSsj2Active()) {
    return false;
  }
  return memory && IsGokuFighter(memory, fighter);
}
}  // namespace

// Mid-asm hooks at 0x821F03CC / 0x821F03EC (sub_821F03B8 / sub_821F03D8, stw
// r11,3124(r4) / stw r11,3128(r4)): the fighter's two render-table blocks
// (8 forms each). The second skin gets the copies whose form 4 is SSJ's.
namespace {
void Skin2Table(int which, uint32_t base, PPCRegister& r4, PPCRegister& r11) {
  if (r11.u32 != base || !g_skin2_tables[which]) {
    return;
  }
  auto* memory = GuestMemory();
  if (memory && GokuSsj4Skin2(memory, r4.u32)) {
    r11.u64 = g_skin2_tables[which];
  }
}
}  // namespace

void BurstLimitGokuSkin2TableA(PPCRegister& r4, PPCRegister& r11) {
  Skin2Table(0, 0x826C7C70, r4, r11);
}

void BurstLimitGokuSkin2TableB(PPCRegister& r4, PPCRegister& r11) {
  Skin2Table(1, 0x826CC5F0, r4, r11);
}

bool BurstLimitGokuFormLightA(PPCRegister& r30, PPCRegister& r31) {
  return GokuSsj2Lit(r30.u32, r31.u32);
}

bool BurstLimitGokuFormLightB(PPCRegister& r30, PPCRegister& r31) {
  return GokuSsj2Lit(r30.u32, r31.u32);
}

bool BurstLimitGokuFormLightC(PPCRegister& r27, PPCRegister& r31) {
  return GokuSsj2Lit(r27.u32, r31.u32);
}

bool BurstLimitGokuFormLightColour(PPCRegister& r4, PPCRegister& r9) {
  return GokuSsj2Lit(r9.u32, r4.u32);
}

// Goku's Dragon Fist dragon (#ASE ids 72 and 74, models flown by BSP_GOK [55] /
// [56]): the lock moves both fighters away from walls, so a fighter's own yaw
// is not the line between them. Mid-asm hooks around bl sub_821550E8 in
// sub_821554D0 (spawn position / direction; r1 + 144 = the spawn block, +108
// side, +16 offset; r31 = the #ASE record): the spawn sees a yaw from Goku to
// the victim, and id 72's offset is taken from the victim's position.
namespace {
thread_local uint32_t g_dragon_fighter = 0;
thread_local uint32_t g_dragon_yaw = 0;
thread_local bool g_dragon_place = false;     // write g_dragon_origin into the spawn block afterwards
thread_local float g_dragon_origin[3];
constexpr uint16_t kLiveDragonEffect = 60;    // BSP_GOK #AME
float LoadF32(rex::memory::Memory* memory, uint32_t address) {
  return rex::memory::load_and_swap<float>(memory->TranslateVirtual<uint8_t*>(address));
}
void StoreF32(rex::memory::Memory* memory, uint32_t address, float value) {
  rex::memory::store_and_swap<float>(memory->TranslateVirtual<uint8_t*>(address), value);
}
}  // namespace

bool BurstLimitIsGoku(rex::memory::Memory* memory, uint32_t fighter) {
  return IsGokuFighter(memory, fighter);
}

void BurstLimitGokuDragonSpawnBegin(PPCRegister& r1, PPCRegister& r31) {
  g_dragon_fighter = 0;
  auto* memory = GuestMemory();
  if (!memory || !GokuSsj2Active()) {
    return;
  }
  const int id = rex::memory::load_and_swap<int16_t>(memory->TranslateVirtual<uint8_t*>(r31.u32 + 106));
  if (REXCVAR_GET(goku_fx_log)) {
    const uint32_t b = r1.u32 + 144;
    const uint32_t f = LoadU32(memory, LoadU32(memory, 0x84239C10 + (LoadU32(memory, b + 108) & 1) * 4));
    if (IsGokuFighter(memory, f)) {
      REXLOG_INFO("[GokuFx] id {} block+160 {:08X} form {} action {:04X}", id, LoadU32(memory, b + 160),
                  LoadU32(memory, f + 1200) >> 16, LoadU32(memory, f + 1872));
    }
  }
  if (id != 72 && id != 74) {
    return;
  }
  const uint32_t block = r1.u32 + 144;
  const uint32_t side = LoadU32(memory, block + 108) & 1;
  const uint32_t own = LoadU32(memory, LoadU32(memory, 0x84239C10 + side * 4));
  const uint32_t other = LoadU32(memory, LoadU32(memory, 0x84239C10 + (1 - side) * 4));
  if (!IsGokuFighter(memory, own) || !other) {
    return;
  }
  const DragonSpawn spawn = BurstLimitDragonSpawn(memory, uint32_t(id), own, other, g_dragon_origin);
  if (spawn != DragonSpawn::kFixed) {
    if (spawn == DragonSpawn::kLive) {
      rex::memory::store_and_swap<uint16_t>(memory->TranslateVirtual<uint8_t*>(block + 162), kLiveDragonEffect);
    } else {
      g_dragon_origin[0] = g_dragon_origin[2] = 0.0f;
      g_dragon_origin[1] = -30000.0f;
    }
    g_dragon_place = true;
    g_dragon_fighter = own;
    g_dragon_yaw = LoadU32(memory, own + 1112);
    rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(own + 1112), 0u);
    return;
  }
  const float dx = LoadF32(memory, other + 0x90) - LoadF32(memory, own + 0x90);
  const float dy = LoadF32(memory, other + 0x94) - LoadF32(memory, own + 0x94);
  const float dz = LoadF32(memory, other + 0x98) - LoadF32(memory, own + 0x98);
  const float distance = std::sqrt(dx * dx + dz * dz);
  if (distance < 1.0f) {
    return;
  }
  g_dragon_fighter = own;
  g_dragon_yaw = LoadU32(memory, own + 1112);
  const int32_t yaw = int32_t(std::atan2(dx, dz) * 65536.0f / 6.2831853f);
  rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(own + 1112), uint32_t(yaw));
  if (id == 72) {
    StoreF32(memory, block + 20, LoadF32(memory, block + 20) + dy);
    StoreF32(memory, block + 24, LoadF32(memory, block + 24) + distance);
    if (LoadU32(memory, own + 1872) == 0x7A1) {  // the air version: the camera sits higher
      float air[3] = {0.0f, 6.2f, 0.0f};
      const std::string text = REXCVAR_GET(goku_dragon_air);
      float read[3];
      if (std::sscanf(text.c_str(), "%f %f %f", &read[0], &read[1], &read[2]) == 3) {
        std::memcpy(air, read, sizeof(air));
      }
      for (uint32_t i = 0; i < 3; ++i) {
        StoreF32(memory, block + 16 + i * 4, LoadF32(memory, block + 16 + i * 4) + air[i]);
      }
    }
  }
  // The lock's camera stands on either side of the line (walls). The dragon is
  // laid out for a camera at local -x; for the other side: the mirrored #AME
  // (BSP_GOK [57] / [58]), block +162 = the #AME index, offset x negated.
  const float eye_x = LoadF32(memory, 0x841B2D70) - LoadF32(memory, own + 0x90);
  const float eye_z = LoadF32(memory, 0x841B2D78) - LoadF32(memory, own + 0x98);
  if (eye_x * dz - eye_z * dx > 0.0f) {
    StoreF32(memory, block + 16, -LoadF32(memory, block + 16));
    rex::memory::store_and_swap<uint16_t>(memory->TranslateVirtual<uint8_t*>(block + 162),
                                          id == 72 ? 57 : 58);
  }
}

void BurstLimitGokuDragonSpawnEnd(PPCRegister& r1) {
  if (g_dragon_fighter) {
    auto* memory = GuestMemory();
    if (g_dragon_place) {
      g_dragon_place = false;
      for (uint32_t i = 0; i < 3; ++i) {
        StoreF32(memory, r1.u32 + 144 + i * 4, g_dragon_origin[i]);
      }
      if (REXCVAR_GET(goku_fx_log)) {
        std::string words;
        for (uint32_t i = 0; i < 64; i += 4) {
          words += fmt::format(" {:.3f}", LoadF32(memory, r1.u32 + 144 + i));
        }
        REXLOG_INFO("[GokuFx] living dragon's block:{}", words);
      }
    }
    rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(g_dragon_fighter + 1112), g_dragon_yaw);
    g_dragon_fighter = 0;
  }
}

// The explosion and the ring that end an ultimate are in every character's own
// effect file ([30] / [31] and [32]), in yellow. Super Saiyan 4 Vegeta's file
// has them again in green ([47], [48]) for his Final Shine ultimate.
static std::atomic<uint32_t> g_vegeta_last_ultimate[2]{};
static void VegetaFinalShineEnd(uint32_t side, uint32_t bank, PPCRegister& r5) {
  auto* memory = GuestMemory();
  const uint32_t object = memory && side <= 1 ? LoadU32(memory, 0x84239C10 + side * 4) : 0;
  const uint32_t fighter = object ? LoadU32(memory, object) : 0;
  if (!fighter || FighterRecord(memory, fighter) != kVegetaRecord ||
      (LoadU32(memory, fighter + 1200) >> 16) != kVegetaExtraForm) {
    return;
  }
  const uint32_t action = LoadU32(memory, fighter + 1872) & 0xFDFF;  // + 0x200 in the air
  if (action >= 0x400 && action < 0x600) {
    g_vegeta_last_ultimate[side] = action;  // his last move
  }
  if (REXCVAR_GET(goku_fx_log)) {
    REXLOG_INFO("[VegetaFx] effect {}:{} side {} last move {:04X}", bank, r5.u32, side, g_vegeta_last_ultimate[side].load());
  }
  if (bank == 1 && r5.u32 >= 30 && r5.u32 <= 32 && g_vegeta_last_ultimate[side] == 0x551) {
    r5.u64 = r5.u32 == 32 ? 48 : 47;
  }
}

// Mid-asm hook at 0x8214F0DC in sub_8214F0D0 (every effect: side r3, effect
// bank r4, #AME index r5 -> its data; the caller's return address is saved at
// r1 - 8). goku_fx_swap gives Super Saiyan 4 Goku another one.
void BurstLimitGokuEffect(PPCRegister& r1, PPCRegister& r3, PPCRegister& r4, PPCRegister& r5) {
  if (r3.u32 <= 1 && VegetaExtraActive()) {
    VegetaFinalShineEnd(r3.u32, r4.u32, r5);
  }
  if (r3.u32 > 1 || !GokuSsj4Active() || rex::net::IsGameSessionOpen()) {
    return;
  }
  auto* memory = GuestMemory();
  const uint32_t object = memory ? LoadU32(memory, 0x84239C10 + r3.u32 * 4) : 0;
  const uint32_t fighter = object ? LoadU32(memory, object) : 0;
  if (!fighter || !IsGokuFighter(memory, fighter) || (LoadU32(memory, fighter + 1200) >> 16) != kGokuSsj4Form) {
    return;
  }
  if (REXCVAR_GET(goku_fx_log)) {
    REXLOG_INFO("[GokuFx] effect {}:{} from {:08X} action {:04X} clock {:.1f}", r4.u32, r5.u32, LoadU32(memory, r1.u32 - 8),
                LoadU32(memory, fighter + 1872), LoadF32(memory, fighter + 1908));
  }
  const std::string swap = REXCVAR_GET(goku_fx_swap);
  uint32_t from_bank, from, to_bank, to;
  int used = 0;
  for (const char* at = swap.c_str(); std::sscanf(at, " %u:%u=%u:%u%n", &from_bank, &from, &to_bank, &to, &used) == 4; at += used) {
    if (r4.u32 == from_bank && r5.u32 == from) {
      r4.u64 = to_bank;
      r5.u64 = to;
      return;
    }
  }
}

// Two effects that BHMCMN.AMB has once for every fighter: the flash of a full
// charge (sub_82161CE8) and the picture behind an ultimate's charge
// (sub_821626C0). Super Saiyan 4 Goku gets them in crimson and gold instead of
// blue and violet: other textures of the same file and other colours, written
// when his starts; the game's own data comes back when anybody else's does.
REXCVAR_DEFINE_BOOL(goku_charge_flash, true, "Patches",
                    "Super Saiyan 4 Goku's full charge flash and the picture behind his Super Kamehameha are crimson "
                    "instead of blue and violet (offline fights)");
namespace {
struct FxWord {
  uint32_t offset, game, red;
};
// #AME 0x9510: glows, 3 fans of rays, a ring, a star of long rays.
constexpr FxWord kFlashWords[] = {
    {0x0B0 + 116, 0xFFFFFFFF, 0xFFB4A0FF}, {0x0B0 + 120, 0xFFFFFF00, 0xFFB4A000}, {0x0B0 + 128, 25, 29},
    {0x1E0 + 104, 0x9696FFFF, 0xFF6E50FF}, {0x1E0 + 108, 0x9696FFFF, 0xFF6E50FF},
    {0x1E0 + 112, 0xFF0096FF, 0xFF1E0AFF}, {0x1E0 + 116, 0xFF0096FF, 0xFF1E0AFF},
    {0x280 + 104, 0x9696FFFF, 0xFF6E50FF}, {0x280 + 108, 0x9696FFFF, 0xFF6E50FF},
    {0x280 + 112, 0xFF0096FF, 0xFF1E0AFF}, {0x280 + 116, 0xFF0096FF, 0xFF1E0AFF},
    {0x320 + 104, 0x9696FFFF, 0xFF6E50FF}, {0x320 + 108, 0x9696FFFF, 0xFF6E50FF},
    {0x320 + 112, 0xFF0096FF, 0xFF1E0AFF}, {0x320 + 116, 0xFF0096FF, 0xFF1E0AFF},
    {0x430 + 116, 0xFFFFFFFF, 0xFF2814FF}, {0x430 + 120, 0xFFFFFFFF, 0xFF2814FF}, {0x430 + 128, 31, 50},
    {0x4E0 + 116, 0xFFFFFFB5, 0xFFB4A0B5}, {0x4E0 + 120, 0xFFFFFFFF, 0xFFB4A0FF}, {0x4E0 + 128, 25, 29},
    {0x610 + 104, 0x6464FFFF, 0xFF5A3CFF}, {0x610 + 108, 0x6464FFB4, 0xFF5A3CB4},
    {0x610 + 112, 0x6400FFF6, 0xFF140AF6}, {0x610 + 116, 0x6400FF02, 0xFF140A02}};
// #AME 0xB530: 4 lightnings (56 -> the white ones of 17), 2 streaks, 2 rings.
constexpr FxWord kBackWords[] = {
    {0x140 + 104, 0xFFFFFFFF, 0xFF5A28FF}, {0x140 + 108, 0xFFFFFF00, 0xFF5A2800},
    {0x140 + 112, 0xFFFFFFFF, 0xFF5A28FF}, {0x140 + 116, 0xFFFFFF00, 0xFF5A2800}, {0x140 + 124, 56, 17},
    {0x230 + 104, 0xFFFFFFFF, 0xFF5A28FF}, {0x230 + 108, 0xFFFFFF00, 0xFF5A2800},
    {0x230 + 112, 0xFFFFFFFF, 0xFF5A28FF}, {0x230 + 116, 0xFFFFFF00, 0xFF5A2800}, {0x230 + 124, 56, 17},
    {0x3A0 + 104, 0xFFFFFFFF, 0xFFA03CFF}, {0x3A0 + 108, 0xFFFFFF00, 0xFFA03C00},
    {0x3A0 + 112, 0xFFFFFFFF, 0xFFA03CFF}, {0x3A0 + 116, 0xFFFFFF00, 0xFFA03C00}, {0x3A0 + 124, 56, 17},
    {0x490 + 104, 0xFFFFFFFF, 0xFFA03CFF}, {0x490 + 108, 0xFFFFFF00, 0xFFA03C00},
    {0x490 + 112, 0xFFFFFFFF, 0xFFA03CFF}, {0x490 + 116, 0xFFFFFF00, 0xFFA03C00}, {0x490 + 124, 56, 17},
    {0x600 + 104, 0xFFFFFFFF, 0xFF7846FF}, {0x600 + 108, 0xFFFFFF00, 0xFF784600},
    {0x600 + 112, 0xFFFFFFFF, 0xFF7846FF}, {0x600 + 116, 0xFFFFFF00, 0xFF784600}, {0x600 + 124, 22, 3},
    {0x6A0 + 104, 0xFFFFFFFF, 0xFF7846FF}, {0x6A0 + 108, 0xFFFFFF00, 0xFF784600},
    {0x6A0 + 112, 0xFFFFFFFF, 0xFF7846FF}, {0x6A0 + 116, 0xFFFFFF00, 0xFF784600}, {0x6A0 + 124, 22, 3},
    {0x7B0 + 116, 0xFFFFFF96, 0xA01018B4}, {0x7B0 + 120, 0xFFFFFF00, 0xA0101800}, {0x7B0 + 128, 7, 12},
    {0x860 + 116, 0xFFFFFF96, 0xA01018B4}, {0x860 + 120, 0xFFFFFF00, 0xA0101800}, {0x860 + 128, 7, 12}};

// ame = the effect about to start for `side`.
template <size_t N>
void PaintSharedEffect(const FxWord (&words)[N], uint32_t ame, uint32_t side) {
  auto* memory = GuestMemory();
  if (!memory || !ame) {
    return;
  }
  bool red = false;
  if (REXCVAR_GET(goku_charge_flash) && GokuSsj4Active() && !rex::net::IsGameSessionOpen()) {
    const uint32_t object = side <= 1 ? LoadU32(memory, 0x84239C10 + side * 4) : 0;
    const uint32_t fighter = object ? LoadU32(memory, object) : 0;
    red = fighter && IsGokuFighter(memory, fighter) && (LoadU32(memory, fighter + 1200) >> 16) == kGokuSsj4Form;
  }
  // Only the known data, whole: all words the game's or all ours.
  for (const FxWord& w : words) {
    if (LoadU32(memory, ame + w.offset) != (red ? w.game : w.red)) {
      return;
    }
  }
  for (const FxWord& w : words) {
    rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(ame + w.offset), red ? w.red : w.game);
  }
}
}  // namespace

// Mid-asm hook at 0x82161E88: r3 = #AME, r31 = the event (+16 side).
void BurstLimitGokuChargeFlash(PPCRegister& r3, PPCRegister& r31) {
  PaintSharedEffect(kFlashWords, r3.u32, LoadU32(GuestMemory(), r31.u32 + 16));
}

// Mid-asm hook at 0x82162774: r3 = #AME (any of a list), r30 = the event.
void BurstLimitGokuChargeBack(PPCRegister& r3, PPCRegister& r30) {
  if (r3.u32 && LoadU32(GuestMemory(), r3.u32 + 8) == 14) {
    PaintSharedEffect(kBackWords, r3.u32, LoadU32(GuestMemory(), r30.u32 + 16));
  }
}

// Mid-asm hook in sub_82117C38 (an #AME becomes an effect, for every caller):
// log only.
void BurstLimitGokuEffectMade(PPCRegister& r1, PPCRegister& r3) {
  if (REXCVAR_GET(goku_fx_log) && VegetaExtraActive() && r3.u32) {
    auto* memory = GuestMemory();
    const uint32_t object = memory ? LoadU32(memory, 0x84239C10) : 0;
    const uint32_t fighter = object ? LoadU32(memory, object) : 0;
    REXLOG_INFO("[VegetaFx] made {:08X} ({} nodes, {:08X} {:08X}) from {:08X} P1 action {:04X} clock {:.1f}", r3.u32,
                LoadU32(memory, r3.u32 + 8), LoadU32(memory, r3.u32 + 0x48), LoadU32(memory, r3.u32 + 0x4C),
                LoadU32(memory, r1.u32 - 8), fighter ? LoadU32(memory, fighter + 1872) : 0,
                fighter ? LoadF32(memory, fighter + 1908) : 0.0f);
  }
  if (!REXCVAR_GET(goku_fx_log) || !GokuSsj4Active()) {
    return;
  }
  auto* memory = GuestMemory();
  if (!memory || !r3.u32) {
    return;
  }
  const uint32_t object = LoadU32(memory, 0x84239C10);
  const uint32_t fighter = object ? LoadU32(memory, object) : 0;
  REXLOG_INFO("[GokuFx] made {:08X} ({} nodes, {:08X} {:08X}) from {:08X} P1 action {:04X} clock {:.1f}", r3.u32,
              LoadU32(memory, r3.u32 + 8), LoadU32(memory, r3.u32 + 0x48), LoadU32(memory, r3.u32 + 0x4C),
              LoadU32(memory, r1.u32 - 8), fighter ? LoadU32(memory, fighter + 1872) : 0,
              fighter ? LoadF32(memory, fighter + 1908) : 0.0f);
}

// The wake trail's entry in the character's effect file (r3 = side): the game
// knows forms 0-2 of Goku's and Vegeta's group and answers 31 for any other,
// past the end of the retail file. Vegeta's 4th form: Super Vegeta's. (Goku's
// mod brings an entry 31 of its own, so his stays.)
REX_EXTERN(__imp__sub_82155A68);
extern "C" REX_FUNC(sub_82155A68) {
  const uint32_t side = ctx.r3.u32;
  __imp__sub_82155A68(ctx, base);
  if (ctx.r3.u32 != 31 || side > 1 || !VegetaExtraActive()) {
    return;
  }
  auto* memory = GuestMemory();
  const uint32_t object = memory ? LoadU32(memory, 0x84239C10 + side * 4) : 0;
  const uint32_t fighter = object ? LoadU32(memory, object + 44) : 0;
  if (fighter && FighterRecord(memory, fighter) == kVegetaRecord &&
      (LoadU32(memory, fighter + 1200) >> 16) == kVegetaExtraForm) {
    ctx.r3.u64 = 7;
  }
}

// Mid-asm hook at 0x82141F20 (sub_82141F20, the text lookup of all menus: r3 =
// bank, r4 = text id): the command list's names of the added forms' own moves.
bool BurstLimitGokuSsj4Name(PPCRegister& r3, PPCRegister& r4) {
  static constexpr const char* kNames[] = {"x10 Kamehameha", "Final Shine Attack",
                                           "Shining Rage Attack", "Big Bang Attack",
                                           "Full Power Final Shine"};
  const uint32_t index = r4.u32 - kGokuSsj4KameText;
  if (index >= std::size(kNames) || (r3.u32 & 0xFF) != 2) {
    return false;
  }
  static uint32_t names[std::size(kNames)] = {};
  auto* memory = GuestMemory();
  if (!memory) {
    return false;
  }
  if (!names[index]) {
    const std::string text = kNames[index];
    const uint32_t address = memory->SystemHeapAlloc(64);
    if (!address) {
      return false;
    }
    for (uint32_t i = 0; i <= text.size(); ++i) {
      rex::memory::store_and_swap<uint16_t>(memory->TranslateVirtual<uint8_t*>(address + i * 2),
                                            i < text.size() ? uint16_t(text[i]) : 0);
    }
    names[index] = address;
  }
  r3.u64 = names[index];
  return true;
}

// burstlimit_ultimates.cpp, the command list's ultimate name: the text id of
// `slot` when the list's fighter is Vegeta in his added form, else 0.
uint32_t BurstLimitFormsUltimateText(uint32_t slot) {
  auto* memory = slot < 2 && VegetaExtraActive() ? GuestMemory() : nullptr;
  const uint32_t list = memory ? LoadU32(memory, 0x84240000 - 9204) : 0;
  const uint32_t fighter = list ? LoadU32(memory, list + 440) : 0;
  if (!fighter || (LoadU32(memory, fighter + 8) >> 16) != 3 ||
      (LoadU32(memory, fighter + 1200) >> 16) != kVegetaExtraForm) {
    return 0;
  }
  return kGokuSsj4KameText + 3 + slot;
}

// sub_82171610 (is this button code pressed now): r3 = the pad state (word per
// button: frames since the press, 1 = this frame; +8 = X, +12 = Y), r4 = the
// code of a moveset entry, r5 = also accept a press of the last frames. The game
// knows X + guard (5) and Y + guard (6), but not X + Y together (3), although
// its priority table has it: entries with code 3 never match. Same rule as its
// own two: one pressed this frame and the other within the last 4.
REX_EXTERN(__imp__sub_82171610);
extern "C" REX_FUNC(sub_82171610) {
  auto* memory = (ctx.r4.u32 & 0xFFFF) == 3 ? GuestMemory() : nullptr;
  if (memory) {
    const int32_t x = static_cast<int32_t>(LoadU32(memory, ctx.r3.u32 + 8));
    const int32_t y = static_cast<int32_t>(LoadU32(memory, ctx.r3.u32 + 12));
    const bool recent = x > 0 && x < 5 && y > 0 && y < 5;
    ctx.r3.u64 = recent && (x == 1 || y == 1 || (ctx.r5.u32 & 0xFF) != 0);
    return;
  }
  __imp__sub_82171610(ctx, base);
}

// The command list has no picture for X + Y either (an empty line): picture 12,
// unused by the game, drawn like its X + guard (11) with Y for the last button.
constexpr uint32_t kXPlusY = 12, kXPlusGuard = 11;
static thread_local bool g_making_command_list = false;
static thread_local bool g_drawing_x_plus_y = false;
// sub_821CACA8: a moveset entry and its follow-ups -> lines of the list.
REX_EXTERN(__imp__sub_821CACA8);
extern "C" REX_FUNC(sub_821CACA8) {
  const bool outer = g_making_command_list;
  g_making_command_list = true;
  __imp__sub_821CACA8(ctx, base);
  g_making_command_list = outer;
}
// sub_82141328: button code -> picture.
REX_EXTERN(__imp__sub_82141328);
extern "C" REX_FUNC(sub_82141328) {
  if (g_making_command_list && (ctx.r3.u32 & 0xFFFF) == 3) {
    ctx.r3.u64 = kXPlusY;
    return;
  }
  __imp__sub_82141328(ctx, base);
}
// sub_821CB838: draws one step (r3: +0 direction, +2 button picture).
REX_EXTERN(__imp__sub_821CB838);
extern "C" REX_FUNC(sub_821CB838) {
  auto* memory = GuestMemory();
  const uint32_t step = ctx.r3.u32;
  const uint32_t pictures = memory && step ? LoadU32(memory, step) : 0;
  if ((pictures & 0xFFFF) != kXPlusY) {
    __imp__sub_821CB838(ctx, base);
    return;
  }
  auto* word = memory->TranslateVirtual<uint8_t*>(step);
  rex::memory::store_and_swap<uint32_t>(word, (pictures & 0xFFFF0000) | kXPlusGuard);
  g_drawing_x_plus_y = true;
  __imp__sub_821CB838(ctx, base);
  g_drawing_x_plus_y = false;
  rex::memory::store_and_swap<uint32_t>(word, pictures);
}
// sub_821CB390: draws one button (r3: 1 = X, 2 = Y, 3 = guard, 18 = plus).
REX_EXTERN(__imp__sub_821CB390);
extern "C" REX_FUNC(sub_821CB390) {
  if (g_drawing_x_plus_y && ctx.r3.u32 == 3) {
    ctx.r3.u64 = 2;
  }
  __imp__sub_821CB390(ctx, base);
}
