// Goku's Dragon Fist dragon, alive (goku_dragon_live, only with the Super
// Saiyan 4 mod): the effect draws one model whose vertices are posed again
// every tick along a moving centre line (burstlimit_dragon_pose.h), instead of
// rigid models in two or three fixed shapes.
//
// The model is ARST_GOK.NUX [14] "DGN12_LIVE": the straight bind pose. The
// place of a vertex's normal holds what posing needs (its material has no
// lighting): x = the body section it hangs on (z of the section - z of the
// vertex), y = jaw weight, z = layer (0 body, 1 cut-outs, 2 halo, 3 outline).
// The effect is BSP_GOK #AME [60], spawned by #ASE id 74 (the frame the fist
// bursts) at a fixed origin with yaw 0, so vertex = world - origin.
//
// The game copies a model's vertices to memory the GPU reads (sub_820FB200);
// that address is noted there and checked before each write. The pose is made
// on the game thread and written by the draw thread between two frames.
// Positions only: damage, hits, timing, camera and input are the game's own.
// Not in online fights (they keep the fixed models, which are the game's own
// deterministic effects).

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/session.h>
#include <rex/ppc.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>

#include "burstlimit_crates.h"
#include "burstlimit_dragon.h"
#include "burstlimit_dragon_pose.h"

REXCVAR_DEFINE_BOOL(goku_dragon_live, true, "Patches",
                    "Goku's Dragon Fist (Super Saiyan 4 mod): the dragon moves as one living body - out of "
                    "the fist, round the opponent, biting and squeezing with the hits. false = fixed shapes. "
                    "Offline fights only.");
REXCVAR_DEFINE_STRING(goku_dragon_tune, "", "Debug",
                      "Goku's living dragon: \"name=value name=value\" replaces numbers of its performance "
                      "(burstlimit_dragon_pose.h), read when the dragon appears.");

namespace {

using dragon_pose::V3;

constexpr char kMeshName[] = "DGN12_LIVE";
constexpr uint32_t kStride = 28;
constexpr uint32_t kGroundLock = 0x5A1, kAirLock = 0x7A1;
constexpr float kStageHidden = 76.0f;      // frame of the record from which the stage is not drawn
constexpr float kStrikes = 198.0f;         // ... and in which the hits on the victim have begun
constexpr float kAirCut = 183.0f;          // ... and about which the air version cuts from Goku to the victim

struct Vertex {
  V3 p;
  float zref, jaw;
  int layer;
};

struct State {
  // One entry per loaded copy of the model: where its vertices are.
  std::array<uint32_t, 4> loaded{};
  size_t next = 0;
  std::vector<Vertex> bind;
  std::vector<uint8_t> tail;       // bytes 12..28 of every 512th vertex: the check before writing
  bool active = false;
  uint32_t address = 0, own = 0, other = 0;
  uint32_t life = 0;
  int hits = 0;
  V3 origin;
  dragon_pose::Input input;
  dragon_pose::Params params;
  dragon_pose::Pose pose;
  std::mutex mutex;                // loaded, tail, stage*: the draw thread takes the finished pose
  std::vector<uint32_t> stage;     // x, y, z per vertex, big endian
  uint32_t stage_address = 0;      // 0 = taken
  double ms = 0.0, max_ms = 0.0;
  int frames = 0;
};
State g;

uint32_t U32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a));
}
uint32_t U16(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint16_t>(m->TranslateVirtual<uint8_t*>(a));
}
V3 Vec(rex::memory::Memory* m, uint32_t a) {
  const uint8_t* p = m->TranslateVirtual<uint8_t*>(a);
  return {rex::memory::load_and_swap<float>(p), rex::memory::load_and_swap<float>(p + 4),
          rex::memory::load_and_swap<float>(p + 8)};
}
rex::memory::Memory* Guest() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}

float Half(const uint8_t* p) {
  const uint32_t h = rex::memory::load_and_swap<uint16_t>(p);
  const uint32_t e = (h >> 10) & 31, f = h & 1023;
  float v = e ? std::ldexp(1.0f + float(f) / 1024.0f, int(e) - 15) : std::ldexp(float(f), -24);
  return h & 0x8000 ? -v : v;
}

// Do the vertices at `address` still belong to the dragon (not to whatever
// was loaded there later)? Everything but the positions is never written.
bool StillThere(rex::memory::Memory* m, uint32_t address) {
  if (!address || g.tail.empty()) return false;
  const uint8_t* v = m->TranslateVirtual<uint8_t*>(address);
  for (size_t i = 0; i * 16 < g.tail.size(); ++i) {
    if (std::memcmp(v + i * 512 * kStride + 12, g.tail.data() + i * 16, 16)) return false;
  }
  return true;
}

// The finished pose, for the draw thread's next frame (BurstLimitDragonDraw).
void StagePose() {
  std::lock_guard<std::mutex> lock(g.mutex);
  g.stage.resize(g.bind.size() * 3);
  uint32_t* out = g.stage.data();
  const auto& pose = g.pose;
  for (const Vertex& v : g.bind) {
    V3 p;
    if (pose.visible && (v.layer != 1 || pose.cut_outs) && (v.layer != 2 || pose.halo)) {
      p = dragon_pose::Place(pose, v.p, v.zref, v.jaw) - g.origin;
    }
    *out++ = std::byteswap(std::bit_cast<uint32_t>(p.x));
    *out++ = std::byteswap(std::bit_cast<uint32_t>(p.y));
    *out++ = std::byteswap(std::bit_cast<uint32_t>(p.z));
  }
  g.stage_address = g.address;
}

void ReadTune() {
  g.params = dragon_pose::Params();
  std::istringstream text(REXCVAR_GET(goku_dragon_tune));
  std::string item;
  while (text >> item) {
    const size_t eq = item.find('=');
    if (eq == std::string::npos || !g.params.Set(item.substr(0, eq).c_str(), std::strtof(item.c_str() + eq + 1, nullptr))) {
      REXLOG_WARN("goku_dragon_tune: \"{}\" is not a known number", item);
    }
  }
}

void ReadScene(rex::memory::Memory* m) {
  auto& in = g.input;
  in.fist = Vec(m, g.own + 432);
  in.goku = Vec(m, g.own + 256);
  in.victim = Vec(m, g.other + 256) + V3{0, 2, 0};
  in.eye = Vec(m, 0x841B2D70);
  in.target = Vec(m, 0x841B2D80);
  BurstLimitDragonCamera(m, &in.eye.x, &in.target.x);
  if (in.tick <= 11.0f) {
    in.eye1 = in.eye;
    in.target1 = in.target;
  }
}

}  // namespace

// Mid-asm hook at 0x820FB340 in sub_820FB200 (a model's buffers are made; the
// vertices were just copied to the memory the GPU reads): r31 = the file's
// NDXR data, r28 = the model (+136 = its vertices).
void BurstLimitDragonModelMade(PPCRegister& r28, PPCRegister& r31) {
  auto* m = Guest();
  if (!m || !r31.u32) return;
  const uint8_t* d = m->TranslateVirtual<uint8_t*>(r31.u32);
  BurstLimitCratesModelMade(d, U32(m, r28.u32 + 136));
  auto word = [&](uint32_t o) { return rex::memory::load_and_swap<uint32_t>(d + o); };
  auto half = [&](uint32_t o) { return uint32_t(rex::memory::load_and_swap<uint16_t>(d + o)); };
  if (word(0) != 0x4E445852 || half(0xA) != 1) return;
  const uint32_t vertices = 0x30 + word(0x10) + word(0x14);
  const uint32_t names = vertices + word(0x18) + word(0x1C);
  if (names + sizeof(kMeshName) > word(4) + 0x40 || std::memcmp(d + names + word(0x50), kMeshName, sizeof(kMeshName))) return;
  uint32_t count = 0;
  const uint32_t polygons = half(0x5A);
  for (uint32_t i = 0; i < polygons; ++i) {
    const uint32_t p = 0x60 + i * 0x30;
    if (word(p + 4) != count * kStride) return;      // one packed run of 28-byte vertices
    count += half(p + 12);
  }
  if (!count || count * kStride > word(0x18)) return;
  const uint32_t address = U32(m, r28.u32 + 136);
  std::lock_guard<std::mutex> lock(g.mutex);
  g.active = false;
  g.stage_address = 0;
  g.bind.resize(count);
  g.tail.clear();
  const uint8_t* v = d + vertices;
  for (uint32_t i = 0; i < count; ++i, v += kStride) {
    Vertex& o = g.bind[i];
    o.p = {rex::memory::load_and_swap<float>(v), rex::memory::load_and_swap<float>(v + 4),
           rex::memory::load_and_swap<float>(v + 8)};
    o.zref = o.p.z + Half(v + 12);
    o.jaw = Half(v + 14);
    o.layer = int(Half(v + 16) + 0.5f);
    if (i % 512 == 0) g.tail.insert(g.tail.end(), v + 12, v + 28);
  }
  if (std::find(g.loaded.begin(), g.loaded.end(), address) == g.loaded.end()) {
    g.loaded[g.next] = address;
    g.next = (g.next + 1) % g.loaded.size();
  }
  REXLOG_INFO("Goku's dragon: living model at {:08X}, {} vertices", address, count);
}

DragonSpawn BurstLimitDragonSpawn(rex::memory::Memory* m, uint32_t id, uint32_t own, uint32_t other, float origin[3]) {
  if (g.active && g.own == own) {
    return DragonSpawn::kHidden;                     // its other records: the fixed models
  }
  if (id != 74 || !REXCVAR_GET(goku_dragon_live) || rex::net::IsGameSessionOpen()) {
    return DragonSpawn::kFixed;
  }
  g.address = 0;
  for (uint32_t address : g.loaded) {
    if (StillThere(m, address)) g.address = address;
  }
  if (!g.address) return DragonSpawn::kFixed;
  ReadTune();
  g.active = true;
  g.own = own;
  g.other = other;
  g.life = U16(m, other + 1240);
  g.hits = 0;
  g.ms = g.max_ms = 0.0;
  g.frames = 0;
  g.input = {};
  ReadScene(m);
  g.origin = g.input.victim;
  origin[0] = g.origin.x, origin[1] = g.origin.y, origin[2] = g.origin.z;
  g.pose.visible = false;
  StagePose();
  return DragonSpawn::kLive;
}

void BurstLimitDragonCamera(rex::memory::Memory* m, float eye[3], float target[3]) {
  if (!REXCVAR_GET(goku_dragon_live) || rex::net::IsGameSessionOpen()) return;
  bool on = false, air = false;
  float clock = 0.0f;
  uint32_t victim = 0, own = 0;
  for (uint32_t side = 0; side < 2 && !on; ++side) {
    const uint32_t object = U32(m, 0x84239C10 + side * 4);
    const uint32_t fighter = object ? U32(m, object) : 0;
    if (!fighter) continue;
    const uint32_t action = U32(m, fighter + 1872);
    if ((action != kAirLock && action != kGroundLock) || !BurstLimitIsGoku(m, fighter)) continue;
    const uint32_t other = U32(m, 0x84239C10 + (side ^ 1) * 4);
    victim = other ? U32(m, other) : 0;
    clock = std::bit_cast<float>(U32(m, fighter + 1908));
    on = clock >= kStageHidden && clock < g.params.c_end;
    air = action == kAirLock;
    own = fighter;
  }
  if (!on) return;
  V3 t{target[0], target[1], target[2]};
  V3 back = V3{eye[0], eye[1], eye[2]} - t;
  const float away = dragon_pose::Length(back);
  if (!(away > 1.0f)) return;
  back = back * (1.0f / away);
  // At the end the camera swings off the victim: keep him in the picture. In
  // the air it already misses him right after the cut to him.
  bool follow = victim && clock >= kStrikes;
  if (victim && !follow && air && clock >= kAirCut) {
    follow = dragon_pose::Length(Vec(m, victim + 256) - t) < dragon_pose::Length(Vec(m, own + 256) - t);
  }
  if (follow) {
    V3 off = Vec(m, victim + 256) - t;
    off = off - back * dragon_pose::Dot(off, back);
    const float side = dragon_pose::Length(off);
    if (side > g.params.air_pan) t = t + off * (1.0f - g.params.air_pan / side);
  }
  const V3 p = t + back * std::max(away, g.params.air_far);
  eye[0] = p.x, eye[1] = p.y, eye[2] = p.z;
  target[0] = t.x, target[1] = t.y, target[2] = t.z;
}

// Mid-asm hook at 0x820EA240 in sub_820EA188 (the draw thread, before a
// frame's draws): all layers of the dragon change between two frames, never
// inside one.
void BurstLimitDragonDraw() {
  BurstLimitCratesDraw(Guest());
  std::lock_guard<std::mutex> lock(g.mutex);
  if (!g.stage_address) return;
  const uint32_t address = g.stage_address;
  g.stage_address = 0;
  auto* m = Guest();
  if (!m || g.stage.size() != g.bind.size() * 3 || !StillThere(m, address)) return;
  uint8_t* out = m->TranslateVirtual<uint8_t*>(address);
  for (size_t i = 0; i < g.stage.size(); i += 3, out += kStride) {
    std::memcpy(out, g.stage.data() + i, 12);
  }
}

// Mid-asm hook at 0x821A9DA8 in sub_821A9CC8 (a fighter's animation, once per
// tick): r31 = the fighter.
void BurstLimitDragonTick(PPCRegister& r31) {
  if (!g.active || r31.u32 != g.own) return;
  auto* m = Guest();
  if (!m || !StillThere(m, g.address)) {
    g.active = false;
    return;
  }
  const uint32_t action = U32(m, g.own + 1872);
  auto& in = g.input;
  in.tick += 1.0f;
  const float clock = std::bit_cast<float>(U32(m, g.own + 1908));
  if ((action != kGroundLock && action != kAirLock) || in.tick >= g.params.t_end || clock >= g.params.c_end ||
      rex::net::IsGameSessionOpen()) {
    g.active = false;
    g.pose.visible = false;
    StagePose();
    REXLOG_INFO("Goku's dragon: gone at tick {:.0f}, frame {:.0f} (action {:04X}), {} hits, {:.2f} ms per tick (most {:.2f})", in.tick,
                clock, action, g.hits, g.ms / std::max(g.frames, 1), g.max_ms);
    return;
  }
  const uint32_t life = U16(m, g.other + 1240);
  if (life < g.life) {
    if (g.hits++ == 0) {
      in.hit_shift = std::clamp(in.tick - g.params.first_hit, -8.0f, 8.0f);
      REXLOG_INFO("Goku's dragon: first hit at tick {:.0f}", in.tick);
    }
  }
  g.life = life;
  ReadScene(m);
  const auto start = std::chrono::steady_clock::now();
  dragon_pose::BuildPose(in, g.params, g.pose);
  if (clock >= g.params.c_cut) g.pose.cut_outs = false;
  StagePose();
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  g.ms += ms;
  g.max_ms = std::max(g.max_ms, ms);
  ++g.frames;
}
