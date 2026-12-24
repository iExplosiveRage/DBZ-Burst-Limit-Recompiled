// Online through the lobby: the two PCs agree on the match before it loads.
//
// The game exchanges the characters, colours, highest forms and the gameplay
// random seed itself. What this project added travels on side-channel frames
// that can get lost or arrive late: the start forms (sent while the character
// select runs, never acknowledged) and the room rules. A PC that missed one
// silently used its own value - another start form, the game's rules, the
// other netcode - and the two fights were different from the first frame.
//
// So when the match request is built (sub_822120A0, on both PCs for every
// match), each PC sends {a nonce new for this request, the last nonce it got
// (echo), its start form, the rules it has, its copy of the request} until
// the other one's frame echoes its nonce, like the extra characters'
// exchange (burstlimit_slots.cpp). Then:
// - each side's start form is the one its own PC says;
// - a guest without the host's rules, or with other ones, takes the host's;
// - every word of the request that differs is logged ("[Match] ...").
// Without an answer the match goes on as before, with a line in the log.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/net/online.h>
#include <rex/net/session.h>
#include <rex/runtime.h>

REXCVAR_DEFINE_BOOL(online_match_agree, true, "Patches",
                    "Online: before a match loads both PCs confirm start forms and room rules to each other");
REXCVAR_DEFINE_BOOL(online_test_lose_forms, false, "Debug",
                    "Test: start forms and room rules from the other PC's normal messages are treated as lost");

REXCVAR_DEFINE_INT32(online_test_form, 0, "Debug", "Test: this PC's fighters start in this form online (0 = as picked)");

// burstlimit_forms.cpp
int BurstLimitFormsLocalPick(uint32_t side, uint32_t character);
int BurstLimitFormsRemotePick(uint32_t side, uint32_t character);
void BurstLimitFormsSetRemote(uint32_t side, uint32_t character, uint8_t form);
// burstlimit_online_rules.cpp: the rules as 11 bytes (false: none agreed)
bool BurstLimitOnlineRulesGet(uint8_t* out);
bool BurstLimitOnlineRulesAdopt(const uint8_t* in);
// burstlimit_online.cpp
void BurstLimitOnlineAlert(const char* kind, const std::string& text);

namespace {

constexpr uint8_t kSideAgree = rex::net::online::kGameSideKindFirst + 4;  // 20
constexpr uint8_t kVersion = 1;
constexpr uint32_t kRequestSize = 216;
constexpr uint32_t kRequestStride = 0x50;
constexpr size_t kRules = 11;
constexpr uint32_t kNetSession = 0x84245E50;  // +28 this console's player + 1
constexpr uint32_t kGameplayRandom = 0x84140EDC;
constexpr size_t kFrame = 32 + kRequestSize;
constexpr int64_t kWaitMs = 12000;   // for the other PC's answer
constexpr int64_t kNeverHeardMs = 4000;  // ... when it never sent such a frame (a build without this)
constexpr int64_t kPhaseMs = 15000;  // frames go out this long, so the other PC gets its echo too

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}
uint32_t R32(rex::memory::Memory* m, uint32_t a) {
  return rex::memory::load_and_swap<uint32_t>(m->TranslateVirtual<const uint8_t*>(a));
}
void PutU32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (24 - 8 * i));
}
uint32_t GetU32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// [0] version, [1] side, [2] 1 = has rules, [3] start form, [4] nonce, [8] echo,
// [12] rules, [24] character, [28] gameplay random state, [32] the request
struct Net {
  std::mutex mutex;
  std::condition_variable cv;
  bool sender = false;
  bool waiting = false;
  int64_t phase_end_ms = 0;
  uint8_t mine[kFrame] = {};
  uint8_t theirs[kFrame] = {};
  bool have = false;
} g_net;

void SenderLoop() {
  for (;;) {
    uint8_t frame[kFrame];
    int64_t pause = 150;
    {
      std::unique_lock<std::mutex> lock(g_net.mutex);
      if (NowMs() >= g_net.phase_end_ms) {
        g_net.cv.wait_for(lock, std::chrono::milliseconds(500));
        continue;
      }
      if (g_net.have) std::memcpy(g_net.mine + 8, g_net.theirs + 4, 4);
      std::memcpy(frame, g_net.mine, kFrame);
      if (g_net.waiting) pause = 40;
    }
    rex::net::online::SendGameSide(kSideAgree, frame, kFrame);
    std::this_thread::sleep_for(std::chrono::milliseconds(pause));
  }
}

const char* RequestField(uint32_t offset) {
  const uint32_t o = offset < 2 * kRequestStride ? offset % kRequestStride : offset;
  switch (o & ~3u) {
    case 0: return "character";
    case 4: return "highest / start form";
    case 8: return "player type";
    case 12: return "colour";
    case 16: return "start form / AI level";
    case 20: case 24: case 28: case 32: case 36: case 40: return "drama piece";
    case 44: return "health";
    case 48: return "attack";
    case 52: return "defense";
    case 196: return "mode";
    case 200: return "stage";
    case 204: return "time limit";
    case 208: return "rounds / room setting +210";
    case 212: return "cut-scenes";
    default: return "?";
  }
}

}  // namespace

// The side-channel handler's (burstlimit_netinput.cpp), network thread.
bool BurstLimitAgreeOnSide(uint8_t kind, const uint8_t* body, size_t size) {
  if (kind != kSideAgree) return false;
  if (size < kFrame || body[0] != kVersion || body[1] > 1) return true;
  {
    std::lock_guard<std::mutex> lock(g_net.mutex);
    std::memcpy(g_net.theirs, body, kFrame);
    g_net.have = true;
  }
  g_net.cv.notify_all();
  return true;
}

// From the match request's hook (BurstLimitSlotsRequest, game thread): the
// request at `request` has just been filled from the session.
void BurstLimitAgreeRequest(rex::memory::Memory* memory, uint32_t request) {
  if (!REXCVAR_GET(online_match_agree) || !rex::net::IsGameSessionOpen() ||
      !rex::net::online::IsLobbyMode()) {
    return;
  }
  const uint32_t player = R32(memory, kNetSession + 28);
  if (player != 1 && player != 2) return;
  const uint32_t side = player - 1, other = 1 - side;
  static std::atomic<uint32_t> counter{0};
  uint8_t mine[kFrame] = {};
  mine[0] = kVersion;
  mine[1] = uint8_t(side);
  mine[2] = BurstLimitOnlineRulesGet(mine + 12) ? 1 : 0;
  std::memcpy(mine + 32, memory->TranslateVirtual<const uint8_t*>(request), kRequestSize);
  const uint32_t my_character = uint32_t(mine[32 + side * kRequestStride]) << 8 | mine[33 + side * kRequestStride];
  mine[3] = uint8_t(BurstLimitFormsLocalPick(side, my_character));
  const uint32_t nonce = (uint32_t(NowMs()) * 2654435761u ^ (++counter * 40503u)) | 1u;
  PutU32(mine + 4, nonce);
  PutU32(mine + 24, my_character);
  PutU32(mine + 28, R32(memory, kGameplayRandom));
  uint8_t theirs[kFrame] = {};
  bool agreed = false;
  const int64_t start = NowMs();
  {
    std::unique_lock<std::mutex> lock(g_net.mutex);
    std::memcpy(g_net.mine, mine, kFrame);
    g_net.waiting = true;
    g_net.phase_end_ms = start + kPhaseMs;
    if (!g_net.sender) {
      g_net.sender = true;
      std::thread(SenderLoop).detach();
    }
    g_net.cv.notify_all();
    while (true) {
      if (g_net.have && g_net.theirs[1] == other && GetU32(g_net.theirs + 8) == nonce) {
        std::memcpy(theirs, g_net.theirs, kFrame);
        agreed = true;
        break;
      }
      if (NowMs() - start >= (g_net.have ? kWaitMs : kNeverHeardMs) || !rex::net::IsGameSessionOpen()) break;
      g_net.cv.wait_for(lock, std::chrono::milliseconds(20));
    }
    g_net.waiting = false;
  }
  if (!agreed) {
    REXLOG_WARN("[Match] no answer from the other PC after {} ms: start forms and rules as far as they are known here",
                NowMs() - start);
    BurstLimitOnlineAlert("match not confirmed", "the other PC didn't confirm the match's settings");
    return;
  }
  // The other side's start form, as its own PC has it.
  const uint32_t character = GetU32(theirs + 24);
  const int known = BurstLimitFormsRemotePick(other, character);
  if (known != int(theirs[3])) {
    REXLOG_WARN("[Match] the other player's start form was {} here, it is {}: corrected", known, theirs[3]);
    BurstLimitOnlineAlert("start form corrected", "the other player's start form had not arrived");
  }
  BurstLimitFormsSetRemote(other, character, theirs[3]);
  // The host's rules count.
  if (side == 1 && theirs[2] && (!mine[2] || std::memcmp(mine + 12, theirs + 12, kRules) != 0)) {
    const bool ok = BurstLimitOnlineRulesAdopt(theirs + 12);
    REXLOG_WARN("[Match] the room's rules were {} here: {}", mine[2] ? "different" : "missing",
                ok ? "the host's are used" : "the host's could not be read");
    BurstLimitOnlineAlert("room rules corrected", "the room's rules had not arrived");
  }
  std::string diff;
  for (uint32_t o = 0; o < kRequestSize; o += 4) {
    const uint32_t a = GetU32(mine + 32 + o), b = GetU32(theirs + 32 + o);
    if (a == b) continue;
    diff += fmt::format(" {}+{:X} ({}) {:X} / {:X};", o < 2 * kRequestStride ? (o < kRequestStride ? "P1" : "P2") : "match",
                        o < 2 * kRequestStride ? o % kRequestStride : o, RequestField(o), a, b);
  }
  const bool random_same = GetU32(mine + 28) == GetU32(theirs + 28);
  REXLOG_WARN("[Match] confirmed in {} ms (side {}): start forms P1 {} P2 {}, rules {}, random seed {}, request here / there:{}",
              NowMs() - start, side, side == 0 ? mine[3] : theirs[3], side == 0 ? theirs[3] : mine[3],
              theirs[2] || mine[2] ? "agreed" : "the game's", random_same ? "the same" : "DIFFERENT",
              diff.empty() ? std::string(" the same") : diff);
  if (!random_same) BurstLimitOnlineAlert("random seed", "the two games start with different random seeds");
}
