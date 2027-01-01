// The stage select's art around the card for a mod's stage (stage.toml, burstlimit_modstage.cpp):
//   menu_back = "menu_back.bin"        1024x720: the sepia picture behind the carousel (x 256-1280 of the 1280x720
//                                      screen). This key turns the stage's own art on; without it the stage keeps the
//                                      art the game picks (Planet Namek's), and the keys below do nothing
//   menu_title = "menu_title.bin"      560x84: the big word at the bottom left, white
//   menu_welcome = "menu_welcome.bin"  268x100: the 3 small lines at the top, white
//   menu_mascot = "menu_mascot.bin"    1024x1024: the parts of the figure on the left
//   menu_mascot_parts = "u v w h x y; ..."   up to 6 parts: where each is in that sheet and where its top left corner
//                                      is on the 1280x720 screen. In order: the base; 3 pieces in front of it and one
//                                      behind it (they hop in turn); the shadow (drawn half transparent, under all)
// All DXT5, 1 level, as the NUT keeps it (big-endian words); a missing one stays empty.
//
// How the game does it: the stage's group (table at 0x826E061C) picks 7 animations of _UISTS_TOP.AMA (tables at
// 0x826E0654-0x826E06FC; they go into the big picture's block at +0, +10, +2, +12, +4, +14, +6): the picture, the word
// and the lines come in, stay and leave, and so do the figure and the stage's name. The screen plays them by number,
// and does things of its own by number too (the trail behind the figure, the name), so a mod's stage takes the 7 of
// the Cell Game Ring - a base with 4 spires - but plays copies of them that show its own art: the animations' table in
// memory points at the copies while the mod's stage is the one shown, and at the game's own the rest of the time (only
// one stage's animations play at a time: the old ones have left before the next stage's are picked).
// The art is one texture, in place of texture 27 of UISTS_TOP.NUT (1024x720 of noise no animation or sprite uses).

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/ppc/function.h>
#include <rex/runtime.h>

#include "burstlimit_modstage_menu.h"

namespace {

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
};
struct Part {
  Rect sheet;
  float x = 0, y = 0;
};
constexpr uint32_t kParts = 6;
constexpr uint32_t kSheet = 1024;  // the figure's, square

// Where the art is in the texture: the picture, under it the word and the lines, right of it the figure's sheet.
constexpr uint32_t kBackW = 1024, kBackH = 720, kTitleW = 560, kTitleH = 84, kLinesW = 268, kLinesH = 100;
constexpr uint32_t kTextY = 724, kLinesX = 572, kPlainHeight = 828;

struct Art {
  std::vector<uint8_t> file;  // the texture as a NUT keeps it: header, data
  Part parts[kParts];
};
std::mutex g_mutex;
Art g_art;
std::atomic<bool> g_loaded{false};  // the game has made the texture with it

constexpr uint32_t kHeaderSize = 0x50;
// Texture 27's header, and FNV-1a 64 of its data (the US UISTS_TOP.NUT).
constexpr uint32_t kSpareTexture = 27;
constexpr uint32_t kSpareDataSize = 1024 * 720 / 2;
constexpr uint32_t kSpareGidx = 0x899B;
constexpr uint64_t kSpareOriginal = 0x06909C0519EDF617ull;

// The big picture's block (burstlimit_stages.cpp): where the numbers of the 7 animations are, and the Cell Game Ring's.
constexpr uint32_t kSelectGlobals = 0x8424D794;
constexpr uint32_t kGlobalsObject = 12;
constexpr uint32_t kGlobalsPreview = 24;
constexpr uint32_t kAnimations = 7;
constexpr uint32_t kBlockSlots[kAnimations] = {0, 10, 2, 12, 4, 14, 6};
constexpr uint32_t kFirstAnimation = 1036;
constexpr uint32_t kRingBack = 23, kRingTitle = 24, kRingLines = 25, kRingBase = 79, kRingShadow = 84;
// The base's place on the screen and the shadow's (the spires go with the base).
constexpr float kBaseX = 477, kBaseY = 403, kShadowX = 246, kShadowY = 370;

uint32_t g_copies = 0;       // guest: the copies
uint32_t g_copies_used = 0;
constexpr uint32_t kCopiesSize = 0x3000;
uint32_t g_table = 0;        // guest: the table's entry of the first of the 7
uint32_t g_game[kAnimations] = {};
uint32_t g_copy[kAnimations] = {};
bool g_ready = false;        // the copies are of the file in memory now
bool g_failed = false;
bool g_shown = false;        // the table points at them

rex::memory::Memory* Mem() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}
uint32_t R32(rex::memory::Memory* memory, uint32_t address) {
  return rex::memory::load_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(address));
}
void W32(rex::memory::Memory* memory, uint32_t address, uint32_t value) {
  rex::memory::store_and_swap<uint32_t>(memory->TranslateVirtual<uint8_t*>(address), value);
}
void WF(rex::memory::Memory* memory, uint32_t address, float value) {
  rex::memory::store_and_swap<float>(memory->TranslateVirtual<uint8_t*>(address), value);
}
void W16(rex::memory::Memory* memory, uint32_t address, uint16_t value) {
  rex::memory::store_and_swap<uint16_t>(memory->TranslateVirtual<uint8_t*>(address), value);
}

void Put32(std::vector<uint8_t>& out, uint32_t at, uint32_t value) {
  for (int i = 0; i < 4; ++i) out[at + i] = uint8_t(value >> (24 - 8 * i));
}

// A picture into the texture, 4x4 blocks of 16 bytes.
void PutPicture(std::vector<uint8_t>& file, uint32_t width, const std::vector<uint8_t>& picture, uint32_t x, uint32_t y,
                uint32_t w, uint32_t h) {
  for (uint32_t row = 0; row < h / 4; ++row) {
    std::memcpy(file.data() + kHeaderSize + ((y / 4 + row) * (width / 4) + x / 4) * 16, picture.data() + row * (w / 4) * 16,
                w / 4 * 16);
  }
}

bool ReadPicture(const std::filesystem::path& folder, const std::string& name, uint32_t w, uint32_t h,
                 std::vector<uint8_t>& out) {
  out.clear();
  if (name.empty()) return false;
  try {
    std::ifstream file(folder / std::filesystem::u8path(name), std::ios::binary);
    out.assign(std::istreambuf_iterator<char>(file), {});
  } catch (const std::system_error&) {
    out.clear();  // a name that isn't UTF-8
  }
  if (out.size() == w * h) return true;
  out.clear();
  REXLOG_WARN("Mod stage: {} isn't a {}x{} DXT5 picture ({} bytes)", name, w, h, w * h);
  return false;
}

bool ReadParts(const std::string& text, Part (&parts)[kParts]) {
  const char* at = text.c_str();
  for (uint32_t i = 0; i < kParts; ++i) {
    float v[6];
    for (float& value : v) {
      char* end = nullptr;
      value = std::strtof(at, &end);
      if (end == at) return *at == 0 && i > 0 && &value == v;  // fewer parts are fine, half a part isn't
      if (!std::isfinite(value)) return false;
      at = end;
    }
    const Rect r{v[0], v[1], v[2], v[3]};
    if (!(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= kSheet && r.y + r.h <= kSheet)) return false;
    parts[i] = {r, v[4], v[5]};
    while (*at == ' ' || *at == ';') ++at;
  }
  return *at == 0;
}

// --- The copies -------------------------------------------------------------------------------------------------
// A node of an animation, 32 bytes: +4 its first child, +8 the next one, +12 its parent, +16 its data. The data, 48
// bytes: +4 the movement, +8 the look, +24 a second stretch of time, +32 the rectangle around its place. The look, 32
// bytes: +4 how many textures it goes through, +20 the first: 32 bytes, +0 the texture, +16 the part of it in pixels.

uint32_t Copy(rex::memory::Memory* memory, uint32_t from, uint32_t size) {
  if (g_copies_used + size > kCopiesSize) return 0;
  const uint32_t to = g_copies + g_copies_used;
  g_copies_used += size;
  std::memcpy(memory->TranslateVirtual<uint8_t*>(to), memory->TranslateVirtual<uint8_t*>(from), size);
  return to;
}

void SetRect(rex::memory::Memory* memory, uint32_t at, float x0, float y0, float x1, float y1) {
  WF(memory, at, x0);
  WF(memory, at + 4, y0);
  WF(memory, at + 8, x1);
  WF(memory, at + 12, y1);
}

bool Retarget(rex::memory::Memory* memory, uint32_t data, uint32_t texture) {
  const uint32_t game = R32(memory, texture);
  if (game == kRingBack) {
    // Half a pixel in: its neighbor in the texture stays out of the edge.
    SetRect(memory, texture + 16, 0.5f, 0.5f, kBackW - 0.5f, kBackH - 0.5f);
  } else if (game == kRingTitle) {
    SetRect(memory, texture + 16, 0, kTextY, kTitleW, kTextY + kTitleH);
  } else if (game == kRingLines) {
    SetRect(memory, texture + 16, kLinesX, kTextY, kLinesX + 268, kTextY + 98);
  } else if (game >= kRingBase && game <= kRingShadow) {
    const Part& part = g_art.parts[game - kRingBase];
    const Rect& r = part.sheet;
    if (r.w > 0) {
      const float x = part.x - (game == kRingShadow ? kShadowX : kBaseX);
      const float y = part.y - (game == kRingShadow ? kShadowY : kBaseY);
      SetRect(memory, texture + 16, kBackW + r.x, r.y, kBackW + r.x + r.w, r.y + r.h);
      SetRect(memory, data + 32, x, y, x + r.w, y + r.h);
    } else {
      SetRect(memory, data + 32, 0, 0, 0, 0);
      SetRect(memory, texture + 16, 564, kTextY, 565, kTextY + 1);  // the empty gap between the word and the lines
    }
  } else {
    return false;
  }
  W32(memory, texture, kSpareTexture);
  return true;
}

// The copy of a node, of its children and of the ones after it (0: not as expected).
uint32_t CopyNode(rex::memory::Memory* memory, uint32_t from, uint32_t parent, int depth) {
  const uint32_t node = depth < 32 ? Copy(memory, from, 32) : 0;
  if (!node) return 0;
  if (parent) W32(memory, node + 12, parent);
  if (const uint32_t game_data = R32(memory, node + 16)) {
    if (R32(memory, game_data + 24)) return 0;
    if (const uint32_t game_look = R32(memory, game_data + 8); game_look && R32(memory, game_look + 20)) {
      if ((R32(memory, game_look + 4) >> 16) != 1) return 0;
      const uint32_t data = Copy(memory, game_data, 48);
      const uint32_t look = data ? Copy(memory, game_look, 32) : 0;
      const uint32_t texture = look ? Copy(memory, R32(memory, game_look + 20), 32) : 0;
      if (!texture || !Retarget(memory, data, texture)) return 0;
      W32(memory, look + 20, texture);
      W32(memory, data + 8, look);
      W32(memory, node + 16, data);
    }
  }
  if (const uint32_t child = R32(memory, from + 4)) {
    const uint32_t copy = CopyNode(memory, child, node, depth + 1);
    if (!copy) return 0;
    W32(memory, node + 4, copy);
  }
  if (const uint32_t next = R32(memory, from + 8)) {
    const uint32_t copy = CopyNode(memory, next, parent, depth + 1);
    if (!copy) return 0;
    W32(memory, node + 8, copy);
  }
  return node;
}

bool MakeCopies(rex::memory::Memory* memory) {
  // The animations of the file the screen uses, as sub_82260710 finds them.
  const uint32_t object = R32(memory, kSelectGlobals + kGlobalsObject);
  const uint32_t resources = object ? R32(memory, object + 20) : 0;
  const uint32_t file = resources ? R32(memory, resources + 48 + 16 * R32(memory, object + 4) + 164) : 0;
  const uint32_t table = file ? R32(memory, file + 20) : 0;
  if (!table) return false;
  if (!g_copies) g_copies = memory->SystemHeapAlloc(kCopiesSize);
  if (!g_copies) return false;
  g_copies_used = 0;
  g_table = table + (kFirstAnimation - 1000) * 4;
  for (uint32_t i = 0; i < kAnimations; ++i) {
    g_game[i] = R32(memory, g_table + 4 * i);
    g_copy[i] = g_game[i] ? CopyNode(memory, g_game[i], 0, 0) : 0;
    if (!g_copy[i]) return false;
  }
  return true;
}

void Show(rex::memory::Memory* memory, bool own) {
  if (own == g_shown) return;
  for (uint32_t i = 0; i < kAnimations; ++i) W32(memory, g_table + 4 * i, own ? g_copy[i] : g_game[i]);
  g_shown = own;
}

uint64_t Fnv1a64(const uint8_t* data, size_t size) {
  uint64_t hash = 0xCBF29CE484222325ull;
  for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 0x100000001B3ull;
  return hash;
}

}  // namespace

std::vector<std::string> BurstLimitModStageMenuFiles(const std::map<std::string, std::string>& values) {
  std::vector<std::string> out;
  for (const char* key : {"menu_back", "menu_title", "menu_welcome", "menu_mascot"}) {
    if (auto it = values.find(key); it != values.end()) out.push_back(it->second);
  }
  return out;
}

void BurstLimitModStageMenuSet(const std::filesystem::path& folder, const std::map<std::string, std::string>& values) {
  const auto get = [&values](const char* key) {
    auto it = values.find(key);
    return it != values.end() ? it->second : std::string();
  };
  Art art;
  std::vector<uint8_t> back, title, lines, mascot;
  if (ReadPicture(folder, get("menu_back"), kBackW, kBackH, back)) {
    ReadPicture(folder, get("menu_title"), kTitleW, kTitleH, title);
    ReadPicture(folder, get("menu_welcome"), kLinesW, kLinesH, lines);
    if (ReadPicture(folder, get("menu_mascot"), kSheet, kSheet, mascot) &&
        !ReadParts(get("menu_mascot_parts"), art.parts)) {
      REXLOG_WARN("Mod stage: menu_mascot_parts isn't \"u v w h x y; ...\" inside the {}x{} sheet: no figure", kSheet, kSheet);
      mascot.clear();
      for (Part& part : art.parts) part = {};
    }
    const bool figure = mascot.size() == kSheet * kSheet;
    const uint32_t width = figure ? kBackW + kSheet : kBackW, height = figure ? kSheet : kPlainHeight;
    const uint32_t size = width * height;
    art.file.assign(kHeaderSize + size, 0);  // all zero = transparent
    Put32(art.file, 0x00, kHeaderSize + size);
    Put32(art.file, 0x08, size);
    Put32(art.file, 0x0C, kHeaderSize << 16);
    Put32(art.file, 0x10, 0x00010002);  // 1 level, DXT5
    Put32(art.file, 0x14, width << 16 | height);
    std::memcpy(art.file.data() + 0x30, "eXt\0\0\0\0\x20\0\0\0\x10\0\0\0\0GIDX\0\0\0\x10", 24);
    Put32(art.file, 0x48, kSpareGidx);
    PutPicture(art.file, width, back, 0, 0, kBackW, kBackH);
    if (title.size() == kTitleW * kTitleH) PutPicture(art.file, width, title, 0, kTextY, kTitleW, kTitleH);
    if (lines.size() == kLinesW * kLinesH) PutPicture(art.file, width, lines, kLinesX, kTextY, kLinesW, kLinesH);
    if (figure) PutPicture(art.file, width, mascot, kBackW, 0, kSheet, kSheet);
    REXLOG_INFO("Mod stage: own art on the stage select ({}x{}{})", width, height, figure ? ", with a figure" : "");
  }
  std::lock_guard lock(g_mutex);
  g_art = std::move(art);
}

void BurstLimitModStageMenuClear() {
  std::lock_guard lock(g_mutex);
  g_art = {};
}

// From BurstLimitStagesInit: the screen is set up again, maybe with the file somewhere else.
void BurstLimitModStageMenuInit() {
  if (auto* memory = Mem(); memory && g_shown) {
    // Not taken down properly: the game's own animations again, if it's still that table.
    if (R32(memory, g_table) == g_copy[0]) Show(memory, false);
    g_shown = false;
  }
  g_ready = false;
  g_failed = false;
}

// From BurstLimitStagesPreviewPart, in sub_82260710 before it makes the 7 animations its block names (offline only).
void BurstLimitModStageMenuPick(bool mod_stage) {
  auto* memory = Mem();
  if (!memory) return;
  if (mod_stage && g_loaded.load() && !g_ready && !g_failed) {
    std::lock_guard lock(g_mutex);
    g_ready = MakeCopies(memory);
    g_failed = !g_ready;
    if (g_failed) REXLOG_WARN("Mod stage: the stage select's animations aren't as expected: its own art is left out");
  }
  const bool own = mod_stage && g_ready;
  const uint32_t block = own ? R32(memory, kSelectGlobals + kGlobalsPreview) : 0;
  if (block) {
    for (uint32_t i = 0; i < kAnimations; ++i) W16(memory, block + kBlockSlots[i], uint16_t(kFirstAnimation + i));
  }
  Show(memory, block != 0);
}

// The stage select's end: the table is the game's again before the file can go.
REX_EXTERN(__imp__sub_82261CD8);
extern "C" REX_FUNC(sub_82261CD8) {
  if (auto* memory = Mem(); memory && g_shown) Show(memory, false);
  g_ready = false;
  __imp__sub_82261CD8(ctx, base);
}

// Makes a texture of an NTXR file (r6 = the version, r7 = its header): the unused one gets the mod's art. The data is
// copied into the texture's own memory right away.
REX_EXTERN(__imp__sub_820F3F88);
extern "C" REX_FUNC(sub_820F3F88) {
  const uint8_t* header = base + ctx.r7.u32;
  if (ctx.r6.u32 == 1 && ctx.r7.u32 && rex::memory::load_and_swap<uint32_t>(header + 0x48) == kSpareGidx &&
      rex::memory::load_and_swap<uint32_t>(header + 0x08) == kSpareDataSize &&
      rex::memory::load_and_swap<uint32_t>(header + 0x14) == (1024u << 16 | 720u)) {
    std::unique_lock lock(g_mutex);
    auto* memory = Mem();
    if (memory && !g_art.file.empty() && Fnv1a64(header + kHeaderSize, kSpareDataSize) == kSpareOriginal) {
      if (const uint32_t art = memory->SystemHeapAlloc(uint32_t(g_art.file.size()))) {
        std::memcpy(base + art, g_art.file.data(), g_art.file.size());
        lock.unlock();
        const PPCRegister args[] = {ctx.r3, ctx.r4, ctx.r5, ctx.r6, ctx.r7, ctx.r8, ctx.r9};
        ctx.r7.u64 = art;
        __imp__sub_820F3F88(ctx, base);
        memory->SystemHeapFree(art);
        if (ctx.r3.s32 == 1) {
          if (!g_loaded.exchange(true)) REXLOG_INFO("Mod stage: its stage select art is in UISTS_TOP texture {}", kSpareTexture);
          return;
        }
        // No texture (no memory for it: ours is 5 times as big): the game's own, as if there were no art.
        REXLOG_WARN("Mod stage: no texture for the stage select art: left out");
        ctx.r3 = args[0], ctx.r4 = args[1], ctx.r5 = args[2], ctx.r6 = args[3];
        ctx.r7 = args[4], ctx.r8 = args[5], ctx.r9 = args[6];
      }
    }
    g_loaded = false;  // the noise stays
  }
  __imp__sub_820F3F88(ctx, base);
}
