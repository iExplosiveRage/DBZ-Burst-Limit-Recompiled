// A 4th ultimate for Goku: Dragon Fist (with the mod that brings its moves in
// Goku's moveset, PAC/CMN/CH/BCGOK/BCGOKM0.AMB, and his Super Saiyan 2 files).
//
// How the game does ultimates: each character has a list of up to 3 at
// 0x826DF6D8[character] -> {u16 count, (u16 text id, u16 slot) x count}; the
// Ultimate window after the character pick shows it (rows = the list), and
// the slot of the row picked goes into the side's block (+48), the battle
// settings (+12), the match request (+14) and the player (+40). In the fight
// the ultimate input (Up + B, full ki) takes the moveset's #BCM ultimate
// entries whose condition has bit 0x100 << slot (sub_82170370); the ki gauge
// size is the record's bars for the slot (record +8 + i * 4 = {slot, bars}).
// The save keeps 3 unlock bytes per character (+2377 + c * 3 + slot).
//
// Dragon Fist is slot 3, a 4th row: Goku's list becomes {4, ..., (text, 3)}
// and the #BCM entry for it has all three bits 0x700 (no retail entry has more
// than one), which only slot 3 takes. Places that assume 3 rows or 3 slots:
// - the window keeps each row's slot in 0x8424D664[side * 3 + row] (3 per
//   side; row 3 would be the other side's): row 3's slot is kept here
//   (g_rows) and every reader of that array gets it from here;
// - the window's lock / NEW flags are 3 + 3 bytes (+16..+21 of its block; a
//   4th row's lock byte is the first NEW byte): the NEW flags move to +2000;
// - its cost column looks the slot up in the record's 3 pairs: row 3 gets
//   kDragonFistBars here; so do the match request's ki gauge (+50), the gauge
//   when Training changes the ultimate, and the ki taken when it fires;
// - the save's unlock bytes: slot 3 is always unlocked and never marked seen;
// - the command list shows the ultimate entries of the slot picked, by name.
// Online both PCs have the same mods (part of the online version), so the
// slot that crosses (settings +12, sub_82211D70) means the same on both.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <string>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_BOOL(goku_dragon_fist, true, "Patches",
                    "Goku's 4th ultimate, Dragon Fist, in the Ultimate window (all his forms) when "
                    "the Goku Super Saiyan 2 mod with its moves is in use")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// burstlimit_forms.cpp / burstlimit_mods.cpp
bool BurstLimitGokuSsj2Active();
uint32_t BurstLimitFormsUltimateText(uint32_t slot);
bool BurstLimitModsReplacesFile(const std::string& name);

namespace {

constexpr uint32_t kLists = 0x826DF6D8;
constexpr uint32_t kRowSlots = 0x8424D664;  // u16 [2 sides][3 rows]
constexpr uint32_t kSideBlocks = 0x84249080;
constexpr uint32_t kSideBlockStride = 0x60;
constexpr uint32_t kSideUltimate = 48;
constexpr uint32_t kSettings = 0x8424D568;  // 72 bytes per side, +0 character, +12 slot
constexpr uint32_t kSettingsStride = 72;
constexpr uint32_t kSlot = 3;
constexpr uint32_t kRow = 3;
constexpr uint16_t kDragonFistBars = 4;
constexpr uint32_t kNewFlags = 2000;  // in the window's block (10264 bytes; rows use up to +1045)
constexpr const char* kName = "Dragon Fist";

std::atomic<int> g_active{-1};  // -1 not decided yet
std::atomic<uint32_t> g_list{0};  // Goku's 4-entry list (guest)
std::atomic<uint32_t> g_original{0};
std::atomic<uint32_t> g_name{0};  // UTF-16 "Dragon Fist" (guest)
std::array<std::atomic<bool>, 2> g_rows{};  // the side's window shows the 4th row

rex::memory::Memory* GuestMemory() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}
uint32_t R32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a));
}
uint16_t R16(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint16_t>(m->TranslateVirtual<uint8_t*>(a));
}
void W32(rex::memory::Memory* m, uint32_t a, uint32_t v) {
  rex::memory::store_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a), v);
}
void W16(rex::memory::Memory* m, uint32_t a, uint16_t v) {
  rex::memory::store_and_swap<uint16_t>(m->TranslateVirtual<uint8_t*>(a), v);
}

bool Active() {
  int active = g_active.load(std::memory_order_relaxed);
  if (active < 0) {
    active = REXCVAR_GET(goku_dragon_fist) && BurstLimitGokuSsj2Active() &&
             BurstLimitModsReplacesFile("BCGOKM0.AMB");
    g_active.store(active, std::memory_order_relaxed);
    REXLOG_INFO("Goku Dragon Fist (4th ultimate): {}", active ? "on" : "off");
  }
  return active != 0;
}

bool SideRows(uint32_t side) {
  return side <= 1 && g_rows[side].load(std::memory_order_relaxed);
}

// Goku's list with Dragon Fist and its name (once, in guest memory); the
// list pointer of character 0 then points at it.
void Ensure(rex::memory::Memory* memory) {
  if (!memory || !Active() || g_list.load()) {
    return;
  }
  const uint32_t original = R32(memory, kLists);
  const uint16_t count = R16(memory, original);
  const uint32_t list = memory->SystemHeapAlloc(4 + 4 * 8);
  const uint32_t name = memory->SystemHeapAlloc(64);
  if (!list || !name || count == 0 || count > 3) {
    return;
  }
  for (uint32_t i = 0; i < count; ++i) {
    W32(memory, list + 2 + i * 4, R32(memory, original + 2 + i * 4));
  }
  // The text id of the new row is only a placeholder (its name is replaced).
  W16(memory, list + 2 + count * 4, R16(memory, original + 2));
  W16(memory, list + 4 + count * 4, uint16_t(kSlot));
  W16(memory, list, uint16_t(count + 1));
  const std::string text = kName;
  for (size_t c = 0; c < text.size(); ++c) {
    W16(memory, name + uint32_t(c) * 2, uint16_t(uint8_t(text[c])));
  }
  W16(memory, name + uint32_t(text.size()) * 2, 0);
  g_original.store(original);
  g_name.store(name);
  g_list.store(list);
  W32(memory, kLists, list);
  REXLOG_INFO("Goku Dragon Fist: Goku's Ultimate list has {} entries (slot {} = Dragon Fist)",
              count + 1, kSlot);
}

uint16_t BarsFor(rex::memory::Memory* memory, uint32_t character, uint32_t slot, uint16_t bars) {
  return (slot == kSlot && character == 0 && Active()) ? kDragonFistBars : bars;
}

// A row's slot for the window code: row 3 of a side with the 4th row.
bool RowSlot(uint32_t side, uint32_t row, PPCRegister& value) {
  if (row != kRow || !SideRows(side)) {
    return false;
  }
  value.u64 = kSlot;
  return true;
}

}  // namespace

void BurstLimitGokuUltimatesEnsure() {
  Ensure(GuestMemory());
}

// --- The Ultimate window (sub_82234140; r31 = side, r19 = its block) ---

// From BurstLimitSlotsUltimates (0x82234350): r11 = the list, r29 = the
// character; slot_picked: the side picked an extra character (its own list,
// or Goku's three).
void BurstLimitGokuUltimateWindow(PPCRegister& r11, uint32_t character, uint32_t side,
                                  bool slot_picked) {
  if (side > 1) {
    return;
  }
  auto* memory = GuestMemory();
  Ensure(memory);
  const uint32_t list = g_list.load();
  bool rows = false;
  if (list && r11.u32 == list) {
    if (slot_picked || character != 0) {
      r11.u64 = g_original.load();
    } else {
      rows = true;
    }
  }
  g_rows[side].store(rows, std::memory_order_relaxed);
}

// From BurstLimitSlotsUltimatesUnlock (0x822343CC, after the lock / NEW loop):
// the NEW flags move to +kNewFlags (a 4th row's lock byte is +19), row 3 is
// unlocked and not NEW.
void BurstLimitGokuUltimateFlags(uint32_t block, uint32_t side) {
  auto* memory = GuestMemory();
  if (!memory || !SideRows(side)) {
    return;
  }
  uint8_t* b = memory->TranslateVirtual<uint8_t*>(block);
  b[kNewFlags + 0] = b[19];
  b[kNewFlags + 1] = b[20];
  b[kNewFlags + 2] = b[21];
  b[kNewFlags + 3] = 0;
  b[16 + kRow] = 0;
}

// From BurstLimitSlotsUltimateName (0x82234444): row r27's name was stored at [r29].
void BurstLimitGokuUltimateRowName(uint32_t row, uint32_t at, uint32_t side) {
  auto* memory = GuestMemory();
  if (!memory || row != kRow || !SideRows(side) || !g_name.load()) {
    return;
  }
  W32(memory, at, g_name.load());
}

// Mid-asm hook at 0x82234458 (sth r11,0(r28): row r27 - 1's slot into
// 0x8424D664[side * 3 + row]): a 4th row's isn't stored there (it would be
// the other side's row 0 or another global). r27 = row + 1.
bool BurstLimitGokuUltimateRowStore(PPCRegister& r27) {
  return r27.s32 > 3;
}

// Mid-asm hook at 0x822346C8 (after the cost column loop): row 3's cost,
// a UTF-16 number in the block (+22 + row * 256) like the game's, its pointer
// at r1 + 112 + (side * 3 + row) * 4.
void BurstLimitGokuUltimateCost(PPCRegister& r1, PPCRegister& r19, PPCRegister& r21,
                                PPCRegister& r31) {
  auto* memory = GuestMemory();
  const uint32_t side = r31.u32;
  if (!memory || !SideRows(side) || r21.s32 <= int32_t(kRow)) {
    return;
  }
  const uint32_t text = r19.u32 + 22 + kRow * 256;
  W16(memory, text, uint16_t('0' + kDragonFistBars));
  W16(memory, text + 2, 0);
  W32(memory, r1.u32 + 112 + (side * 3 + kRow) * 4, text);
}

// Mid-asm hook at 0x82234738 (mr r4,r30: the row the cursor starts on, the
// one whose slot is the side's +48): r30 = row, r31 = side.
void BurstLimitGokuUltimateCursor(PPCRegister& r30, PPCRegister& r31) {
  auto* memory = GuestMemory();
  const uint32_t side = r31.u32;
  if (memory && SideRows(side) &&
      R32(memory, kSideBlocks + side * kSideBlockStride + kSideUltimate) == kSlot) {
    r30.u64 = kRow;
  }
}

// Mid-asm hooks at 0x82234798 / 0x82234B50 / 0x82234C08 / 0x82234CFC (online:
// the row's slot, just read from 0x8424D664, goes to the other PC): r10 =
// slot, r30 = row, r31 = side.
void BurstLimitGokuUltimateSend(PPCRegister& r10, PPCRegister& r30, PPCRegister& r31) {
  RowSlot(r31.u32, r30.u32, r10);
}

// Mid-asm hook at 0x82234998 (online, the other side's window: no row of
// 0x8424D664 had its slot r10; r31 = its settings entry): slot 3 -> row 3.
bool BurstLimitGokuUltimateRemote(PPCRegister& r10, PPCRegister& r30, PPCRegister& r31) {
  const uint32_t side = (r31.u32 - kSettings) / kSettingsStride;
  if (side > 1 || !SideRows(side) || (r10.u32 & 0xFFFF) != kSlot) {
    return false;
  }
  r30.u64 = kRow;
  return true;
}

// After the window: the screens map the row picked to its slot through
// 0x8424D664 (lhzx r11 then extsh): Training 0x82265890 (row r29, block r31),
// Versus 0x82270B50 / 0x82271390 (r29, r30), 0x8226BEB0 (r28, r30), online
// 0x8227CB3C (r26, block r30 - 4). The block's +0 is the side.
namespace {
void ReaderSlot(PPCRegister& r11, uint32_t row, uint32_t block) {
  auto* memory = GuestMemory();
  if (memory && block) {
    RowSlot(R32(memory, block), row, r11);
  }
}
}  // namespace
void BurstLimitGokuUltimateReadTraining(PPCRegister& r11, PPCRegister& r29, PPCRegister& r31) {
  ReaderSlot(r11, r29.u32, r31.u32);
}
void BurstLimitGokuUltimateReadVersus(PPCRegister& r11, PPCRegister& r29, PPCRegister& r30) {
  ReaderSlot(r11, r29.u32, r30.u32);
}
void BurstLimitGokuUltimateReadOther(PPCRegister& r11, PPCRegister& r28, PPCRegister& r30) {
  ReaderSlot(r11, r28.u32, r30.u32);
}
void BurstLimitGokuUltimateReadOnline(PPCRegister& r11, PPCRegister& r26, PPCRegister& r30) {
  ReaderSlot(r11, r26.u32, r30.u32 - 4);
}
// Mid-asm hook at 0x82234758 (the widget gets the NEW flags, r4 = r19 + 19).
void BurstLimitGokuUltimateNewFlags(PPCRegister& r4, PPCRegister& r19, PPCRegister& r31) {
  if (SideRows(r31.u32)) {
    r4.u64 = r19.u32 + kNewFlags;
  }
}

// From BurstLimitSlotsConfirmUltimateName (0x8223D018, "Start battle with
// these settings?"): r3 = the name of the side's ultimate (slot [r29 + 32]).
void BurstLimitGokuUltimateConfirmName(PPCRegister& r3, uint32_t side_character_field) {
  auto* memory = GuestMemory();
  if (!memory || !Active() || !g_name.load()) {
    return;
  }
  if (R32(memory, side_character_field) == 0 &&
      R32(memory, side_character_field + 32) == kSlot) {
    r3.u64 = g_name.load();
  }
}

// --- The fight ---

// Mid-asm hook at the start of sub_82170370 (r3 = fighter, r4 = the #BCM
// entry's condition): may the player's ultimate slot use this entry. The
// game's rule (bit 0x100 << slot, slots 0-2) plus slot 3 for entries with all
// three bits. Replaces the function (returns true with r3 = the answer).
bool BurstLimitUltimateSlotCheck(PPCRegister& r3, PPCRegister& r4) {
  auto* memory = GuestMemory();
  if (!memory) {
    return false;
  }
  const uint32_t player = r3.u32 ? R32(memory, r3.u32 + 4) : 0;
  if (!player) {
    r3.u64 = 0;
    return true;
  }
  const int32_t slot = int16_t(R16(memory, player + 40));
  const uint32_t condition = r4.u32;
  if ((condition & 0x700) == 0x700) {
    r3.u64 = slot == int32_t(kSlot) ? 1 : 0;
    return true;
  }
  r3.u64 = (slot >= 0 && slot < 3 && (condition & (0x100u << slot))) ? 1 : 0;
  return true;
}

// Mid-asm hook at 0x822121A4 in sub_822120A0 (the match request from the
// settings): r10 = the side's settings (+0 character, +12 slot), r11 = the
// request entry; +50 = the ki gauge (bars * 1000), from the record's pairs.
void BurstLimitUltimateRequestBars(PPCRegister& r10, PPCRegister& r11) {
  auto* memory = GuestMemory();
  if (!memory) {
    return;
  }
  const uint32_t character = R16(memory, r10.u32);
  const uint32_t slot = R16(memory, r10.u32 + 12);
  if (slot == kSlot && character == 0 && Active()) {
    W16(memory, r11.u32 + 50, uint16_t(kDragonFistBars * 1000));
  }
}

// Mid-asm hook at 0x821A4604 in sub_821A4560 (Training: the ultimate changed
// in the pause menu): r7 = the request entry, r10 = slot, r31 = the player.
void BurstLimitUltimateTrainingBars(PPCRegister& r7, PPCRegister& r10, PPCRegister& r31) {
  auto* memory = GuestMemory();
  if (memory && (r10.u32 & 0xFFFF) == kSlot && R16(memory, r31.u32 + 36) == 0 && Active()) {
    W16(memory, r7.u32 + 50, uint16_t(kDragonFistBars * 1000));
  }
}

// Mid-asm hook at 0x8218EB7C in sub_8218EAB8 (the ki an ultimate takes):
// r9 = slot, r10 = the record (+0 character), r11 = its bars.
void BurstLimitUltimateFireBars(PPCRegister& r9, PPCRegister& r10, PPCRegister& r11) {
  auto* memory = GuestMemory();
  if (memory && (r9.u32 & 0xFFFF) == kSlot && r10.u32) {
    r11.u64 = BarsFor(memory, R16(memory, r10.u32), kSlot, uint16_t(r11.u32));
  }
}

// Mid-asm hook at 0x821A41C0 in sub_821A4150 (an ultimate's event id 60 +
// slot * 10): slot 3 uses slot 1's (Super Kamehameha).
void BurstLimitUltimateEventId(PPCRegister& r11) {
  if (r11.u32 == kSlot * 10) {
    r11.u64 = 10;
  }
}

// Mid-asm hook at 0x8221B778 in sub_8221B540 (after a battle the ultimate
// used is marked seen in the save, 3 bytes per character): slot 3 has none.
void BurstLimitUltimateSaveSeen(PPCRegister& r10) {
  if ((r10.u32 & 0xFFFF) == kSlot) {
    r10.u64 = 0xFFFF;
  }
}

// Mid-asm hook at 0x821CAFB4 in sub_821CACA8 (the command list hides the
// ultimate entries of other slots): r10 = 0x100 << slot, r11 = the entry's
// condition, r26 = the request entry (+14 slot).
void BurstLimitUltimateCommandList(PPCRegister& r10, PPCRegister& r11, PPCRegister& r26) {
  auto* memory = GuestMemory();
  if (!memory || (r11.u32 & 0x700) != 0x700) {
    return;
  }
  r10.u64 = R16(memory, r26.u32 + 14) == kSlot ? 0x700 : 0;
}

// The command list's ultimate name (sub_821CD588: bl sub_82141F20, bank 2,
// id from 0x826C2F70[character * 3 + slot]): slot 3 -> "Dragon Fist".
// Before the call (0x821CD898 / 0x821CD920): r10 = slot, r4 = text id; after
// it (0x821CD89C / 0x821CD924): r3 = the text.
namespace {
thread_local bool t_name_next = false;
}
void BurstLimitUltimateListNameId(PPCRegister& r4, PPCRegister& r10) {
  if (const uint32_t text = BurstLimitFormsUltimateText(r10.u32 & 0xFF)) {
    r4.u64 = text;
  }
  t_name_next = (r10.u32 & 0xFF) == kSlot && Active() && g_name.load();
}
void BurstLimitUltimateListName(PPCRegister& r3) {
  if (t_name_next) {
    t_name_next = false;
    r3.u64 = g_name.load();
  }
}

// Mid-asm hook at 0x8223448C in sub_82234140, right after the rows were set
// (sub_822898D0: height [w+3468] = rows * row height [w+3496] + 140): the
// window's frame keeps the 3-row size, so 4 rows get 3/4 of the row height
// (the same total height); the widget's own row height is put back for 3.
namespace {
std::array<std::atomic<uint32_t>, 2> g_row_height{};
}
void BurstLimitGokuUltimateRowHeight(PPCRegister& r21, PPCRegister& r22, PPCRegister& r31) {
  auto* memory = GuestMemory();
  const uint32_t side = r31.u32;
  const uint32_t widget = r22.u32;
  if (!memory || side > 1 || !widget) {
    return;
  }
  uint32_t height = R32(memory, widget + 3496);
  const uint32_t saved = g_row_height[side].load();
  if (saved && height != saved && height * 4 == saved * 3) {
    height = saved;  // ours from the last time: the game's own again
  }
  if (!saved || height != saved) {
    g_row_height[side].store(height);
  }
  const uint32_t rows = r21.u32;
  const uint32_t use = (SideRows(side) && rows == 4) ? height * 3 / 4 : height;
  W32(memory, widget + 3496, use);
  W32(memory, widget + 3468, use * rows + 140);
}
