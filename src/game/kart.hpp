// kart.hpp — kart state + arcade physics (pure CPU, headless-testable).
#pragma once

#include "../math/math.hpp"
#include "track.hpp"
#include "physics.hpp"

namespace nk {

// B4: kart archetype ("class") — a stat tradeoff the player picks on the
// title screen. Each class trades top speed against acceleration, braking
// and steering agility, and carries a signature paint colour. The player
// drives the selected class; the three AI rivals take the other three, so
// the field always spans all four archetypes. Class 0 (SPRINT) matches the
// Kart default stats, so the headless --selftest physics scenarios are
// unaffected by this table.
struct KartClass {
  const char* name;   // display name (picker + results)
  const char* blurb;  // short punchy description (menu card)
  Vec4 color;         // signature paint colour
  float maxSpeedKmh;  // top speed (HUD shows km/h)
  float accel;        // engine accel (m/s^2)
  float brakeDecel;   // brake decel (m/s^2)
  float steerRate;    // rad/s steering authority at speed
};

// The four archetypes (table lives in kart.cpp).
const KartClass& kartClassAt(int i);
int kartClassCount();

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