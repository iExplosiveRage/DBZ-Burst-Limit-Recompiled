// burstlimit_feel.cpp - what a player SEES of the netcode ([Feel] lines): the pacing of the fight's frames, repeated and
// skipped pictures, and what a rollback changes in the picture that was already shown (position jumps, other actions,
// hits that appear or vanish, the fight's clock jumping). Measuring only: nothing here changes the game.
// online_test_play: a test player inside the game (dense, human-like inputs; the test pipe manages two presses a second).
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/perf/frame_rate.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_BOOL(online_feel_log, true, "Debug", "Online: what the player sees of the netcode is measured and logged per match ([Feel])");
REXCVAR_DEFINE_STRING(online_test_play, "", "Debug",
                      "Test: <user>:<seed>[:<supers every N frames>] - the game plays this pad by itself in fights (dense random moves)");
REXCVAR_DECLARE(int32_t, rb2_loop);

int BurstLimitOnlineLocalPlayer();
bool BurstLimitRb2InResim();
extern std::atomic<int64_t> g_render_head_ns;  // burstlimit_rb2.cpp

namespace {
using Clock = std::chrono::steady_clock;
constexpr uint32_t kPlayerTable = 0x84239C10, kPlayerFighter = 44, kPosition = 0x90, kAction = 0x750, kHealth = 1236;
constexpr uint32_t kPhase = 0x841B5228, kManager = 0x841B5EA4, kTick = 1588;

uint32_t U32(rex::memory::Memory* m, uint32_t a) { return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<const uint8_t*>(a)); }
float F32(rex::memory::Memory* m, uint32_t a) { return rex::memory::load_and_swap<float>(m->TranslateVirtual<const uint8_t*>(a)); }

struct Shown {
  bool ok = false;
  float pos[2][3] = {};
  uint32_t action[2] = {};
  int hp[2] = {};
  int tick = 0;
};
Shown Look(rex::memory::Memory* m) {
  Shown s;
  const uint32_t manager = U32(m, kManager);
  if (manager < 0x40000000u) return s;
  s.tick = int(U32(m, manager + kTick));
  for (int i = 0; i < 2; ++i) {
    const uint32_t player = U32(m, kPlayerTable + 4 * i);
    if (player < 0x40000000u) return s;
    const uint32_t fighter = U32(m, player + kPlayerFighter);
    if (fighter < 0x40000000u) return s;
    for (int a = 0; a < 3; ++a) s.pos[i][a] = F32(m, fighter + kPosition + 4 * a);
    s.action[i] = U32(m, fighter + kAction);
    s.hp[i] = int(U32(m, fighter + kHealth) >> 16);
  }
  s.ok = true;
  return s;
}

struct Totals {
  std::vector<float> after_head_ms;  // a frame with a rollback: from the render loop's last head to its finished picture
  std::vector<float> render_ms;  // the render loop: its head to the swap
  std::vector<float> busy_ms;  // a plain frame: its start to its finished picture
  std::vector<float> frame_ms, rollback_frame_ms, jump[2], swap_ms;  // jump: [0] the local fighter, [1] the other one
  int slow = 0;
  int64_t rewinds = 0, clock_jumps = 0, clock_jump_ticks = 0, clock_jump_max = 0, clock_back = 0;
  int64_t action_pops[2] = {}, hits_undone = 0, hits_late = 0;
  int64_t swaps = 0, repeated = 0, skipped = 0;
  double park_ms = 0, cost_ms = 0;
};
Totals g_t;
std::mutex g_mutex;
Shown g_before;
Clock::time_point g_last_frame{}, g_last_swap{};
std::atomic<uint64_t> g_frames{0};
std::atomic<bool> g_fight{false};
uint64_t g_frames_at_swap = 0;
Clock::time_point g_frame_start{}, g_picture_start{};
bool g_rolled = false;

std::string Quantiles(std::vector<float>& v) {
  if (v.empty()) return "none";
  std::sort(v.begin(), v.end());
  double sum = 0;
  for (float x : v) sum += x;
  auto q = [&](double p) { return v[std::min(v.size() - 1, size_t(p * double(v.size())))]; };
  return fmt::format("avg {:.2f} p50 {:.2f} p95 {:.2f} p99 {:.2f} max {:.2f}", sum / double(v.size()), q(.5), q(.95), q(.99), v.back());
}
int64_t Over(const std::vector<float>& v, float limit) { return std::count_if(v.begin(), v.end(), [&](float x) { return x > limit; }); }

void OnSwap() {  // the guest's swap (render loop thread): the time between two pictures
  if (!g_fight.load(std::memory_order_relaxed)) { g_last_swap = {}; return; }
  const auto now = Clock::now();
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_last_swap != Clock::time_point{}) g_t.swap_ms.push_back(std::chrono::duration<float, std::milli>(now - g_last_swap).count());
  g_last_swap = now;
}
}  // namespace

// The render loop goes past its head and draws the newest finished frame: how many frames since the last picture?
void BurstLimitFeelPicture() {
  g_picture_start = Clock::now();
  const uint64_t frames = g_frames.load(std::memory_order_relaxed);
  if (!g_fight.load(std::memory_order_relaxed)) { g_frames_at_swap = frames; return; }
  std::lock_guard<std::mutex> lock(g_mutex);
  {
    ++g_t.swaps;
    if (frames == g_frames_at_swap) ++g_t.repeated;
    if (frames > g_frames_at_swap + 1) g_t.skipped += int64_t(frames - g_frames_at_swap - 1);
  }
  g_frames_at_swap = frames;
}
// The render loop has walked and built its picture and goes to the swap (which waits for the display).
void BurstLimitFeelRendered() {
  if (!g_fight.load(std::memory_order_relaxed)) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  g_t.render_ms.push_back(std::chrono::duration<float, std::milli>(Clock::now() - g_picture_start).count());
}
void BurstLimitFeelFrameStart() { g_frame_start = Clock::now(); }

namespace {

// ---- online_test_play
void TestPlay(rex::memory::Memory* m, bool fight) {
  static int user = -2, supers = 0, left = 0;
  static uint32_t state = 1, frame = 0;
  static uint16_t buttons = 0;
  static uint8_t lt = 0, rt = 0;
  if (user == -2) {
    user = -1;
    unsigned seed = 1;
    const std::string v = REXCVAR_GET(online_test_play);
    if (std::sscanf(v.c_str(), "%d:%u:%d", &user, &seed, &supers) < 2) user = -1;
    state = seed * 2654435761u + 12345u;
    if (user >= 0) REXLOG_WARN("[Feel] TEST: pad {} plays by itself (seed {})", user, seed);
  }
  if (user < 0 || !fight) return;
  auto next = [&] { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return state; };
  ++frame;
  if (--left > 0) return;
  // real play: directions held 6-40 frames, attacks tapped 3-6 frames in strings, guard and ki blasts now and then
  const uint32_t r = next() % 100;
  buttons = 0; lt = rt = 0;
  static const uint16_t kDir[] = {0x0001, 0x0002, 0x0004, 0x0008, 0x0008, 0x0004};
  if (supers > 0 && int(frame / uint32_t(supers)) != int((frame - 60) / uint32_t(supers)) && r < 60) {
    static const struct { uint16_t b; uint8_t l, r; } kSuper[] = {
        {0x8000, 0, 255}, {0x2000, 0, 255}, {0xA000, 0, 255}, {0x0300, 0, 0}, {0x0200, 255, 0}, {0x0100, 255, 0}, {0x0200, 0, 255}};
    const auto& s = kSuper[next() % 7];
    buttons = s.b; lt = s.l; rt = s.r; left = 8;
  } else if (r < 38) { buttons = kDir[next() % 6]; left = 6 + int(next() % 24); }
  else if (r < 72) { buttons = (next() & 1) ? 0x4000 : 0x8000; left = 3 + int(next() % 4); }
  else if (r < 82) { buttons = uint16_t(0x2000 | ((next() & 1) ? kDir[next() % 6] : 0)); left = 4 + int(next() % 8); }
  else if (r < 88) { buttons = 0x1000; left = 5 + int(next() % 20); }
  else if (r < 93) { buttons = 0x0200; left = 4 + int(next() % 6); }
  else left = 3 + int(next() % 12);
  auto* runtime = rex::Runtime::instance();
  auto* input = runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
  if (input) input->InjectButtons(uint32_t(user), buttons, uint32_t(left * 1000 / 60), lt, rt);
  (void)m;
}
}  // namespace

void BurstLimitFeelReport(const char* why);

// Every main-loop frame (its end). Off the fight (phase 2) the pacing isn't counted.
void BurstLimitFeelFrame() {
  auto* runtime = rex::Runtime::instance();
  auto* m = runtime ? runtime->memory() : nullptr;
  if (!m || !m->LookupHeap(kPhase)) return;
  static std::once_flag once;
  std::call_once(once, [] { rex::perf::SetGuestVdSwapHook(&OnSwap); });
  const bool fight = U32(m, 0x841B5130) != 0 && U32(m, kPhase) == 2;
  TestPlay(m, fight);
  if (!REXCVAR_GET(online_feel_log)) return;
  const auto now = Clock::now();
  g_frames.fetch_add(1, std::memory_order_relaxed);
  g_fight.store(fight, std::memory_order_relaxed);
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!fight) { g_last_frame = {}; g_rolled = false; return; }
  if (!g_rolled && g_frame_start != Clock::time_point{} && g_t.busy_ms.size() < 200000)
    g_t.busy_ms.push_back(std::chrono::duration<float, std::milli>(now - g_frame_start).count());
  if (g_rolled) {
    const int64_t head = g_render_head_ns.load(std::memory_order_relaxed);
    if (head) g_t.after_head_ms.push_back(float(double(now.time_since_epoch().count() * int64_t(1000000000 / Clock::period::den) - head) / 1e6));
  }
  if (g_last_frame != Clock::time_point{}) {
    const float ms = std::chrono::duration<float, std::milli>(now - g_last_frame).count();
    if (ms > 34.0f && ++g_t.slow <= 25)
      REXLOG_WARN("[Feel] slow frame: {:.1f} ms at input tick {} ({}; {:.1f} ms of it before the frame started)", ms, Look(m).tick,
                  g_rolled ? "with a rollback" : "no rollback", std::chrono::duration<float, std::milli>(g_frame_start - g_last_frame).count());
    if (g_t.frame_ms.size() < 200000) (g_rolled ? g_t.rollback_frame_ms : g_t.frame_ms).push_back(ms);
  }
  g_last_frame = now;
  g_rolled = false;
}

void BurstLimitFeelRewindBegin(rex::memory::Memory* m) {
  if (REXCVAR_GET(online_feel_log)) g_before = Look(m);
}

void BurstLimitFeelRewindEnd(rex::memory::Memory* m, double park_ms, double cost_ms) {
  if (!REXCVAR_GET(online_feel_log)) return;
  const Shown after = Look(m);
  std::lock_guard<std::mutex> lock(g_mutex);
  g_rolled = true;
  ++g_t.rewinds;
  g_t.park_ms += park_ms;
  g_t.cost_ms += cost_ms;
  if (!g_before.ok || !after.ok) return;
  const int d = after.tick - g_before.tick;
  if (d > 0) { ++g_t.clock_jumps; g_t.clock_jump_ticks += d; g_t.clock_jump_max = std::max<int64_t>(g_t.clock_jump_max, d); }
  if (d < 0) ++g_t.clock_back;
  const int local = std::max(0, BurstLimitOnlineLocalPlayer());
  for (int i = 0; i < 2; ++i) {
    const int side = i == local ? 0 : 1;
    float sq = 0;
    for (int a = 0; a < 3; ++a) sq += (after.pos[i][a] - g_before.pos[i][a]) * (after.pos[i][a] - g_before.pos[i][a]);
    g_t.jump[side].push_back(std::sqrt(sq));
    if (after.action[i] != g_before.action[i]) ++g_t.action_pops[side];
    if (after.hp[i] > g_before.hp[i]) ++g_t.hits_undone;
    if (after.hp[i] < g_before.hp[i]) ++g_t.hits_late;
  }
}

void BurstLimitFeelReport(const char* why) {
  if (!REXCVAR_GET(online_feel_log)) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  Totals& t = g_t;
  const double minutes = double(t.frame_ms.size() + t.rollback_frame_ms.size()) / 3600.0;
  if (minutes > 0.02) {
    REXLOG_WARN("[Feel] {}: fight {:.2f} min | frame ms, plain: {} (> 20: {}, > 25: {}, > 34: {}) | with a rollback: {} (> 20: {}, > 25: {}, > 34: {})", why, minutes,
                Quantiles(t.frame_ms), Over(t.frame_ms, 20), Over(t.frame_ms, 25), Over(t.frame_ms, 34), Quantiles(t.rollback_frame_ms),
                Over(t.rollback_frame_ms, 20), Over(t.rollback_frame_ms, 25), Over(t.rollback_frame_ms, 34));
    REXLOG_WARN("[Feel] {}: pictures {} | repeated {} ({:.1f} per min) | skipped {} ({:.1f} per min) | swap ms {} (> 25: {}) | plain frame ready after {} | render loop busy {}", why, t.swaps, t.repeated,
                double(t.repeated) / minutes, t.skipped, double(t.skipped) / minutes, Quantiles(t.swap_ms), Over(t.swap_ms, 25), Quantiles(t.busy_ms), Quantiles(t.render_ms));
    if (t.rewinds)
      REXLOG_WARN("[Feel] {}: rollbacks {} ({:.0f} per min), park {:.2f} ms, work {:.2f} ms | fight clock jumped ahead {} times, {} ticks, max {} (back {}) | jump of the own fighter: {} (> 0.5: {}) "
                  "| of the other: {} (> 0.5: {}) | action changed own {} other {} | hits undone {} appeared late {} | its picture ready after the render loop's head: {} (> 16.7: {})", why, t.rewinds, double(t.rewinds) / minutes,
                  t.park_ms / double(t.rewinds), t.cost_ms / double(t.rewinds), t.clock_jumps, t.clock_jump_ticks, t.clock_jump_max, t.clock_back,
                  Quantiles(t.jump[0]), Over(t.jump[0], 0.5f), Quantiles(t.jump[1]), Over(t.jump[1], 0.5f), t.action_pops[0], t.action_pops[1],
                  t.hits_undone, t.hits_late, Quantiles(t.after_head_ms), Over(t.after_head_ms, 16.7f));
  }
  t = Totals{};
}
