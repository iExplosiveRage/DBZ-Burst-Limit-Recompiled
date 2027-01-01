// Controller buttons in a fight: any action on any button, also the same
// action on several buttons ("Controller" in the main menu and F1 > GAME, the
// screen of burstlimit_buttonscreen.cpp). The game's own Control Settings only swap two buttons, so there every
// action always sits on exactly one.
//
// The game itself has no such limit. A fight keeps a button table per player
// ([0x841B5130] + 160 + player * 18: a u16, then a u16 mask of actions for
// each of LB, LT, RB, RT, A, B, X, Y) and sub_821706B0, which builds the
// controller's command word, runs all the actions in a held button's mask.
// sub_821766E0 returns that table and sub_821706B0 is its only caller, so it
// gets a copy here with the changed buttons. Nothing else sees it: the menus,
// the pause menu and "press repeatedly" prompts read the buttons themselves,
// and the save and the Control Settings screen keep the game's table.
//
// Online nothing has to match: the PCs exchange command words, which are
// made from the buttons on each player's own PC.
//
// L3 and R3 aren't in the game's table; their actions are added to the
// finished command word (BurstLimitButtonMapInput). The keyboard has its own
// keys for every action (F1 > KEYBOARD), so while a player is on the keyboard
// the game's table is used as it is.

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/ui/overlay/quick_menu.h>

#include "burstlimit_buttonmap.h"

#define BUTTON_CVAR(name, text)                                                                 \
  REXCVAR_DEFINE_STRING(name, "default", "Input", text                                          \
                        " in a fight: default (the game's Control Settings), guard, ki_blast, " \
                        "rush, smash, aura_spark, transform, blow_away, pursuit, ki_charge or " \
                        "none. Several buttons can have the same action")                       \
      .allowed({"default", "guard", "ki_blast", "rush", "smash", "aura_spark", "transform",     \
                "blow_away", "pursuit", "ki_charge", "none"})                                   \
      .lifecycle(rex::cvar::Lifecycle::kHotReload)

BUTTON_CVAR(button_a, "Player 1's A");
BUTTON_CVAR(button_b, "Player 1's B");
BUTTON_CVAR(button_x, "Player 1's X");
BUTTON_CVAR(button_y, "Player 1's Y");
BUTTON_CVAR(button_lb, "Player 1's LB");
BUTTON_CVAR(button_rb, "Player 1's RB");
BUTTON_CVAR(button_lt, "Player 1's LT");
BUTTON_CVAR(button_rt, "Player 1's RT");
BUTTON_CVAR(button_l3, "Player 1's L3");
BUTTON_CVAR(button_r3, "Player 1's R3");
BUTTON_CVAR(button_p2_a, "Player 2's A");
BUTTON_CVAR(button_p2_b, "Player 2's B");
BUTTON_CVAR(button_p2_x, "Player 2's X");
BUTTON_CVAR(button_p2_y, "Player 2's Y");
BUTTON_CVAR(button_p2_lb, "Player 2's LB");
BUTTON_CVAR(button_p2_rb, "Player 2's RB");
BUTTON_CVAR(button_p2_lt, "Player 2's LT");
BUTTON_CVAR(button_p2_rt, "Player 2's RT");
BUTTON_CVAR(button_p2_l3, "Player 2's L3");
BUTTON_CVAR(button_p2_r3, "Player 2's R3");

#undef BUTTON_CVAR

REX_EXTERN(__imp__sub_821766E0);

namespace {

constexpr uint32_t kBattlePointer = 0x841B5130;
constexpr uint32_t kBattleMode = 200;        // u16, 1 = online: player 1's table for the local player
constexpr uint32_t kTableSize = 18;
constexpr uint32_t kInputCommand = 64;       // the input object: u64 command word
constexpr uint32_t kInputPlayer = 72;
constexpr uint32_t kInputSlot = 76;
constexpr uint32_t kSlotTable = 0x8424DB58 + 28;  // controller slot -> pad, 28 bytes each
constexpr uint32_t kPads = 0x8413F5F0;
constexpr uint32_t kPadSize = 212;
constexpr uint32_t kPadHeldFrames = 108;     // s32 per button of the table, > 0 = held
// The game's Control Settings: [kSettings] + 60 + player * 18 = u8 type, u8,
// then the masks when the type is 2 (own swaps); the masks of types 0 and 1
// are in kPresets (sub_8217AEA8 makes a fight's table from them).
constexpr uint32_t kSettings = 0x825205E8;
constexpr uint32_t kSettingsTable = 60;
constexpr uint32_t kPresets = 0x8200CFD0;
constexpr uint32_t kFighters = 0x84239C10;
constexpr uint32_t kFighterRepress = 5228;  // u16 per button: let go before Ki Blast counts again

// The actions in the order of the game's mask bits, and their command bits
// (sub_821706B0).
enum Action : int {
  kRush, kSmash, kGuard, kKiBlast, kAuraSpark, kTransform, kBlowAway, kPursuit,
  kActionCount,
  kKiCharge = kActionCount,  // not the game's: burstlimit_kicharge.cpp
  kNone,
  kDefault,
};
constexpr std::array<int, kActionCount> kCommandBit = {40, 43, 41, 42, 45, 44, 39, 38};

struct ActionName {
  const char* value;
  const char* text;
  int action;
};
constexpr ActionName kActions[] = {
    {"guard", "Guard", kGuard},
    {"ki_blast", "Ki Blast", kKiBlast},
    {"rush", "Rush Attack", kRush},
    {"smash", "Smash Attack", kSmash},
    {"aura_spark", "Aura Spark", kAuraSpark},
    {"transform", "Transform", kTransform},
    {"blow_away", "Blow-Away Attack", kBlowAway},
    {"pursuit", "Pursuit", kPursuit},
    {"ki_charge", "Ki charge", kKiCharge},
    {"none", "Nothing", kNone},
};

struct Button {
  const char* cvar[2];
  int table;       // its place in the game's table, -1 = L3 / R3
  uint32_t pad;    // its bit in the pad's buttons
  int standard;    // its action before any swap
};
// In the order of BurstLimitMapButton.
constexpr Button kButtons[] = {
    {{"button_a", "button_p2_a"}, 4, 0x1000, kGuard},
    {{"button_b", "button_p2_b"}, 5, 0x2000, kKiBlast},
    {{"button_x", "button_p2_x"}, 6, 0x4000, kRush},
    {{"button_y", "button_p2_y"}, 7, 0x8000, kSmash},
    {{"button_lb", "button_p2_lb"}, 0, 0x100, kAuraSpark},
    {{"button_rb", "button_p2_rb"}, 2, 0x200, kTransform},
    {{"button_lt", "button_p2_lt"}, 1, 0x10000, kBlowAway},
    {{"button_rt", "button_p2_rt"}, 3, 0x20000, kPursuit},
    {{"button_l3", "button_p2_l3"}, -1, 0x40, kKiCharge},
    {{"button_r3", "button_p2_r3"}, -1, 0x80, kNone},
};
constexpr size_t kButtonCount = std::size(kButtons);
constexpr size_t kL3 = 8, kR3 = 9;

// The picks as actions, kept by the settings' change callbacks: the guest
// reads them every frame.
std::array<std::array<std::atomic<int>, kButtonCount>, 2> g_pick;
std::array<std::atomic<bool>, 2> g_changed{};
uint32_t g_tables = 0;  // guest copy of both players' tables

int ActionFromValue(std::string_view value) {
  for (const ActionName& name : kActions) {
    if (value == name.value) {
      return name.action;
    }
  }
  return kDefault;
}

void ReadPicks() {
  for (int player = 0; player < 2; ++player) {
    bool changed = false;
    for (size_t i = 0; i < kButtonCount; ++i) {
      const int action = ActionFromValue(rex::cvar::GetFlagByName(kButtons[i].cvar[player]));
      g_pick[player][i].store(action, std::memory_order_relaxed);
      changed |= action != kDefault;
    }
    g_changed[player].store(changed, std::memory_order_release);
  }
}

rex::memory::Memory* Memory() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}

template <typename T>
T Load(rex::memory::Memory* memory, uint32_t address) {
  return rex::memory::load_and_swap<T>(memory->TranslateVirtual<uint8_t*>(address));
}

template <typename T>
void Store(rex::memory::Memory* memory, uint32_t address, T value) {
  rex::memory::store_and_swap<T>(memory->TranslateVirtual<uint8_t*>(address), value);
}

// The pad (= the user) an input object reads, -1 = none.
int PadOf(rex::memory::Memory* memory, uint32_t input) {
  const int32_t slot = Load<int32_t>(memory, input + kInputSlot);
  if (slot < 0 || slot >= 2) {
    return -1;
  }
  const uint32_t pad = Load<uint32_t>(memory, kSlotTable + uint32_t(slot) * 28);
  return pad < 4 ? int(pad) : -1;
}

// The player whose table an input object uses, as sub_821706B0 picks it.
int PlayerOf(rex::memory::Memory* memory, uint32_t input) {
  const uint32_t battle = Load<uint32_t>(memory, kBattlePointer);
  if (battle && Load<uint16_t>(memory, battle + kBattleMode) == 1) {
    return 0;
  }
  const uint32_t player = Load<uint32_t>(memory, input + kInputPlayer);
  return player < 2 ? int(player) : -1;
}

bool OnKeyboard(int pad) {
  auto* runtime = rex::Runtime::instance();
  auto* input = runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
  return input && input->LastInputWasKeyboard(uint32_t(pad));
}

// Whether the settings say anything about this input object's buttons.
bool Applies(rex::memory::Memory* memory, uint32_t input, int& player, int& pad) {
  if (!g_changed[0].load(std::memory_order_acquire) &&
      !g_changed[1].load(std::memory_order_acquire)) {
    return false;
  }
  player = PlayerOf(memory, input);
  pad = PadOf(memory, input);
  return player >= 0 && pad >= 0 && g_changed[player].load(std::memory_order_acquire) &&
         !OnKeyboard(pad);
}

}  // namespace

// The button table of player r3 (0 = no fight). r27 = the input object of
// sub_821706B0, its only caller.
extern "C" REX_FUNC(sub_821766E0) {
  __imp__sub_821766E0(ctx, base);
  const uint32_t table = ctx.r3.u32;
  auto* memory = Memory();
  int player = -1, pad = -1;
  if (!table || !memory || !Applies(memory, ctx.r27.u32, player, pad)) {
    return;
  }
  if (!g_tables) {
    g_tables = memory->SystemHeapAlloc(kTableSize * 2);
    if (!g_tables) {
      return;
    }
  }
  const uint32_t copy = g_tables + uint32_t(player) * kTableSize;
  for (uint32_t i = 0; i < kTableSize; i += 2) {
    Store<uint16_t>(memory, copy + i, Load<uint16_t>(memory, table + i));
  }
  for (size_t i = 0; i < kButtonCount; ++i) {
    const int action = g_pick[player][i].load(std::memory_order_relaxed);
    if (kButtons[i].table >= 0 && action != kDefault) {
      Store<uint16_t>(memory, copy + 2 + uint32_t(kButtons[i].table) * 2,
                      action < kActionCount ? uint16_t(1u << action) : uint16_t(0));
    }
  }
  ctx.r3.u64 = copy;
}

// The command word of an input object is built (hook 0x82172340, through
// burstlimit_kicharge.cpp): adds the actions of L3 and R3.
void BurstLimitButtonMapInput(rex::memory::Memory* memory, uint32_t input) {
  int player = -1, pad = -1;
  if (!Applies(memory, input, player, pad)) {
    return;
  }
  const uint32_t state = kPads + uint32_t(pad) * kPadSize;
  const uint32_t buttons = Load<uint32_t>(memory, state) | Load<uint32_t>(memory, state + 16);
  static uint32_t s_previous[4] = {};
  const uint32_t pressed = buttons & ~s_previous[pad];
  s_previous[pad] = buttons;
  uint64_t add = 0;
  int host = 0;  // the table's buttons looked at so far
  for (size_t i : {kL3, kR3}) {
    const int action = g_pick[player][i].load(std::memory_order_relaxed);
    if (action >= kActionCount) {
      continue;
    }
    bool held = (buttons & kButtons[i].pad) != 0;
    if (action == kKiBlast) {
      // The game wants Ki Blast let go and pressed again after some moves: a
      // flag per button of its table, cleared by a new press. L3 / R3 use the
      // flag of a button that has no Ki Blast (the game never looks at it).
      const uint32_t fighter =
          Load<uint32_t>(memory, kFighters + Load<uint32_t>(memory, input + kInputPlayer) * 4);
      const uint32_t table = Load<uint32_t>(memory, kBattlePointer) + 160 + uint32_t(player) * kTableSize;
      uint32_t flag = 0;
      for (; host < 8 && !flag; ++host) {
        uint16_t mask = Load<uint16_t>(memory, table + 2 + uint32_t(host) * 2);
        for (size_t j = 0; j < kButtonCount; ++j) {
          if (kButtons[j].table == host) {
            const int pick = g_pick[player][j].load(std::memory_order_relaxed);
            mask = pick == kDefault ? mask : pick < kActionCount ? uint16_t(1u << pick) : uint16_t(0);
          }
        }
        if (!(mask & (1u << kKiBlast))) {
          flag = fighter ? fighter + kFighterRepress + uint32_t(host) * 2 : 0;
        }
      }
      if (held && flag && Load<uint16_t>(memory, flag)) {
        if (pressed & kButtons[i].pad) {
          Store<uint16_t>(memory, flag, 0);
        } else {
          held = false;
        }
      }
    }
    if (held) {
      add |= 1ull << kCommandBit[size_t(action)];
    }
  }
  if (add) {
    Store<uint64_t>(memory, input + kInputCommand, Load<uint64_t>(memory, input + kInputCommand) | add);
  }
}

// Whether this input object's Ki charge button is held; `buttons` = its pad's.
// L3 unless the settings say otherwise (not with R3: L3 + R3 is a combo).
bool BurstLimitButtonMapKiCharge(rex::memory::Memory* memory, uint32_t input, uint32_t buttons) {
  const uint32_t l3 = kButtons[kL3].pad, r3 = kButtons[kR3].pad;
  const bool both = (buttons & (l3 | r3)) == (l3 | r3);
  int player = -1, pad = -1;
  if (!Applies(memory, input, player, pad)) {
    return (buttons & l3) && !both;
  }
  for (size_t i = 0; i < kButtonCount; ++i) {
    int action = g_pick[player][i].load(std::memory_order_relaxed);
    if (action == kDefault && kButtons[i].table < 0) {
      action = kButtons[i].standard;
    }
    if (action == kKiCharge && (buttons & kButtons[i].pad) && !(both && kButtons[i].table < 0)) {
      return true;
    }
  }
  return false;
}

// The action the game's own Control Settings have on a button.
static int GameAction(int player, size_t button) {
  auto* memory = Memory();
  if (kButtons[button].table < 0 || !memory) {
    return kButtons[button].standard;
  }
  const uint32_t settings = Load<uint32_t>(memory, kSettings);
  if (!settings) {
    return kButtons[button].standard;
  }
  uint32_t table = settings + kSettingsTable + uint32_t(player) * kTableSize;
  const uint8_t type = Load<uint8_t>(memory, table);
  if (type != 2) {
    table = kPresets + (type == 1 ? kTableSize : 0);
  }
  const uint16_t mask = Load<uint16_t>(memory, table + 2 + uint32_t(kButtons[button].table) * 2);
  for (int action = 0; action < kActionCount; ++action) {
    if (mask == 1u << action) {
      return action;
    }
  }
  return kButtons[button].standard;
}

size_t BurstLimitMapActionCount() { return std::size(kActions); }

const char* BurstLimitMapActionText(size_t index) {
  return index < std::size(kActions) ? kActions[index].text : "";
}

BurstLimitMapped BurstLimitMapGet(int player, BurstLimitMapButton button) {
  const int pick = g_pick[size_t(player)][button].load(std::memory_order_relaxed);
  const int action = pick == kDefault ? GameAction(player, button) : pick;
  BurstLimitMapped mapped;
  mapped.changed = pick != kDefault;
  for (size_t i = 0; i < std::size(kActions); ++i) {
    if (kActions[i].action == action) {
      mapped.action = i;
      mapped.nothing = action == kNone;
      mapped.off = action == kKiCharge && rex::cvar::GetFlagByName("ki_charge") != "true";
    }
  }
  return mapped;
}

void BurstLimitMapSet(int player, BurstLimitMapButton button, size_t action) {
  if (action >= std::size(kActions)) {
    return;
  }
  // The game's own action: back to following its Control Settings.
  const bool standard = kActions[action].action == GameAction(player, button);
  const char* value = standard ? "default" : kActions[action].value;
  rex::cvar::SetFlagByName(kButtons[button].cvar[player], value);
  rex::ReXApp::SaveConfigCommand();
  REXLOG_INFO("Controller buttons: {} = {}", kButtons[button].cvar[player], value);
}

void BurstLimitMapReset(int player) {
  for (const Button& button : kButtons) {
    rex::cvar::SetFlagByName(button.cvar[player], "default");
  }
  rex::ReXApp::SaveConfigCommand();
  REXLOG_INFO("Controller buttons: player {}'s are back to the defaults", player + 1);
}

// The actions that are on no button any more (a button was given away).
std::string BurstLimitMapMissing(int player) {
  std::string missing;
  for (size_t i = 0; i < std::size(kActions); ++i) {
    if (kActions[i].action >= kActionCount) {
      continue;
    }
    bool found = false;
    for (size_t button = 0; button < kButtonCount; ++button) {
      found |= BurstLimitMapGet(player, BurstLimitMapButton(button)).action == i;
    }
    if (!found) {
      missing += (missing.empty() ? "" : ", ") + std::string(kActions[i].text);
    }
  }
  return missing;
}

// F1 > GAME: opens the button screen.
void BurstLimitButtonMapMenu(rex::ui::QuickMenuSection& section) {
  using Item = rex::ui::QuickMenuItem;
  for (const Button& button : kButtons) {
    for (const char* cvar : button.cvar) {
      rex::cvar::RegisterChangeCallback(cvar, [](std::string_view, std::string_view) { ReadPicks(); });
    }
  }
  ReadPicks();
  Item& item = section.items.emplace_back();
  item.kind = Item::Kind::kAction;
  item.label = "Controller buttons";
  item.action_label = "Open";
  item.help =
      "What each controller button does in a fight, for both players. The same action can be on "
      "several buttons. Also in the main menu: Controller.";
  item.action = [](const std::string&) {
    BurstLimitOpenButtonScreen("the settings menu");
    rex::ReXApp::ToggleQuickMenuCommand();  // closes the settings menu
  };
}
