// Goku's living Dragon Fist dragon (burstlimit_dragon.cpp), for the spawn
// hooks in burstlimit_forms.cpp.
#pragma once

#include <cstdint>

#include <rex/memory.h>

enum class DragonSpawn {
  kFixed,   // the fixed models, as the files say
  kLive,    // this spawn draws the living model: #AME [60], yaw 0, at `origin`
  kHidden,  // the living dragon is out: this one must not be seen
};

DragonSpawn BurstLimitDragonSpawn(rex::memory::Memory* memory, uint32_t id, uint32_t own, uint32_t other,
                                  float origin[3]);

// Is this fighter Goku? (burstlimit_forms.cpp)
bool BurstLimitIsGoku(rex::memory::Memory* memory, uint32_t fighter);

// In the air and near a wall the camera stands half as far away, so Goku,
// the dragon and the victim do not fit in the picture. While the stage is
// hidden (nothing to bump into) it steps back along its own line of sight
// and follows the victim.
void BurstLimitDragonCamera(rex::memory::Memory* memory, float eye[3], float target[3]);
