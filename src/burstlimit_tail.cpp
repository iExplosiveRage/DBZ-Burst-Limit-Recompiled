// The Super Saiyan 4 mod's tail and hair get a motion of their own: the tail
// follows its keyed clips with a delay, sways while a clip stands still and
// stays above the ground (burstlimit_tail_pose.h); the hair springs feel a
// slow breeze. Looks only: written after the game has computed a fighter's
// joints, nothing of it goes back into the fight. Not in online fights.

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/session.h>
#include <rex/ppc.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>

#include "burstlimit_tail_pose.h"

REXCVAR_DEFINE_DOUBLE(goku_tail_motion, 1.0, "Patches",
                      "Super Saiyan 4 tail (mod): how much it trails and sways on top of its animation, 0..1; "
                      "below 0 = the animation only, also through the ground. Offline fights only.")
    .range(-1.0, 1.0);
REXCVAR_DEFINE_DOUBLE(goku_hair_breeze, 1.0, "Patches",
                      "Super Saiyan 4 hair (mod): strength of the slow breeze in it, 0 = off. Offline fights only.")
    .range(0.0, 4.0);

namespace {

constexpr char kFirstJoint[] = "XGOK_T_TAIL1";
constexpr uint32_t kFighterPose = 1184;   // ... its skeleton
constexpr uint32_t kPoseFile = 4;         // the #AMO: +16 joints, +28 -> names of 32 bytes
constexpr uint32_t kPoseWorld = 1036;     // 64 bytes per joint
constexpr uint32_t kPoseCount = 1060;

struct Tail {
  uint32_t fighter = 0, pose = 0, file = 0;
  int first = -1;                         // joint number of T_TAIL1, -1 = none
  tail_pose::State state;
};
std::array<Tail, 4> g_tails;
size_t g_next = 0;
float g_ticks = 0.0f;                     // both fighters count half a tick each
bool g_said_hair = false;

uint32_t U32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a));
}
float F32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<float>(m->TranslateVirtual<uint8_t*>(a));
}
void PutF32(rex::memory::Memory* m, uint32_t a, float v) {
  rex::memory::store_and_swap<float>(m->TranslateVirtual<uint8_t*>(a), v);
}
rex::memory::Memory* Guest() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}

bool Named(rex::memory::Memory* m, uint32_t names, int joint, const char* name) {
  return !std::strncmp(m->TranslateVirtual<const char*>(names + uint32_t(joint) * 32), name, 32);
}

}  // namespace

// Mid-asm hook at 0x821AA1B0 in sub_821A9CC8 (a fighter's animation, once per
// tick; his joints' world matrices were just made): r31 = the fighter, r30 =
// his skeleton.
void BurstLimitTailTick(PPCRegister& r30, PPCRegister& r31) {
  g_ticks += 0.5f;
  const float feel = float(REXCVAR_GET(goku_tail_motion));
  auto* m = Guest();
  if (!m || !r30.u32 || !r31.u32 || feel < 0.0f || rex::net::IsGameSessionOpen()) return;
  const uint32_t pose = r30.u32, file = U32(m, pose + kPoseFile), world = U32(m, pose + kPoseWorld);
  const int count = int(U32(m, pose + kPoseCount));
  if (!file || !world || count <= tail_pose::kParts || count > 512) return;
  const uint32_t names = U32(m, file + 28);
  if (!names) return;
  Tail* tail = nullptr;
  for (Tail& t : g_tails) {
    if (t.fighter == r31.u32) tail = &t;
  }
  if (!tail) {
    tail = &g_tails[g_next];
    g_next = (g_next + 1) % g_tails.size();
    *tail = Tail();
    tail->fighter = r31.u32;
  }
  // another form = another skeleton; files come and go at the same address
  if (tail->pose != pose || tail->file != file || (tail->first >= 0 && !Named(m, names, tail->first, kFirstJoint))) {
    tail->pose = pose;
    tail->file = file;
    tail->first = -1;
    tail->state = {};
    for (int i = 0; i + tail_pose::kParts <= count; ++i) {
      if (Named(m, names, i, kFirstJoint)) tail->first = i;
    }
    if (tail->first >= 0) REXLOG_INFO("Tail: fighter {:08X}, joint {} of {}", r31.u32, tail->first, count);
  }
  if (tail->first < 0) return;
  tail_pose::Joint joint[tail_pose::kParts];
  const uint32_t at = world + uint32_t(tail->first) * 64;
  auto each = [&](auto&& visit) {
    for (uint32_t i = 0; i < uint32_t(tail_pose::kParts); ++i) {
      tail_pose::Joint& j = joint[i];
      tail_pose::V3* rows[4] = {&j.row[0], &j.row[1], &j.row[2], &j.at};
      for (uint32_t r = 0; r < 4; ++r) {
        visit(at + i * 64 + r * 16, rows[r]->x);
        visit(at + i * 64 + r * 16 + 4, rows[r]->y);
        visit(at + i * 64 + r * 16 + 8, rows[r]->z);
      }
    }
  };
  bool good = true;
  each([&](uint32_t a, float& v) {
    v = F32(m, a);
    good = good && std::isfinite(v);
  });
  if (!good) {
    tail->state.set = false;
    return;
  }
  // The ground: his own height when he stands, the plain's (0) when he is up in the air.
  tail_pose::Step(tail->state, joint, std::min(F32(m, r31.u32 + 0x94), 0.0f), feel);
  if (tail->state.set) each([&](uint32_t a, float& v) { PutF32(m, a, v); });
}

// Mid-asm hook at 0x8218B354 in sub_8218AD00 (the rotation springs): r1 + 144 =
// the force on a joint in the world, r24 = its #RPT entry (the name first).
void BurstLimitHairBreeze(PPCRegister& r1, PPCRegister& r24) {
  const float k = float(REXCVAR_GET(goku_hair_breeze));
  auto* m = Guest();
  if (!m || k <= 0.0f || !r24.u32) return;
  const char* name = m->TranslateVirtual<const char*>(r24.u32);
  if (std::strncmp(name, "SHAIR", 5) || rex::net::IsGameSessionOpen()) return;
  if (!g_said_hair) {
    g_said_hair = true;
    REXLOG_INFO("Hair breeze: {:.8s}", name);
  }
  const float part = float(name[5] - '1') * 0.8f;
  const float t = g_ticks * 0.0524f;      // about two seconds
  const float gust = 0.017f * k * (0.75f + 0.25f * std::sin(t * 0.31f + 0.5f));
  PutF32(m, r1.u32 + 144, F32(m, r1.u32 + 144) + gust * std::sin(t - part));
  PutF32(m, r1.u32 + 148, F32(m, r1.u32 + 148) + gust * 0.35f * std::sin(t * 1.7f - part * 1.3f));
  PutF32(m, r1.u32 + 152, F32(m, r1.u32 + 152) + gust * std::sin(t * 0.83f + 1.3f - part));
}
