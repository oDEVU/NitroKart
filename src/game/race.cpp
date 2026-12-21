// race.cpp — race setup + per-tick simulation.
#include "race.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

void Race::init(uint64_t seed) {
  track = Track::build(Track::defaultControlPoints(), seed);
  reset();
}

void Race::reset() {
  state = 0;
  countdown = 3.0f;
  goFlash = 0.f;
  time = 0.f;
  input = {};

  // Item boxes back in play.
  for (auto& b : track.itemBoxes) {
    b.available = true;
    b.respawnT = 0.f;
  }

  // Grid: all karts at s=0, spread laterally across the road.
  const float lats[4] = {-4.5f, -1.5f, 1.5f, 4.5f};
  const char* names[4] = {"YOU", "COMET", "BLITZ", "VOLT"};
  // v2 palette ("vivid cartoon sunny"): saturated, bright, toy-like — the
  // kart-racer house style (Mario Kart / Crash references: vivid palette,
  // strong sunny daylight, NOT desaturated). The composite adds a small
  // saturation lift on top.
  const Vec4 cols[4] = {
      {0.85f, 0.22f, 0.18f, 1.f}, // player: vivid crimson
      {0.20f, 0.46f, 0.92f, 1.f}, // COMET: vivid blue
      {0.22f, 0.72f, 0.34f, 1.f}, // BLITZ: vivid green
      {0.95f, 0.72f, 0.22f, 1.f}, // VOLT: vivid amber
  };
  const float skills[4] = {1.00f, 0.90f, 0.84f, 0.78f};

  for (int i = 0; i < kKarts; i++) {
    karts[i].id = i;
    karts[i].name = names[i];
    karts[i].color = cols[i];
    karts[i].maxSpeed = 150.f / 3.6f; // 150 km/h top speed (HUD shows m/s * 3.6)
    karts[i].accel = 16.f;
    karts[i].brakeDecel = 27.f;
    karts[i].steerRate = 2.3f;
    karts[i].skill = skills[i];
    karts[i].reset(track, 0.f, lats[i]);
  }

  // AI controllers (karts 1..3). Player kart has no AI.
  const float aiSkills[3] = {0.90f, 0.84f, 0.78f};
  for (int i = 0; i < 3; i++) {
    ais[i].reset(aiSkills[i], 0xA111CEu + uint64_t(i) * 7919u);
  }

  itemRng = Rng(0x5EED1234);
  standings = {0, 1, 2, 3};
}

void Race::step(float dt) {
  if (state == 0) {
    countdown -= dt;
    if (countdown <= 0.f) {
      state = 1;
      time = 0.f;
      goFlash = 0.9f;
    }
    return;
  }
  if (state == 2) return; // race over: everything frozen for results

  goFlash = std::max(0.f, goFlash - dt);
  time += dt;
  track.updateItems(dt);

  // --- inputs ---
  karts[playerIdx].throttle = input.throttle;
  karts[playerIdx].brake = input.brake;
  karts[playerIdx].steer = input.steer;
  karts[playerIdx].drift = input.drift;
  for (int i = 1; i < kKarts; i++) {
    ais[i - 1].update(karts[i], track, time, karts[playerIdx].progress, kLaps);
  }

  // --- physics ---
  for (int i = 0; i < kKarts; i++) {
    karts[i].update(dt, track, time, kLaps);
  }

  // --- item boxes ---
  for (int i = 0; i < kKarts; i++) {
    int b = track.pickupItemBox(karts[i].pos, karts[i].progress, karts[i].lat);
    if (b >= 0) {
      track.itemBoxes[b].available = false;
      track.itemBoxes[b].respawnT = 5.0f;
      int item = int(itemRng.uniform() * 3.f); // 0 boost, 1 mega, 2 boo
      karts[i].lastItem = item;
      if (item == 0) {
        karts[i].boostTimer = std::max(karts[i].boostTimer, 1.2f);
      } else if (item == 1) {
        karts[i].boostTimer = std::max(karts[i].boostTimer, 2.6f);
      } else {
        // BOO: scare everyone else.
        for (int j = 0; j < kKarts; j++) {
          if (j != i) karts[j].slowTimer = std::max(karts[j].slowTimer, 3.0f);
        }
      }
    }
  }

  // --- kart-vs-kart collisions (soft push apart) ---
  // Hitbox radius: the baked kart is 2.19 x 1.43 m, so a 1.3 m radius (2.6 m
  // diameter — wider than the kart) made karts "collide" while visually far
  // apart. 0.8 m (1.6 m diameter) sits between width and length: bumps fire
  // when the karts actually touch.
  constexpr float kRad = 0.8f;
  for (int i = 0; i < kKarts; i++) {
    for (int j = i + 1; j < kKarts; j++) {
      Vec3 d = karts[j].pos - karts[i].pos;
      float dist2 = d.x * d.x + d.z * d.z;
      float r2 = (2.f * kRad) * (2.f * kRad);
      if (dist2 < r2 && dist2 > 1e-6f) {
        float dist = std::sqrt(dist2);
        float overlap = 2.f * kRad - dist;
        Vec3 n{d.x / dist, 0, d.z / dist};
        karts[i].pos = karts[i].pos - n * (overlap * 0.5f);
        karts[j].pos = karts[j].pos + n * (overlap * 0.5f);
        // Small speed penalty both ways (bumping is costly).
        karts[i].speed *= 0.88f;
        karts[j].speed *= 0.88f;
      }
    }
  }

  // --- standings ---
  {
    std::vector<int> order = {0, 1, 2, 3};
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      const Kart& ka = karts[a];
      const Kart& kb = karts[b];
      if (ka.finished && kb.finished) return ka.finishTime < kb.finishTime;
      if (ka.finished) return true;
      if (kb.finished) return false;
      if (ka.lapsDone != kb.lapsDone) return ka.lapsDone > kb.lapsDone;
      return ka.progress > kb.progress;
    });
    standings = order;
  }

  // --- race end: player crossed the finish line ---
  if (karts[playerIdx].finished) {
    state = 2;
  }
}

int Race::playerPosition() const {
  for (int i = 0; i < (int)standings.size(); i++) {
    if (standings[i] == playerIdx) return i + 1;
  }
  return 1;
}

} // namespace nk
