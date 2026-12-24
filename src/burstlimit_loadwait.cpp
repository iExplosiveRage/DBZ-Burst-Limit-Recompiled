// Online: one PC loads a match much longer than the other (a slow disk, a big texture pack, few cores).
//
// A PC that has loaded says so (sub_822137A0) and waits for the other one at input tick 0: "Sending data...", online
// driver state 1, then 2 while both start, 3 = the match runs. The net tick sub_822938E0 counts that wait (flag 0x8425472C, counter 0x84254734; a pending synchronized event has the same pair one word further) and
// ends the session above 600 ticks: both players were back in the online menu after exactly 10 s, without a word
// (v0.8.6 tests: a guest that needed 12 s longer). Loading is not a lost connection, so while the other PC's link is
// alive the counters are held below the limit, up to online_load_wait_s; a silent link still ends it in the game's
// own time. Only before the first tick of a match: in a fight the game's 10 s stay.
#include <algorithm>
#include <chrono>
#include <cstdint>

#include <fmt/format.h>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/memory/utils.h>
#include <rex/net/online.h>
#include <rex/net/session.h>
#include <rex/ppc/context.h>
#include <rex/ppc/function.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_INT32(online_load_wait_s, 90, "Online",
                     "Online: how long a match waits for the other PC while it is still loading (seconds; 10 = the game's own limit)");

void BurstLimitOnlineGameNotice(const std::string& text, double seconds);

namespace {
constexpr uint32_t kInputManagerPointer = 0x841B5EA4;
constexpr uint32_t kTick = 1588, kDriverState = 1632;
constexpr uint32_t kWaitFlags = 0x8425472C, kWaitCounters = 0x84254734;  // two of each
constexpr uint32_t kHoldAt = 540;                                       // the game: a message at 150, the end above 600
constexpr uint32_t kSilentMs = 5000;                                    // both PCs send at least once a second

int64_t g_start_ms = 0, g_notice_ms = 0;  // game thread only
bool g_silent = false, g_too_long = false;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
rex::memory::Memory* Mem() {
  auto* runtime = rex::Runtime::instance();
  return runtime ? runtime->memory() : nullptr;
}
uint32_t R32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<const uint8_t*>(a));
}

// The wait is over: the match runs, or the session is gone.
void Finish(bool session_open) {
  if (!g_start_ms) return;
  const int64_t s = (NowMs() - g_start_ms) / 1000;
  if (s >= 3) REXLOG_WARN("[OnlineLoad] {} after {} s of waiting for the other PC to load", session_open ? "the match starts" : "the session ended", s);
  if (!session_open && s >= 3)
    BurstLimitOnlineGameNotice(g_silent     ? "The match didn't start: the connection to the other player was lost while loading"
                               : g_too_long ? fmt::format("The match didn't start: the other player's PC was still loading after {} seconds", s)
                                            : "The match didn't start: the other player left while loading",
                               12.0);
  g_start_ms = 0;
  g_silent = g_too_long = false;
}
}  // namespace

// Every frame of the game (burstlimit_online.cpp): the session can end without another net tick.
void BurstLimitOnlineLoadWaitFrame() {
  if (g_start_ms && !rex::net::IsGameSessionOpen()) Finish(false);
}

REX_EXTERN(__imp__sub_822938E0);
extern "C" REX_FUNC(sub_822938E0) {
  auto* m = Mem();
  const int limit_s = REXCVAR_GET(online_load_wait_s);
  if (m && limit_s > 10 && rex::net::IsGameSessionOpen() && rex::net::online::IsLobbyMode()) {
    const uint32_t manager = R32(m, kInputManagerPointer);
    const uint32_t state = manager ? R32(m, manager + kDriverState) : 0;
    const bool waits = state >= 1 && state <= 3 && R32(m, manager + kTick) == 0 &&
                       (R32(m, kWaitFlags) || R32(m, kWaitFlags + 4));
    if (!waits) {
      Finish(true);
    } else {
      const int64_t now = NowMs();
      if (!g_start_ms) g_start_ms = g_notice_ms = now;
      g_silent = rex::net::online::PeerSilentMs() >= kSilentMs;
      g_too_long = now - g_start_ms >= int64_t(limit_s) * 1000;
      if (!g_silent && !g_too_long) {
        for (uint32_t i = 0; i < 2; ++i) {
          const uint32_t a = kWaitCounters + 4 * i;
          if (R32(m, a) > kHoldAt) rex::memory::store_and_swap<uint32_t>(m->TranslateVirtual<uint8_t*>(a), kHoldAt);
        }
        if (now - g_notice_ms >= 3000) {
          g_notice_ms = now;
          BurstLimitOnlineGameNotice(fmt::format("Waiting for the other player's PC to load... ({} s)", (now - g_start_ms) / 1000), 3.5);
        }
      }
    }
  }
  __imp__sub_822938E0(ctx, base);
}
