// kart.hpp — kart state + arcade physics (pure CPU, headless-testable).
#pragma once

#include "../math/math.hpp"
#include "track.hpp"
#include "physics.hpp"

namespace nk {

// Kart state = physics::RigidState (pos/vel/yaw/yawRate — a real velocity
// vector, not a scalar stepped along the heading) + race bookkeeping.
// `speed` is a DERIVED readout (signed longitudinal velocity) refreshed
// each tick for the HUD/AI/selftest.
struct Kart : physics::RigidState {
  int id = 0;
  const char* name = "";
  Vec4 color{1, 1, 1, 1};

  // --- state ---
  // pos / yaw / vel / yawRate: inherited from physics::RigidState.
  float speed = 0; // derived: signed m/s along heading (negative = reversing)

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
  int driftDir = 0;     // informational: steer sign locked at drift entry
  float driftSlip = 0;  // derived: |lateral velocity| (the emergent slide)
  float respawnLock = 0; // controls disabled after respawn
  int lastItem = -1;     // 0 boost, 1 mega, 2 boo (for HUD flash)

  // --- tuning (fed into physics::Tuning each tick) ---
  // NOTE: the headless --selftest constructs karts from these defaults,
  // so they must stay in sync with Race::reset().
  float maxSpeed = 150.f / 3.6f; // 150 km/h top speed
  float accel = 16.f;            // engine accel (m/s^2)
  float brakeDecel = 27.f;       // brake decel (m/s^2)
  float steerRate = 2.3f;        // rad/s at >= 10 m/s
  float skill = 1.f;             // AI: scales maxSpeed

  Vec3 forward() const { return {std::cos(yaw), 0, std::sin(yaw)}; }

  // Places the kart on the grid at arc-length `startS`, lateral offset.
  void reset(const Track& track, float startS, float lateral);

  // One physics tick. `raceTime` for lap times, `targetLaps` to finish.
  void update(float dt, const Track& track, float raceTime, int targetLaps);
};

} // namespace nk