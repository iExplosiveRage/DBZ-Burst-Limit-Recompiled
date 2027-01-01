// A mod stage's breakable crates (the private Urban Area stage). They have no collision in the game, so fighters
// stood inside them. Now a crate a fighter touches goes to pieces: its planks fly off, bounce and are gone.
//
// The stage's NUX carries the crates as one polygon of loose planks (made by integ/crates.py of that stage): first
// one header triangle per plank, deep under the ground: (12345, -777, planks), (first triangle, -777, triangles),
// (crate, -777, 0). Only the positions of that polygon are written, in the copy of the vertices the GPU reads (the
// way burstlimit_dragon.cpp does), by the draw thread between two frames. No damage, no collision, nothing the
// fight's own state depends on; mod stages are offline only.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/ppc.h>
#include <rex/ppc/context.h>
#include <rex/ppc/function.h>

#include "burstlimit_crates.h"
#include "burstlimit_modstage.h"

REX_EXTERN(sub_821A6520);  // play a sound cue (fighter, bank, cue, 0)
REX_EXTERN(sub_821499A8);  // ground effects (player, kind, &position, 0)
REX_EXTERN(__imp__sub_82183498);

int32_t BurstLimitStageCurrent();

namespace {

constexpr uint32_t kStride = 28;
constexpr float kMagic = 12345.0f, kDeep = -777.0f;
constexpr uint32_t kPlayers = 0x84239C10, kBattle = 0x841B5130, kPhase = 0x841B5228;
constexpr uint32_t kDustBlast = 16;    // the dust thrown outward, in the ground's colour
constexpr uint32_t kCueRubble = 60;    // BATTLE_COMMON_SE: heavy pieces falling apart
constexpr float kReach = 3.5f;         // a fighter's half width
constexpr float kGravity = 0.085f;     // per tick
constexpr int kLife = 110, kShrink = 25;

struct V { float x = 0, y = 0, z = 0; };
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V Cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Plank {
  uint32_t first = 0, count = 0;  // vertices
  uint32_t crate = 0;
  V centre, at, speed, axis;
  float turn = 0, spin = 0, radius = 1;
};
struct Crate {
  V centre;
  float half = 0;
  int tick = -1;  // -1 whole, else ticks since it broke
};

std::mutex g_mutex;  // the address, the pending positions: the draw thread takes them
struct State {
  uint32_t address = 0;            // the polygon's vertices, guest
  std::vector<V> rest;             // every vertex as the file has it
  std::vector<uint8_t> tail;       // bytes 12..28 of some vertices: the check before writing
  std::vector<Plank> planks;
  std::vector<Crate> crates;
  std::vector<uint32_t> out;       // x, y, z per vertex, big endian
  bool dirty = false;
  uint32_t seed = 1;
  uint32_t arg = 0;                // guest: a position
} g;

float Random(float a, float b) {
  g.seed = g.seed * 1664525u + 1013904223u;
  return a + (b - a) * float(g.seed >> 8) / 16777216.0f;
}
float F(const uint8_t* p) { return rex::memory::load_and_swap<float>(p); }
uint32_t U32(rex::memory::Memory* m, uint32_t a) { return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a)); }
uint32_t Big(float v) { return std::byteswap(std::bit_cast<uint32_t>(v)); }

bool StillThere(rex::memory::Memory* m) {
  if (!g.address || g.tail.empty()) return false;
  const uint8_t* v = m->TranslateVirtual<uint8_t*>(g.address);
  for (size_t i = 0; i * 16 < g.tail.size(); ++i) {
    if (std::memcmp(v + i * 256 * kStride + 12, g.tail.data() + i * 16, 16)) return false;
  }
  return true;
}

void Put(uint32_t vertex, V p) {
  g.out[vertex * 3] = Big(p.x), g.out[vertex * 3 + 1] = Big(p.y), g.out[vertex * 3 + 2] = Big(p.z);
}

// All crates whole again (g_mutex held).
void Restore() {
  bool any = false;
  for (Crate& c : g.crates) {
    any |= c.tick >= 0;
    c.tick = -1;
  }
  if (!any) return;
  for (uint32_t i = 0; i < g.rest.size(); ++i) Put(i, g.rest[i]);
  g.dirty = true;
}

void Break(uint32_t index, V from) {
  Crate& c = g.crates[index];
  c.tick = 0;
  V push = c.centre - from;
  push.y = 0;
  const float d = std::sqrt(Dot(push, push));
  push = d > 0.5f ? push * (1.0f / d) : V{1, 0, 0};
  for (Plank& p : g.planks) {
    if (p.crate != index) continue;
    V out = p.centre - c.centre;
    out = out * (1.0f / std::max(std::sqrt(Dot(out, out)), 0.5f));
    p.at = p.centre;
    p.speed = push * Random(0.15f, 0.75f) + out * Random(0.25f, 0.7f) +
              V{Random(-0.2f, 0.2f), Random(0.5f, 1.5f), Random(-0.2f, 0.2f)};
    V axis{Random(-1, 1), Random(-1, 1), Random(-1, 1)};
    p.axis = axis * (1.0f / std::max(std::sqrt(Dot(axis, axis)), 0.1f));
    p.turn = 0;
    p.spin = Random(0.08f, 0.3f) * (Random(0, 1) < 0.5f ? -1.0f : 1.0f);
  }
}

void Move(Plank& p, int tick) {
  const float size = std::clamp(float(kLife - tick) / kShrink, 0.0f, 1.0f);
  p.speed.y -= kGravity;
  p.at = p.at + p.speed;
  p.turn += p.spin;
  if (p.at.y < 0.6f && p.speed.y < 0) {  // the ground: a weak bounce, then it slides to rest
    p.at.y = 0.6f;
    p.speed = {p.speed.x * 0.55f, p.speed.y < -0.3f ? p.speed.y * -0.32f : 0.0f, p.speed.z * 0.55f};
    p.spin *= 0.45f;
  }
  const float s = std::sin(p.turn), k = std::cos(p.turn);
  for (uint32_t i = p.first; i < p.first + p.count; ++i) {
    const V v = g.rest[i] - p.centre;
    Put(i, p.at + (v * k + Cross(p.axis, v) * s + p.axis * (Dot(p.axis, v) * (1 - k))) * size);
  }
}

}  // namespace

// A model's buffers are made (burstlimit_dragon.cpp's hook at 0x820FB340): data = the file's NDXR, vertices = the
// guest address of the copy the GPU reads.
void BurstLimitCratesModelMade(const uint8_t* d, uint32_t vertices) {
  if (!vertices || !BurstLimitModStagePresent()) return;
  const auto word = [&](uint32_t o) { return rex::memory::load_and_swap<uint32_t>(d + o); };
  const auto half = [&](uint32_t o) { return uint32_t(rex::memory::load_and_swap<uint16_t>(d + o)); };
  if (word(0) != 0x4E445852 || half(0xA) != 1) return;
  const uint32_t base = 0x30 + word(0x10) + word(0x14), size = word(0x18), polygons = half(0x5A);
  for (uint32_t i = 0; i < polygons; ++i) {
    const uint32_t p = 0x60 + i * 0x30, at = word(p + 4), count = half(p + 12);
    if (count < 6 || uint64_t(at) + uint64_t(count) * kStride > size) continue;
    const uint8_t* v = d + base + at;
    if (F(v) != kMagic || F(v + 4) != kDeep) continue;
    const uint32_t planks = uint32_t(F(v + 8));
    if (!planks || planks * 3 >= count) return;
    std::lock_guard lock(g_mutex);
    g.address = vertices + at;
    g.dirty = false;
    g.rest.resize(count);
    g.out.assign(size_t(count) * 3, 0);
    g.tail.clear();
    for (uint32_t k = 0; k < count; ++k) {
      const uint8_t* q = v + k * kStride;
      g.rest[k] = {F(q), F(q + 4), F(q + 8)};
      Put(k, g.rest[k]);
      if (k % 256 == 0) g.tail.insert(g.tail.end(), q + 12, q + 28);
    }
    g.planks.assign(planks, {});
    g.crates.clear();
    for (uint32_t k = 0; k < planks; ++k) {
      Plank& o = g.planks[k];
      o.first = planks * 3 + uint32_t(g.rest[k * 3 + 1].x) * 3;
      o.count = uint32_t(g.rest[k * 3 + 1].z) * 3;
      o.crate = uint32_t(g.rest[k * 3 + 2].x);
      if (!o.count || o.first + o.count > count || o.crate > 255) {
        REXLOG_WARN("Crates: the stage's crate polygon can't be read");
        g.address = 0;
        return;
      }
      for (uint32_t n = 0; n < o.count; ++n) o.centre = o.centre + g.rest[o.first + n] * (1.0f / float(o.count));
      if (g.crates.size() <= o.crate) g.crates.resize(o.crate + 1);
    }
    std::vector<V> low(g.crates.size(), {1e9f, 1e9f, 1e9f}), high(g.crates.size(), {-1e9f, -1e9f, -1e9f});
    for (const Plank& o : g.planks) {
      V &l = low[o.crate], &h = high[o.crate];
      for (uint32_t n = o.first; n < o.first + o.count; ++n) {
        const V q = g.rest[n];
        l = {std::min(l.x, q.x), std::min(l.y, q.y), std::min(l.z, q.z)};
        h = {std::max(h.x, q.x), std::max(h.y, q.y), std::max(h.z, q.z)};
      }
    }
    for (size_t c = 0; c < g.crates.size(); ++c) {
      g.crates[c].centre = (low[c] + high[c]) * 0.5f;
      g.crates[c].half = (high[c].x - low[c].x + high[c].z - low[c].z) * 0.25f * 0.9f;
    }
    REXLOG_INFO("Crates: {} breakable, {} planks, vertices at {:08X}", g.crates.size(), planks, g.address);
    return;
  }
}

// Once per game tick, on the game thread (burstlimit_camera.cpp).
void BurstLimitCratesTick(rex::memory::Memory* m) {
  if (!g.address || !BurstLimitModStageActive() || (BurstLimitStageCurrent() & 1)) return;
  const uint32_t battle = U32(m, kBattle);
  if (!battle || (U32(m, battle + 260) & 1)) return;  // paused
  const uint32_t phase = U32(m, kPhase);
  struct Hit { uint32_t fighter, side; V at; };
  std::vector<Hit> hits;
  {
    std::lock_guard lock(g_mutex);
    if (!StillThere(m)) {
      g.address = 0;
      return;
    }
    for (uint32_t side = 0; side < 2 && phase == 2; ++side) {
      const uint32_t object = U32(m, kPlayers + side * 4), fighter = object ? U32(m, object) : 0;
      if (!fighter) continue;
      const uint8_t* f = m->TranslateVirtual<uint8_t*>(fighter + 0x90);
      const V at{F(f), F(f + 4), F(f + 8)};
      if (!(at.y > -5.0f && at.y < 13.0f)) continue;
      for (uint32_t c = 0; c < g.crates.size(); ++c) {
        Crate& crate = g.crates[c];
        const float dx = at.x - crate.centre.x, dz = at.z - crate.centre.z, reach = crate.half + kReach;
        if (crate.tick >= 0 || dx * dx + dz * dz > reach * reach) continue;
        Break(c, at);
        hits.push_back({fighter, side, crate.centre});
      }
    }
    for (uint32_t c = 0; c < g.crates.size(); ++c) {
      Crate& crate = g.crates[c];
      if (crate.tick < 0 || crate.tick > kLife) continue;
      ++crate.tick;
      for (Plank& p : g.planks) {
        if (p.crate == c) Move(p, crate.tick);
      }
      g.dirty = true;
    }
  }
  if (hits.empty()) return;
  if (!g.arg) g.arg = m->SystemHeapAlloc(16);
  for (const Hit& h : hits) {
    REXLOG_INFO("Crates: broken at {:.0f}, {:.0f} by player {}", h.at.x, h.at.z, h.side + 1);
    if (!g.arg) continue;
    uint8_t* p = m->TranslateVirtual<uint8_t*>(g.arg);
    rex::memory::store_and_swap<float>(p, h.at.x);
    rex::memory::store_and_swap<float>(p + 4, 0.0f);
    rex::memory::store_and_swap<float>(p + 8, h.at.z);
    rex::memory::store_and_swap<float>(p + 12, 1.0f);
    rex::ppc::GuestToHostFunction<void>(sub_821499A8, h.side, kDustBlast, g.arg, uint32_t(0));
    rex::ppc::GuestToHostFunction<void>(sub_821A6520, h.fighter, uint32_t(1), kCueRubble, uint32_t(0));
  }
}

// The draw thread, before a frame's draws (burstlimit_dragon.cpp's hook at 0x820EA240).
void BurstLimitCratesDraw(rex::memory::Memory* m) {
  std::lock_guard lock(g_mutex);
  if (!g.dirty || !m) return;
  g.dirty = false;
  if (!StillThere(m)) return;
  uint8_t* out = m->TranslateVirtual<uint8_t*>(g.address);
  const size_t first = g.planks.size() * 3;
  for (size_t i = first; i < g.rest.size(); ++i) std::memcpy(out + i * kStride, g.out.data() + i * 3, 12);
}

// A round starts, or the Training reset: the crates stand again.
extern "C" REX_FUNC(sub_82183498) {
  {
    std::lock_guard lock(g_mutex);
    if (g.address) Restore();
  }
  __imp__sub_82183498(ctx, base);
}
