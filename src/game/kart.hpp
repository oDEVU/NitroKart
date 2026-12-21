// kart.hpp — kart state + arcade physics (pure CPU, headless-testable).
#pragma once

#include "../math/math.hpp"
#include "track.hpp"

namespace nk {

struct Kart {
  int id = 0;
  const char* name = "";
  Vec4 color{1, 1, 1, 1};

  // --- state ---
  Vec3 pos{0, 0, 0};
  float yaw = 0;
  float speed = 0; // m/s along heading (negative = reversing)

  // --- input (set each tick by player input or AI) ---
  float throttle = 0, brake = 0, steer = 0, drift = 0;

  // --- race progress ---
  float progress = 0; // continuous arc-length position on the centerline
  int lapsDone = 0;
  bool finished = false;
  float finishTime = 0;
  float lapStartTime = 0;
  float lastLap = 0;
  float bestLap = 1e9f;
  float lat = 0; // lateral distance from centerline (updated in update())

  // --- effects ---
  float boostTimer = 0;
  float slowTimer = 0;   // from BOO item
  float driftCharge = 0;
  bool drifting = false;
  int driftDir = 0;   // slide side, locked at drift entry (steer sign)
  float driftSlip = 0; // current outward slide speed (m/s)
  float respawnLock = 0; // controls disabled after respawn
  int lastItem = -1;     // 0 boost, 1 mega, 2 boo (for HUD flash)

  // --- tuning ---
  // NOTE: the headless --selftest constructs karts from these defaults,
  // so they must stay in sync with Race::reset().
  float maxSpeed = 150.f / 3.6f; // 150 km/h top speed
  float accel = 16.f;
  float brakeDecel = 27.f;
  float steerRate = 2.3f; // rad/s at >= 10 m/s
  float skill = 1.f;      // AI: scales maxSpeed

  Vec3 forward() const { return {std::cos(yaw), 0, std::sin(yaw)}; }

  // Places the kart on the grid at arc-length `startS`, lateral offset.
  void reset(const Track& track, float startS, float lateral);

  // One physics tick. `raceTime` for lap times, `targetLaps` to finish.
  void update(float dt, const Track& track, float raceTime, int targetLaps);
};

} // namespace nk