// A mod stage's breakable crates (burstlimit_crates.cpp).
#pragma once

#include <cstdint>

#include <rex/memory.h>

void BurstLimitCratesModelMade(const uint8_t* ndxr, uint32_t vertices);
void BurstLimitCratesTick(rex::memory::Memory* memory);
void BurstLimitCratesDraw(rex::memory::Memory* memory);
