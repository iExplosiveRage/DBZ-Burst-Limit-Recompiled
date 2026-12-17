// "Download HD Texture Pack" (burstlimit_texpack.cpp): the start screen's and the settings menu's
// way to fetch, check, extract and prepare a texture pack from texture_pack_url.
#pragma once

#include <functional>
#include <string>

// What the start screen and the settings menu show.
struct BurstLimitTexPackStatus {
  enum class State {
    kOff,          // no texture_pack_url, nothing running
    kAvailable,    // texture_pack_url set, the pack isn't there yet
    kInstalled,    // textures\replace has files, nothing running
    kChecking,     // reading the catalog / disk space
    kDownloading,
    kVerifying,
    kExtracting,
    kPreparing,    // the fast-loading copy (texture_pack_cache.h)
    kDone,         // installed in this session
    kError,
  } state = State::kOff;
  std::string text;      // one line: what is happening
  float fraction = -1;   // 0..1, or < 0 = unknown
  std::string error;
  std::string credit;       // the pack's author (texture_pack_credit or the catalog's)
  std::string credit_link;  // their page (texture_pack_credit_link), empty = none
  bool busy = false;     // a download / install is running
};

// texture_pack_url is set.
bool BurstLimitTexPackConfigured();
// Starts the download / install on a thread of its own (nothing when one is running or there's no
// URL). save_config saves burstlimit.toml (texture_replace_enabled is switched on at the end).
void BurstLimitTexPackStart(std::function<void()> save_config);
void BurstLimitTexPackCancel();
// Opens texture_pack_url in the browser (download it there and extract it by hand).
void BurstLimitTexPackOpenPage();
// Opens the pack author's page (texture_pack_credit_link) in the browser.
void BurstLimitTexPackOpenCreditLink();
// "HD Texture Pack by <credit> - <link without https://>", empty without a credit.
std::string BurstLimitTexPackCreditLine(const BurstLimitTexPackStatus& status);
// With the pack in the textures replace folder and on: starts making its fast-loading copy now.
void BurstLimitTexPackPrepareInstalled();
BurstLimitTexPackStatus BurstLimitTexPackGetStatus();
