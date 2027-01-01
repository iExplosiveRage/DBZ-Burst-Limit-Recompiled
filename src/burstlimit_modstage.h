// An additional stage from a mod folder's stage.toml (burstlimit_modstage.cpp).
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <rex/filesystem/file_overlay.h>

// Its id on the stage select and in quick_fight (the game's end at 26, RANDOM).
constexpr uint32_t kModStage = 28;

// The new archive names a stage.toml asks for.
std::vector<std::string> BurstLimitModStageFiles(const std::map<std::string, std::string>& values);
void BurstLimitModStageSet(const std::filesystem::path& folder, const std::map<std::string, std::string>& values);
void BurstLimitModStageClear();
bool BurstLimitModStagePresent();  // a mod has one, and no game session is open
bool BurstLimitModStageActive();   // ... and the fight is on it
bool BurstLimitModStageHasAir();   // the mod's stage has an aerial version
int32_t BurstLimitModStagePair(int32_t stage);  // the base stage <-> its aerial id (-1: neither, or no aerial version)
std::string BurstLimitModStageName();
std::vector<uint8_t> BurstLimitModStagePicture();  // empty: none
// The fight is on it and it has music of its own: its base stage and the file.
bool BurstLimitModStageMusic(uint32_t& base_stage, std::filesystem::path& file);
// burstlimit_modmusic.cpp: the game's BGM.AFS with that music in it while it plays (nullptr: can't open it).
std::shared_ptr<rex::filesystem::FileOverlay> BurstLimitModMusicArchive(const std::filesystem::path& bgm_afs);
