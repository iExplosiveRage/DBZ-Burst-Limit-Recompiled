// A mod stage's own art on the stage select (burstlimit_modstage_menu.cpp).
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

// The files a stage.toml names for it (not game files).
std::vector<std::string> BurstLimitModStageMenuFiles(const std::map<std::string, std::string>& values);
void BurstLimitModStageMenuSet(const std::filesystem::path& folder, const std::map<std::string, std::string>& values);
void BurstLimitModStageMenuClear();
void BurstLimitModStageMenuInit();                // the stage select is set up
void BurstLimitModStageMenuPick(bool mod_stage);  // the art of the stage under the cursor is picked
