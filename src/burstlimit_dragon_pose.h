// The moving centre line of Goku's Dragon Fist dragon (burstlimit_dragon.cpp).
// Plain math without game memory, so the preview tool builds the same code.
//
// One dragon, one path: it bursts out of Goku's fist, crosses to the victim
// while the camera pans, winds round him and stays there for the hits: the
// coil tightens, every hit squeezes it and every second one is a bite.
// The path is laid out for the camera (screen side, up, toward the viewer),
// so it reads the same whichever side Goku attacks from, and in the air.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace dragon_pose {

struct V3 {
  float x = 0.0f, y = 0.0f, z = 0.0f;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(V3 a, V3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(V3 a) { return std::sqrt(Dot(a, a)); }
inline V3 Unit(V3 a, V3 fallback = {0, 1, 0}) {
  const float n = Length(a);
  return n > 1e-5f ? a * (1.0f / n) : fallback;
}
inline V3 Mix(V3 a, V3 b, float k) { return a * (1.0f - k) + b * k; }
inline float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float Smooth(float a, float b, float v) {
  const float t = Clamp01((v - a) / (b - a));
  return t * t * (3.0f - 2.0f * t);
}

// Every number that shapes the performance: name, default. Ticks count from
// the frame the fist bursts (record frame 149); the hits are 5 ticks apart.
#define DRAGON_POSE_PARAMS(X)                                                                  \
  /* size: world units per dragon unit at the fist / round the victim (44 units away) */       \
  X(s_fist, 0.50f) X(s_coil, 0.46f) X(cam_dist, 44.0f) X(cam_min, 0.62f)                        \
  /* a camera close to the fist (the air version): smallest size, where the fist may be */     \
  X(cam_fist, 49.0f) X(fist_min, 0.28f) X(fist_h, 0.33f) X(fist_v, 0.14f)                       \
  /* at the fist: head appears, head out of the fist, slow part ends, reaches the victim */    \
  X(t_on, 8.0f) X(t_out, 13.0f) X(t_slow, 25.0f) X(t_arrive, 42.0f) X(t_wound, 74.0f)           \
  X(d_out, 3.0f) X(d_slow, 17.0f) X(d_arrive, 100.0f)                                          \
  /* curl after the fist: side (to the victim), up, toward the viewer */                       \
  X(q1x, 3.0f) X(q1y, 0.3f) X(q1z, 2.0f) X(q2x, 2.5f) X(q2y, -4.0f) X(q2z, 6.0f)                \
  X(q3x, -3.0f) X(q3y, -8.0f) X(q3z, 9.0f) X(q4x, -1.0f) X(q4y, -13.0f) X(q4z, 11.0f)              \
  X(q5x, 14.0f) X(q5y, -14.0f) X(q5z, 8.0f) X(fist_taper, 9.0f)                                \
  /* the coil: radius, pitch (dragon units), turns, axis yaw toward the viewer (degrees), */   \
  /* its middle from the victim's chest, end of the winding: angle (0 top, 90 near), place */  \
  X(radius, 15.0f) X(pitch, 26.0f) X(turns, 2.6f) X(axis_yaw, 12.0f)                            \
  X(cx, 0.0f) X(cy, 0.0f) X(cz, 0.0f) X(phi, -40.0f) X(x_end, 4.5f)                            \
  X(open_turns, 0.9f) X(open_r, 0.25f) X(open_p, 5.0f)                                         \
  /* the neck and the head over the victim: place of the head's base, where it looks */        \
  X(neck, 52.0f) X(hx, -11.0f) X(hy, 4.0f) X(hz, 8.5f) X(ax, 1.0f) X(ay, -0.25f) X(az, 0.25f)    \
  /* the bite: how far it goes to the victim, how the look turns, jaw open / shut */           \
  X(bx, 2.6f) X(by, -2.2f) X(bz, 0.0f) X(bay, -0.45f) X(jaw_open, 58.0f) X(jaw_shut, 2.0f)      \
  X(roar, 58.0f) X(first_hit, 75.0f) X(hit_step, 5.0f) X(hits, 11.0f)                           \
  /* the squeeze: tightening over all hits (radius, pitch), pulse per hit, wave speed */       \
  X(tight_r, 0.24f) X(tight_p, 0.12f) X(pulse, 0.10f) X(pulse_run, 14.0f)                       \
  X(sway, 0.5f) X(t_cut_out, 170.0f) X(t_end, 170.0f)                         \
  /* the finale's white covers the screen from this frame of the record (the ticks before it   \
     differ: hits hold the clock); the camera's least distance, the victim's most to the side */ \
  X(c_end, 228.0f) X(air_far, 47.0f) X(air_pan, 7.0f)                                           \
  /* the strobe's white frames wash out the body but not the cut-outs: these end before it */   \
  X(c_cut, 221.5f)                                                                              \
  /* the life bars: highest place of the head's base on the screen, how far it may go down */  \
  X(head_v, 0.135f) X(head_drop, 7.0f) X(halo, 10.0f)                                         \
  /* ... its leftmost place (right of the hit counter); the curl at the fist stays in here */  \
  X(head_l, 0.15f) X(curl_h, 0.38f) X(curl_v, 0.23f)

struct Params {
#define X(name, value) float name = value;
  DRAGON_POSE_PARAMS(X)
#undef X
  bool Set(const char* key, float v) {
#define X(name, value)              \
  if (!std::strcmp(key, #name)) {   \
    name = v;                       \
    return true;                    \
  }
    DRAGON_POSE_PARAMS(X)
#undef X
    return false;
  }
};

// What the game knows at a tick (world space).
struct Input {
  float tick = 0.0f;
  V3 fist, goku, victim;       // Goku's fist and root, the victim's middle
  V3 eye, target;              // the camera
  V3 eye1, target1;            // the camera when the fist burst (Goku's shot)
  float hit_shift = 0.0f;      // first hit seen minus expected
};

constexpr int kStations = 192;
constexpr float kStep = 1.25f;       // dragon units between stations
constexpr float kNeckZ = -6.0f;      // in front of this plane the head is rigid
constexpr float kAxisY = -1.0f;      // the body axis in the bind pose
constexpr float kJawBind = 40.0f;    // the jaw angle of the stored vertices
constexpr float kJawY = -0.1751f, kJawZ = 3.4551f;

struct Station {
  V3 c, t, u;
};

struct Pose {
  bool visible = false;
  bool cut_outs = true;              // fins, whiskers, claws
  bool halo = true;                  // off while the camera is inside it
  float scale = 1.0f;
  float out = 1e9f;                  // stations behind this arc are still in the fist
  float taper = 0.0f;                // arc over which the body swells out of it
  V3 mouth;                          // the fist
  float jaw = 40.0f;
  Station st[kStations];
};

struct Frame {
  V3 side, up, view;                 // screen side toward the victim, screen up, toward the viewer
};

inline Frame CameraFrame(V3 eye, V3 target, V3 from, V3 to) {
  const V3 f = Unit(target - eye, {0, 0, 1});
  const V3 r = Unit(Cross(f, {0, 1, 0}), {1, 0, 0});
  Frame o;
  o.up = Cross(r, f);
  o.side = Dot(to - from, r) >= 0.0f ? r : r * -1.0f;
  o.view = f * -1.0f;
  return o;
}

inline V3 At(const Frame& f, float x, float y, float z) {
  return f.side * x + f.up * y + f.view * z;
}

struct PathPoint {
  V3 p, u;
};

class Path {
 public:
  std::vector<PathPoint> pts;
  std::vector<float> len;
  void Add(V3 p, V3 u) {
    len.push_back(pts.empty() ? 0.0f : len.back() + Length(p - pts.back().p));
    pts.push_back({p, u});
  }
  float Total() const { return len.empty() ? 0.0f : len.back(); }
  // Point at an arc length; before the start: the start, past the end: straight on.
  PathPoint Sample(float s) const {
    if (s <= 0.0f) return pts.front();
    if (s >= len.back()) {
      const size_t n = pts.size();
      return {pts[n - 1].p + Unit(pts[n - 1].p - pts[n - 2].p) * (s - len.back()), pts[n - 1].u};
    }
    const size_t i = size_t(std::upper_bound(len.begin(), len.end(), s) - len.begin());
    const float k = (s - len[i - 1]) / std::max(len[i] - len[i - 1], 1e-6f);
    return {Mix(pts[i - 1].p, pts[i].p, k), Unit(Mix(pts[i - 1].u, pts[i].u, k), pts[i].u)};
  }
};

inline V3 CatmullRom(V3 a, V3 b, V3 c, V3 d, float t) {
  const float t2 = t * t, t3 = t2 * t;
  return (b * 2.0f + (c - a) * t + (a * 2.0f - b * 5.0f + c * 4.0f - d) * t2 +
          (b * 3.0f - a - c * 3.0f + d) * t3) * 0.5f;
}

inline V3 Hermite(V3 p0, V3 m0, V3 p1, V3 m1, float t) {
  const float t2 = t * t, t3 = t2 * t;
  return p0 * (2 * t3 - 3 * t2 + 1) + m0 * (t3 - 2 * t2 + t) + p1 * (3 * t2 - 2 * t3) + m1 * (t3 - t2);
}

// 0..1 of a bite around a tick: in 3 ticks before the hit, held 2, back in 5.
inline float Bite(const Params& q, float tick, float shift) {
  const float t0 = q.first_hit + shift;
  if (tick < t0 - 4.0f || tick > t0 + q.hit_step * (q.hits - 1.0f) + 7.0f) return 0.0f;
  const float period = q.hit_step * 2.0f;
  float p = std::fmod(tick - t0 + 3.0f + period, period);
  if (p < 3.0f) return (p / 3.0f) * (p / 3.0f);
  if (p < 5.0f) return 1.0f;
  return 1.0f - Smooth(5.0f, period, p);
}

// The squeeze that a hit sends down the coil: `arc` dragon units behind the neck.
inline float Squeeze(const Params& q, float tick, float shift, float arc) {
  float sum = 0.0f;
  for (int i = 0; i < int(q.hits); ++i) {
    const float a = tick - (q.first_hit + shift + q.hit_step * float(i)) + 1.5f - arc / q.pulse_run;
    if (a > 0.0f && a < 5.0f) sum += std::sin(a / 5.0f * 3.14159265f);
  }
  return sum;
}

inline void BuildPose(const Input& in, const Params& q, Pose& o) {
  constexpr float kPi = 3.14159265f;
  const float t = in.tick;
  o.visible = t >= q.t_on && t < q.t_end;
  o.cut_outs = t < q.t_cut_out;
  if (!o.visible) return;

  const Frame f1 = CameraFrame(in.eye1, in.target1, in.goku, in.victim);
  Frame f2 = CameraFrame(in.eye, in.target, in.goku, in.victim);
  // Until the camera has arrived at the victim its place is guessed: the shot
  // of the fist, turned a little toward him.
  const float seen = Smooth(q.t_arrive - 8.0f, q.t_arrive, t);
  if (seen < 1.0f) {
    f2.side = Unit(Mix(f1.side, f2.side, seen));
    f2.view = Unit(Mix(f1.view, f2.view, seen));
    f2.up = Unit(Mix(f1.up, f2.up, seen));
  }
  // A closer camera (the air version) gets a smaller coil.
  const float dist = Dot(in.victim - in.eye, Unit(in.target - in.eye, {0, 0, 1}));
  const float near_k = Mix({1, 0, 0}, {std::clamp(dist / q.cam_dist, q.cam_min, 1.15f), 0, 0}, seen).x;
  const float S2 = q.s_coil * near_k;
  const float K1 = std::clamp(Dot(in.fist - in.eye1, f1.view * -1.0f) / q.cam_fist, q.fist_min, 1.0f);
  const float S1 = q.s_fist * K1;
  o.scale = S1 + (S2 - S1) * Smooth(q.t_slow, q.t_arrive, t);
  const float S = o.scale;

  // --- the coil, from its end at the victim back toward Goku ---
  const float yaw = q.axis_yaw * kPi / 180.0f;
  const V3 A = Unit(f2.side * std::cos(yaw) + f2.view * std::sin(yaw));
  const V3 up = Unit(f2.up - A * Dot(f2.up, A));
  V3 nearer = Cross(A, up);
  if (Dot(nearer, f2.view) < 0.0f) nearer = nearer * -1.0f;
  const V3 O = in.victim + At(f2, q.cx, q.cy, q.cz) * near_k;
  const float done = Clamp01((t - q.first_hit - in.hit_shift) / (q.hit_step * (q.hits - 1.0f)));
  const float wound = Smooth(q.t_wound - 12.0f, q.t_wound, t);
  struct Turn {
    V3 p, u, d;
  };
  auto coil = [&](float phi, float x, float r) {
    const float c = std::cos(phi), s = std::sin(phi);
    const V3 out = up * c + nearer * s;
    return Turn{O + A * x + out * r, out, (nearer * c - up * s)};
  };
  const float phi0 = q.phi * kPi / 180.0f;
  const float x0 = q.x_end * near_k;
  std::vector<PathPoint> back;
  float phi = phi0, x = x0, arc = 0.0f;
  const float turns = q.turns * 2.0f * kPi;
  const float ds = kStep * S;
  while (phi0 - phi < turns && back.size() < 400) {
    const float sq = Squeeze(q, t, in.hit_shift, arc);
    // the loops open toward Goku's side, where the dragon comes from
    // where it starts, toward Goku, the coil opens into the flight
    const float open = Smooth(q.turns - q.open_turns, q.turns, (phi0 - phi) / (2.0f * kPi));
    const float r = q.radius * S2 * (1.0f - q.tight_r * done - q.pulse * sq) * (1.0f + q.open_r * open);
    const float pw = q.pitch * S2 * (1.0f - q.tight_p * done) * (1.0f + q.open_p * open) / (2.0f * kPi);
    const Turn p = coil(phi, x, r);
    back.push_back({p.p, p.u});
    const float step = ds / std::sqrt(r * r + pw * pw);
    phi -= step;
    x -= step * pw;
    arc += kStep;
  }
  const size_t nb = back.size();

  // --- the whole path: fist, curl, flight, coil ---
  Path path;
  const V3 look1 = f1.view * -1.0f;
  const float dist1 = std::max(Dot(in.fist - in.eye1, look1), 4.0f);
  // Out of the picture: the curl leads the dragon back into it.
  const float off_h = std::max(Dot(in.fist - in.eye1, f1.side) - q.fist_h * dist1, 0.0f);
  const float off_v = std::max(Dot(in.fist - in.eye1, f1.up) - q.fist_v * dist1, 0.0f);
  const float inside = 1.0f - Smooth(0.7f, 0.95f, K1);
  auto curl = [&](float x, float y, float z, float back_in) {
    V3 p = in.fist + At(f1, x * K1 - off_h * back_in, y * K1 - off_v * back_in, z * K1);
    const V3 e = p - in.eye1;
    const float d = std::max(Dot(e, look1), 4.0f), h = Dot(e, f1.side), v = Dot(e, f1.up);
    p = p + f1.side * ((std::clamp(h, -q.curl_h * d, q.curl_h * d) - h) * back_in * inside);
    return p + f1.up * ((std::max(v, -q.curl_v * d) - v) * back_in * inside);
  };
  const V3 Q[7] = {in.fist - At(f1, 4.0f * K1, 1.0f * K1, 0.0f),
                   in.fist,
                   curl(q.q1x, q.q1y, q.q1z, 0.25f),
                   curl(q.q2x, q.q2y, q.q2z, 0.7f),
                   curl(q.q3x, q.q3y, q.q3z, 1.0f),
                   curl(q.q4x, q.q4y, q.q4z, 1.0f),
                   curl(q.q5x, q.q5y, q.q5z, 1.0f)};
  for (int i = 1; i < 5; ++i) {
    for (int k = 0; k < 12; ++k) {
      const float a = float(k) / 12.0f;
      path.Add(CatmullRom(Q[i - 1], Q[i], Q[i + 1], Q[i + 2], a), f1.up);
    }
  }
  {
    const V3 p0 = Q[5], p1 = back[nb - 1].p;
    const V3 t0 = Unit(Q[6] - Q[4]), t1 = Unit(back[nb - 2].p - back[nb - 1].p);
    const float gap = Length(p1 - p0);
    const V3 u1 = back[nb - 1].u;
    for (int k = 0; k < 48; ++k) {
      const float a = float(k) / 48.0f;
      const V3 p = Hermite(p0, t0 * (gap * 0.7f), p1, t1 * std::min(gap * 0.9f, 60.0f), a);
      path.Add(p, Unit(Mix({0, 1, 0}, u1, Smooth(0.75f, 1.0f, a)), u1));
    }
  }
  for (size_t i = nb; i-- > 0;) path.Add(back[i].p, back[i].u);
  const float neck_at = path.Total();             // the coil's end: the neck grows out of it
  {
    // the track goes on for the neck and the head
    float p2 = phi0, x2 = x0;
    const float r = q.radius * S2, pw = q.pitch * S2 / (2.0f * kPi);
    const float step = ds / std::sqrt(r * r + pw * pw);
    for (int i = 0; i < 60; ++i) {
      p2 += step;
      x2 += step * pw;
      const Turn p = coil(p2, x2, r);
      path.Add(p.p, p.u);
    }
  }

  // --- where the head's base is on it ---
  const float neck = q.neck * S;
  const float d_out = q.d_out * K1;
  const float d_slow = q.d_slow * K1 + 0.55f * std::sqrt(off_h * off_h + off_v * off_v);
  float head;
  if (t < q.t_out) {
    const float k = (t - q.t_on) / (q.t_out - q.t_on);
    head = -12.0f * S + (d_out + 12.0f * S) * k * (2.0f - k);
  } else if (t < q.t_slow) {
    head = d_out + (d_slow - d_out) * (t - q.t_out) / (q.t_slow - q.t_out);
  } else {
    const float full = neck_at + neck;
    const float arrive = std::max(full - q.d_arrive * near_k, d_slow + 10.0f);
    if (t < q.t_arrive) {
      const float k = (t - q.t_slow) / (q.t_arrive - q.t_slow);
      const float v0 = (d_slow - d_out) / (q.t_slow - q.t_out) * (q.t_arrive - q.t_slow) / (arrive - d_slow);
      head = d_slow + (arrive - d_slow) * (v0 * k + (1.0f - v0) * k * k * (2.0f - k));
    } else {
      const float k = Clamp01((t - q.t_arrive) / (q.t_wound - q.t_arrive));
      head = arrive + (full - arrive) * (1.0f - std::pow(1.0f - k, 1.7f));
    }
  }

  // --- the body along the path ---
  const V3 lead = f2.side;
  for (int i = 0; i < kStations; ++i) {
    const float s = head - float(i) * ds;
    const PathPoint p = path.Sample(s);
    const V3 d = path.Sample(s + 0.6f).p - path.Sample(std::max(s - 0.6f, 0.0f)).p;
    o.st[i].c = p.p;
    o.st[i].t = Unit(d, lead);
    o.st[i].u = p.u;
  }
  o.out = head / S;                               // arc of the station that is just leaving the fist
  o.taper = q.fist_taper;
  o.mouth = in.fist;

  // --- the neck and the head over the victim ---
  const float bite = Bite(q, t, in.hit_shift);
  if (wound > 0.0f) {
    const int n = std::min(int(q.neck / kStep), kStations - 2);
    const float sway = q.sway * std::sin(t * 0.35f) * (1.0f - bite);
    V3 H = O + At(f2, q.hx + q.bx * bite, q.hy + q.by * bite + sway, q.hz + q.bz * bite) * near_k;
    {
      // below the life bars (the air's camera looks past the victim's feet);
      // measured without the bite, so the bite keeps its way
      const V3 rest = O + At(f2, q.hx, q.hy, q.hz) * near_k - in.eye;
      const float over = Dot(rest, f2.up) - q.head_v * std::max(Dot(rest, f2.view * -1.0f), 1.0f);
      H = H - f2.up * std::clamp(over, 0.0f, q.head_drop * near_k);
      // right of the hit counter, whichever side Goku came from: the back of
      // the head, or its nose when it looks left
      const V3 right = Unit(Cross(f2.view * -1.0f, {0, 1, 0}), f2.side);
      const V3 nose = rest + Unit(At(f2, q.ax, q.ay, q.az)) * (9.0f * S);
      const float left = std::min(Dot(rest, right), Dot(nose, right) + 1.5f * S);
      const float hidden = -q.head_l * std::max(Dot(rest, f2.view * -1.0f), 1.0f) - left;
      H = H + right * std::clamp(hidden, 0.0f, q.head_drop * near_k);
    }
    const V3 look = Unit(At(f2, q.ax, q.ay + q.bay * bite, q.az));
    const Station root = o.st[n];
    // a Hermite curve as long as the neck is (its handles are fitted)
    float handle = q.neck * S;
    V3 c[65];
    for (int pass = 0; pass < 8; ++pass) {
      float sum = 0.0f;
      for (int k = 0; k <= 64; ++k) {
        c[k] = Hermite(H, look * -handle, root.c, root.t * -handle, float(k) / 64.0f);
        if (k) sum += Length(c[k] - c[k - 1]);
      }
      handle *= std::clamp(float(n) * ds / std::max(sum, 0.1f), 0.6f, 1.6f);
    }
    Path neck_path;
    const V3 u0 = Unit(f2.up - look * Dot(f2.up, look));
    for (int k = 0; k <= 64; ++k) {
      const float a = float(k) / 64.0f;
      neck_path.Add(c[k], Unit(Mix(u0, root.u, Smooth(0.15f, 1.0f, a)), u0));
    }
    const float fit = neck_path.Total() / (float(n) * ds);
    for (int i = 0; i < n; ++i) {
      const float s = float(i) * ds * fit;
      const PathPoint p = neck_path.Sample(s);
      const V3 d = neck_path.Sample(std::max(s - 0.4f, 0.0f)).p - neck_path.Sample(s + 0.4f).p;
      o.st[i].c = Mix(o.st[i].c, p.p, wound);
      o.st[i].t = Unit(Mix(o.st[i].t, Unit(d, look), wound), look);
      o.st[i].u = Unit(Mix(o.st[i].u, p.u, wound), p.u);
    }
  }
  for (int i = 0; i < kStations; ++i) {
    Station& s = o.st[i];
    s.u = Unit(s.u - s.t * Dot(s.u, s.t), f2.up);
  }

  o.halo = true;
  for (int i = 0; i < kStations && float(i) * kStep < o.out; ++i) {
    if (Length(o.st[i].c - in.eye) < q.halo * S) o.halo = false;
  }

  // --- the jaw ---
  const float roar = 1.0f - Smooth(q.t_slow, q.t_slow + 8.0f, t);
  const float ready = Smooth(q.t_arrive - 2.0f, q.t_arrive + 10.0f, t);
  float jaw = 14.0f + (q.roar - 14.0f) * roar * Smooth(q.t_on, q.t_out + 2.0f, t);
  jaw += (q.jaw_open - jaw) * ready;
  o.jaw = jaw + (q.jaw_shut - jaw) * std::min(1.0f, bite * 1.15f);
}

// A stored vertex (bind pose; zref = the body section it hangs on) -> world.
inline V3 Place(const Pose& o, V3 p, float zref, float jaw_weight) {
  if (jaw_weight > 0.0f) {
    const float a = (o.jaw - kJawBind) * 3.14159265f / 180.0f;
    const float c = std::cos(a), s = std::sin(a);
    const float y = p.y - kJawY, z = p.z - kJawZ;
    p.y += jaw_weight * (c * y - s * z - y);
    p.z += jaw_weight * (s * y + c * z - z);
  }
  float arc = std::max(kNeckZ - zref, 0.0f);
  float along = zref > kNeckZ ? p.z - kNeckZ : p.z - zref;
  float swell = 1.0f;
  if (o.out < 1e8f) {
    const float left = o.out - arc + std::max(zref - kNeckZ, 0.0f);   // how far out of the fist
    if (left <= 0.0f) return o.mouth;
    swell = o.taper > 0.0f ? std::min(1.0f, 0.12f + 0.88f * std::sqrt(left / o.taper)) : 1.0f;
  }
  const float at = std::min(arc / kStep, float(kStations) - 1.001f);
  const int i = int(at);
  const float k = at - float(i);
  const Station& a = o.st[i];
  const Station& b = o.st[i + 1];
  const V3 t = Unit(Mix(a.t, b.t, k), a.t);
  V3 u = Mix(a.u, b.u, k);
  u = Unit(u - t * Dot(u, t), a.u);
  const V3 x = Cross(u, t);
  return Mix(a.c, b.c, k) + (x * p.x + u * (p.y - kAxisY)) * (o.scale * swell) + t * (along * o.scale);
}

}  // namespace dragon_pose
