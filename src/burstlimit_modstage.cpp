// An additional stage from a mod folder (offline only): mods\<Mod>\stage.toml describes it -
//   name = "Urban Area"      the name on the stage select
//   base = 8                 the game's ground stage it runs as (script, lights, sounds): an even id, 0-24
//   nux / amb / efc_nux / efc_nut = "PAC/CMN/BG/..."   its own files (new archive names); the rest is the base's
//   air_nux / air_amb / air_efc_nux / air_efc_nut      the same for its aerial version (optional: nux and amb at least)
//   picture = "picture.bin"  540x236 DXT5 as the NUT keeps it (127440 bytes)
//   textures = "textures"    a folder of larger pictures for its own textures, named like a texture pack's files
//                            (<hash16>.png): used on this stage's textures only, with or without a texture pack
//   music = "stage.aix"      its own music (burstlimit_modmusic.cpp); without it, the base stage's
//   menu_back / menu_title / menu_welcome / menu_mascot   the art around the card (burstlimit_modstage_menu.cpp)
// The stage select has it as stage 28 (kModStage), an id the game doesn't know. When the menus commit the battle
// settings (sub_82211F60, 252 bytes, +148 the stage) it becomes the base stage and is remembered here; the stage
// loader sub_8214C238 then gets a copy of the base's file table (sub_82149F78: r3+8 -> 10 names, of which it opens
// 5 Efc.nut, 6 Efc.NUX, 7 SE.csb, 8 .NUX, 9 .AMB) with the mod's names. The aerial version runs as
// the base's own one (base + 1: its lights, scroll speeds, enter function); both stay loaded, one per scene, so each
// has its own table. Stage transitions go base <-> base + 1 (the wasteland 12 <-> 13 after the stage is destroyed), and are off without aerial files
// (burstlimit_stagechange.cpp). Never while a game session is open.

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <rex/graphics/draw_overrides.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/session.h>
#include <rex/ppc/context.h>
#include <rex/ppc/function.h>
#include <rex/runtime.h>
#include <rex/ui/image_decode.h>

#include "burstlimit_modstage.h"
#include "burstlimit_modstage_menu.h"

namespace {

constexpr uint32_t kSettingsStage = 148;
constexpr uint32_t kNames = 10;
constexpr size_t kPictureSize = 0x1F1D0;
struct Key {
  const char* key;
  uint32_t index;
};
constexpr const char* kPrefix[2] = {"", "air_"};
constexpr Key kKeys[] = {{"efc_nut", 5}, {"efc_nux", 6}, {"nux", 8}, {"amb", 9}};

struct Stage {
  std::string name;
  uint32_t base = 0;
  std::map<uint32_t, std::string> files[2];  // ground, aerial
  std::vector<uint8_t> picture;
  std::filesystem::path textures;
  std::filesystem::path music;
};
std::mutex g_mutex;
Stage g_stage;
std::atomic<bool> g_present{false};
std::atomic<bool> g_chosen{false};
std::atomic<bool> g_air{false};     // it has an aerial version
std::atomic<uint32_t> g_base{0};
uint32_t g_table[2] = {0, 0};  // guest: the 10 names, then their text (128 bytes each); ground, aerial

rex::memory::Memory* Mem() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}

// The larger pictures, read in the background once the stage is chosen for the first time. They go to the texture cache
// as in-memory replacements under the hashes of the stage's own textures, so nothing else is touched. Until one is
// there (or without it) the texture in the NUX is shown. A key keeps its picture: read once per start. g_mutex held.
void LoadTextures(const std::filesystem::path& folder) {
  static std::filesystem::path loaded;
  static auto& job = *new std::future<void>;  // never freed: may still run while the program exits
  if (folder.empty() || folder == loaded) return;
  loaded = folder;
  job = std::async(std::launch::async, [folder] {
    uint32_t count = 0;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
      const std::string stem = entry.path().stem().string();
      if (entry.path().extension() != ".png" || stem.size() != 16 ||
          stem.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        continue;
      }
      std::ifstream file(entry.path(), std::ios::binary);
      const std::vector<uint8_t> bytes(std::istreambuf_iterator<char>(file), {});
      int width = 0, height = 0;
      std::vector<uint8_t> rgba = rex::ui::DecodeImageRGBA(bytes.data(), bytes.size(), width, height);
      if (rgba.empty() || width > 8192 || height > 8192) {
        REXLOG_WARN("Mod stage: {} can't be used as a texture", entry.path().filename().string());
        continue;
      }
      rex::graphics::SetTextureMemoryReplacement(std::strtoull(stem.c_str(), nullptr, 16), uint32_t(width),
                                                 uint32_t(height), std::move(rgba));
      ++count;
    }
    REXLOG_INFO("Mod stage: {} larger texture(s) ready", count);
  });
}

}  // namespace

std::vector<std::string> BurstLimitModStageFiles(const std::map<std::string, std::string>& values) {
  std::vector<std::string> out;
  for (const char* prefix : kPrefix) {
    for (const Key& key : kKeys) {
      if (auto it = values.find(prefix + std::string(key.key)); it != values.end() && !it->second.empty() && it->second.size() < 120)
        out.push_back(it->second);
    }
  }
  return out;
}

void BurstLimitModStageSet(const std::filesystem::path& folder, const std::map<std::string, std::string>& values) {
  Stage stage;
  const auto get = [&values](const std::string& key) {
    auto it = values.find(key);
    return it != values.end() ? it->second : std::string();
  };
  stage.name = get("name");
  const std::string base = get("base");
  uint32_t id = 0;
  for (char c : base) id = c >= '0' && c <= '9' && id < 100 ? id * 10 + uint32_t(c - '0') : 100;
  if (stage.name.empty() || base.empty() || id > 24 || id % 2) {
    REXLOG_WARN("Mod stage: {}: needs a name and an even base stage from 0 to 24", folder.filename().string());
    return;
  }
  stage.base = id;
  for (uint32_t air = 0; air < 2; ++air) {
    for (const Key& key : kKeys) {
      const std::string path = get(kPrefix[air] + std::string(key.key));
      if (!path.empty() && path.size() < 120) stage.files[air][key.index] = path;
    }
  }
  if (!stage.files[1].empty() && !(stage.files[1].count(8) && stage.files[1].count(9))) {
    REXLOG_WARN("Mod stage: {}: the aerial version needs air_nux and air_amb - left out", stage.name);
    stage.files[1].clear();
  }
  if (const std::string picture = get("picture"); !picture.empty()) {
    std::ifstream file(folder / picture, std::ios::binary);
    stage.picture.assign(std::istreambuf_iterator<char>(file), {});
    if (stage.picture.size() != kPictureSize) {
      REXLOG_WARN("Mod stage: {} isn't a {} byte picture", picture, kPictureSize);
      stage.picture.clear();
    }
  }
  if (const std::string textures = get("textures"); !textures.empty()) stage.textures = folder / textures;
  if (const std::string music = get("music"); !music.empty()) stage.music = folder / std::filesystem::u8path(music);
  std::lock_guard lock(g_mutex);
  if (g_present) {
    REXLOG_WARN("Mod stage: one stage at a time - {} left out ({} is in)", stage.name, g_stage.name);
    return;
  }
  REXLOG_INFO("Mod stage: {} (runs as stage {}, {} own files, {} for its aerial version)", stage.name, stage.base,
              stage.files[0].size(), stage.files[1].size());
  g_base = stage.base;
  g_air = !stage.files[1].empty();
  g_stage = std::move(stage);
  BurstLimitModStageMenuSet(folder, values);
  g_present = true;
}

void BurstLimitModStageClear() {
  std::lock_guard lock(g_mutex);
  g_stage = {};
  BurstLimitModStageMenuClear();
  g_present = false;
  g_air = false;
}

bool BurstLimitModStagePresent() { return g_present.load() && !rex::net::IsGameSessionOpen(); }
bool BurstLimitModStageActive() { return g_chosen.load() && BurstLimitModStagePresent(); }

bool BurstLimitModStageHasAir() { return g_air.load(); }
int32_t BurstLimitModStagePair(int32_t stage) {
  const int32_t ground = int32_t(g_base.load());
  if (stage < 0 || stage > 26) return -1;
  // Not the mod's stage: an ultimate destroyed it and the fight goes on on the game's own wasteland (12, its sky 13).
  // -1 here left the cinematic to the sky without a stage: a white screen from then on.
  if (stage != ground && stage != ground + 1) return (stage & 1) ? stage - 1 : stage < 26 ? stage + 1 : -1;
  if (!g_air.load()) return -1;
  return stage == ground ? ground + 1 : ground;
}

std::string BurstLimitModStageName() {
  std::lock_guard lock(g_mutex);
  return g_stage.name;
}

std::vector<uint8_t> BurstLimitModStagePicture() {
  std::lock_guard lock(g_mutex);
  return g_stage.picture;
}

bool BurstLimitModStageMusic(uint32_t& base_stage, std::filesystem::path& file) {
  if (!BurstLimitModStageActive()) return false;
  std::lock_guard lock(g_mutex);
  base_stage = g_stage.base;
  file = g_stage.music;
  return !file.empty();
}

// The menus' (and quick_fight's) commit of the battle settings: r3 = the 252 bytes.
REX_EXTERN(__imp__sub_82211F60);
extern "C" REX_FUNC(sub_82211F60) {
  uint8_t* stage = base + ctx.r3.u32 + kSettingsStage;
  bool chosen = false;
  if (*stage == kModStage) {
    std::lock_guard lock(g_mutex);
    chosen = BurstLimitModStagePresent();
    *stage = chosen ? uint8_t(g_stage.base) : 8;
    if (chosen) LoadTextures(g_stage.textures);
    REXLOG_INFO("Mod stage: {}", chosen ? "chosen: " + g_stage.name : "asked for, but no mod has one: Plains");
  }
  g_chosen = chosen;
  __imp__sub_82211F60(ctx, base);
}

// The stage loader's file record of stage r4 (r3 = where it goes, +8 the table of names).
REX_EXTERN(__imp__sub_82149F78);
extern "C" REX_FUNC(sub_82149F78) {
  const uint32_t out = ctx.r3.u32;
  const uint32_t stage = ctx.r4.u32;
  __imp__sub_82149F78(ctx, base);
  auto* memory = Mem();
  if (!memory || !BurstLimitModStageActive()) return;
  std::lock_guard lock(g_mutex);
  if (stage != g_stage.base && stage != g_stage.base + 1) return;
  const uint32_t air = stage - g_stage.base;
  const auto& files = g_stage.files[air];
  if (files.empty()) return;
  if (!g_table[air]) g_table[air] = memory->SystemHeapAlloc(kNames * 4 + kNames * 128);
  const uint32_t table = g_table[air];
  if (!table) return;
  const uint32_t names = rex::memory::load_and_swap<uint32_t>(base + out + 8);
  for (uint32_t i = 0; i < kNames; ++i) {
    uint32_t name = rex::memory::load_and_swap<uint32_t>(base + names + 4 * i);
    if (auto it = files.find(i); it != files.end()) {
      name = table + kNames * 4 + i * 128;
      std::memcpy(base + name, it->second.c_str(), it->second.size() + 1);
    }
    rex::memory::store_and_swap<uint32_t>(base + table + 4 * i, name);
  }
  rex::memory::store_and_swap<uint32_t>(base + out + 8, table);
  REXLOG_INFO("Mod stage: {} loads its own files in place of stage {}'s", g_stage.name, stage);
}
