// The Super Saiyan 4 tail's own motion on top of its keyed clips
// (burstlimit_tail.cpp). Plain math, so the preview tool builds the same code.
//
// The clips (Infinite World's) say where the tail wants to be. Each part
// follows with a delay that grows to the tip, sways slowly while its clip
// stands still, and never goes below the ground.
#pragma once

#include <algorithm>
#include <cmath>

namespace tail_pose {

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
inline V3 Unit(V3 a, V3 fallback) {
  const float n = Length(a);
  return n > 1e-5f ? a * (1.0f / n) : fallback;
}
// `v` turned by `angle` about the unit vector `k`.
inline V3 Turn(V3 v, V3 k, float angle) {
  const float c = std::cos(angle), s = std::sin(angle);
  return v * c + Cross(k, v) * s + k * (Dot(k, v) * (1.0f - c));
}
inline float Angle(V3 a, V3 b) { return std::atan2(Length(Cross(a, b)), Dot(a, b)); }
// From `a` toward `b` by `k` of the angle between them (unit vectors).
inline V3 Toward(V3 a, V3 b, float k) {
  const V3 n = Cross(a, b);
  const float l = Length(n);
  if (l < 1e-5f) return k >= 0.5f ? b : a;
  return Turn(a, n * (1.0f / l), Angle(a, b) * k);
}

constexpr int kParts = 5;
constexpr float kDegree = 3.14159265f / 180.0f;
// The tip in the last joint's own axes (bind pose).
constexpr V3 kTip{1.2552f, -1.2634f, -0.8161f};
constexpr float kFollow[kParts] = {0.80f, 0.66f, 0.55f, 0.47f, 0.40f};       // share of the way per tick
constexpr float kBehind[kParts] = {14.0f, 24.0f, 34.0f, 44.0f, 52.0f};       // most degrees behind the clip
constexpr float kSway[kParts] = {2.5f, 6.0f, 10.0f, 15.0f, 20.0f};           // degrees while the clip stands still
constexpr float kRadius = 0.38f;

// A joint's world matrix as the game has it: row vectors, row 3 = place.
struct Joint {
  V3 row[3];
  V3 at;
};

struct State {
  bool set = false;
  V3 key[kParts];      // the clip's directions, last tick
  V3 now[kParts];      // ours
  V3 root;
  float calm = 0.0f;   // ticks for which the clip has stood still
  float sway = 0.0f;   // 0..1
  float time = 0.0f;
};

// joint[0..4] = the tail's world matrices, changed in place; floor = the
// ground's height; feel = 1 (0 = only the ground).
inline void Step(State& s, Joint* joint, float floor, float feel) {
  V3 place[kParts + 1], key[kParts];
  float length[kParts];
  for (int i = 0; i < kParts; ++i) place[i] = joint[i].at;
  const Joint& last = joint[kParts - 1];
  place[kParts] = last.at + last.row[0] * kTip.x + last.row[1] * kTip.y + last.row[2] * kTip.z;
  for (int i = 0; i < kParts; ++i) {
    key[i] = place[i + 1] - place[i];
    length[i] = Length(key[i]);
    if (!(length[i] > 1e-3f)) {
      s.set = false;
      return;
    }
    key[i] = key[i] * (1.0f / length[i]);
  }
  if (!s.set || Length(place[0] - s.root) > 25.0f) {
    s = State();
    for (int i = 0; i < kParts; ++i) s.key[i] = s.now[i] = key[i];
  }
  float moved = Length(place[0] - s.root) * 0.05f;
  for (int i = 0; i < kParts; ++i) moved = std::max(moved, Angle(s.key[i], key[i]));
  s.calm = moved < 0.35f * kDegree ? std::min(s.calm + 1.0f, 60.0f) : std::max(s.calm - 3.0f, 0.0f);
  const float want = s.calm > 8.0f ? 1.0f : 0.0f;
  s.sway += (want - s.sway) * (want > s.sway ? 0.05f : 0.12f);
  s.time += 1.0f;
  s.root = place[0];

  V3 at = place[0];
  for (int i = 0; i < kParts; ++i) {
    V3 goal = key[i];
    if (s.sway > 0.002f) {
      const float a = s.time * 0.052f - float(i) * 0.75f;      // about two seconds
      const V3 side = Unit(Cross({0, 1, 0}, goal), {1, 0, 0});
      goal = Turn(goal, {0, 1, 0}, kSway[i] * kDegree * s.sway * feel * std::sin(a));
      goal = Turn(goal, side, kSway[i] * 0.45f * kDegree * s.sway * feel * std::sin(a * 1.37f + 1.1f));
    }
    // half of the clip's own turn at once: the tail stays with the body
    const V3 carried = Toward(s.now[i], Unit(s.now[i] + key[i] - s.key[i], s.now[i]), 0.5f);
    const float behind = Angle(carried, goal);
    const float most = kBehind[i] * kDegree;
    float k = 1.0f - (1.0f - kFollow[i]) * feel;
    if (behind * (1.0f - k) > most) k = 1.0f - most / behind;
    V3 d = Toward(carried, goal, k);
    // the ground: the part's end stays a tail's radius above it
    const float low = floor + kRadius;
    if (at.y + d.y * length[i] < low) {
      const float y = std::clamp((low - at.y) / length[i], -0.95f, 0.95f);
      const V3 flat = Unit({d.x, 0, d.z}, Unit({key[0].x, 0, key[0].z}, {1, 0, 0}));
      const float h = std::sqrt(1.0f - y * y);
      d = {flat.x * h, y, flat.z * h};
    }
    s.key[i] = key[i];
    s.now[i] = d;
    const V3 axis = Cross(key[i], d);
    const float l = Length(axis);
    if (l > 1e-6f) {
      const V3 n = axis * (1.0f / l);
      const float a = Angle(key[i], d);
      for (V3& row : joint[i].row) row = Turn(row, n, a);
    }
    joint[i].at = at;
    at = at + d * length[i];
  }
  s.set = true;
}

}  // namespace tail_pose
