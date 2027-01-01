#pragma once

// Controller buttons in a fight: the settings and what they do
// (burstlimit_buttonmap.cpp), and their screen (burstlimit_buttonscreen.cpp).

#include <cstddef>
#include <cstdint>
#include <string>

namespace rex::memory {
class Memory;
}
namespace rex::ui {
struct QuickMenuSection;
}

// By place on the controller (Xbox names).
enum BurstLimitMapButton : size_t {
  kMapA, kMapB, kMapX, kMapY, kMapLB, kMapRB, kMapLT, kMapRT, kMapL3, kMapR3,
  kMapButtonCount
};

struct BurstLimitMapped {
  size_t action = 0;       // BurstLimitMapActionText
  bool changed = false;    // not the game's own any more
  bool nothing = false;
  bool off = false;        // Ki charge, while its setting is off
};

size_t BurstLimitMapActionCount();
const char* BurstLimitMapActionText(size_t index);
// What a button does now (player 0 or 1).
BurstLimitMapped BurstLimitMapGet(int player, BurstLimitMapButton button);
// Changes and saves it.
void BurstLimitMapSet(int player, BurstLimitMapButton button, size_t action);
void BurstLimitMapReset(int player);
// The fight actions on no button, "" = none.
std::string BurstLimitMapMissing(int player);

// Opens the button screen (any thread).
void BurstLimitOpenButtonScreen(const char* from);

void BurstLimitButtonMapMenu(rex::ui::QuickMenuSection& section);
void BurstLimitButtonMapInput(rex::memory::Memory* memory, uint32_t input);
bool BurstLimitButtonMapKiCharge(rex::memory::Memory* memory, uint32_t input, uint32_t buttons);
