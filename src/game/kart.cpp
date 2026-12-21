// kart.cpp — arcade kart physics: force/impulse core (see physics.hpp).
//
// The old model was kinematic: a scalar speed stepped along the heading,
// drift "slide" scripted as a positional offset, no tire grip, no inertia.
// This is a real rigid-body integration: velocity is a vector accelerated
// by engine/brake/grip/drag forces; the heading rotates independently; the
// centrifugal frame term + reduced drift grip make slides EMERGENT; and
// vertical stays a visual surface-follow (no jumps in the game — a
// suspension spring would lag ~0.9 m above the road on the steepest
// slopes).
#include "kart.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

// B4: the four kart archetypes. Stat tradeoffs are deliberately mild (all
// within ~±15% of the balanced baseline) so no class breaks the physics
// invariants or runs away at speed — the point is a felt tradeoff, not a
// broken kart. Colours match the v2 vivid palette (crimson/blue/green/
// amber) so the field stays distinct however the player picks.
static const KartClass kKartClasses[] = {
    {"SPRINT",    "Balanced all-rounder",     {0.85f, 0.22f, 0.18f, 1}, 150.f, 16.f, 27.f, 2.3f},
    {"SPEEDSTER", "Top speed, slow launch",   {0.95f, 0.72f, 0.22f, 1}, 165.f, 11.f, 21.f, 2.1f},
    {"LAUNCHER",  "Quick off the line",       {0.20f, 0.46f, 0.92f, 1}, 130.f, 24.f, 32.f, 2.6f},
    {"HANDLER",   "Agile in the corners",     {0.22f, 0.72f, 0.34f, 1}, 144.f, 15.f, 25.f, 2.9f},
};

const KartClass& kartClassAt(int i) {
  int n = (int)(sizeof(kKartClasses) / sizeof(kKartClasses[0]));
  return kKartClasses[std::clamp(i, 0, n - 1)];
}

int kartClassCount() {
  return (int)(sizeof(kKartClasses) / sizeof(kKartClasses[0]));
}

void Kart::reset(const Track& track, float startS, float lateral) {
  Vec3 c = track.pointAtS(startS);
  Vec3 t = track.tangentAtS(startS);
  Vec3 n{-t.z, 0, t.x};
  // pointAtS carries the road elevation — karts start on the road surface.
  pos = Vec3{c.x + n.x * lateral, c.y, c.z + n.z * lateral};
  yaw = std::atan2(t.z, t.x);
  vel = Vec3{0, 0, 0};
  yawRate = 0.f;
  progress = std::fmod(startS, track.totalLen);
  if (progress < 0) progress += track.totalLen;
  lapsDone = 0;
  finished = false;
  finishTime = 0;
  lapStartTime = 0;
  lastLap = 0;
  bestLap = 1e9f;
  speed = 0;
  throttle = brake = steer = drift = 0;
  boostTimer = slowTimer = driftCharge = respawnLock = 0;
  drifting = false;
  driftSlip = 0;
  driftDir = 0;
  lastItem = -1;
  lat = lateral;
}

void Kart::update(float dt, const Track& track, float raceTime, int targetLaps) {
  // --- timers ---
  boostTimer = std::max(0.f, boostTimer - dt);
  slowTimer = std::max(0.f, slowTimer - dt);
  if (respawnLock > 0) {
    respawnLock -= dt;
    throttle = brake = steer = drift = 0;
  }

  // --- track context (before moving) ---
  int ni = track.nearestIndex(pos);
  lat = track.lateralDistance(pos, ni);
  bool offroad = lat > track.halfWidth + 0.9f;

  // --- effective speed limit (boost/slow/offroad modifiers, as before) ---
  float maxS = maxSpeed * skill;
  if (boostTimer > 0) maxS *= 1.38f;
  if (slowTimer > 0) maxS *= 0.72f;
  if (offroad) maxS *= 0.55f;

  // --- drift state machine (charge/cash rules unchanged). The slide is no
  // longer scripted: reduced grip + the centrifugal frame term in
  // stepVehicle make the kart slide outward of the turn on its own while
  // the nose bites harder (driftBite).
  bool wantDrift = drift > 0.5f && std::fabs(speed) > 0.45f * maxS;
  if (wantDrift && !drifting) {
    drifting = true;
    driftDir = (steer >= 0.f) ? 1 : -1;
    driftCharge = 0.f;
  } else if (drifting && (drift <= 0.5f || std::fabs(speed) < 0.30f * maxS)) {
    // released (or spun down): cash the charge
    if (driftCharge >= 0.7f) {
      boostTimer = std::max(boostTimer, 0.45f + driftCharge * 0.45f);
    }
    drifting = false;
    driftCharge = 0.f;
    driftDir = 0;
  } else if (drifting) {
    driftCharge = std::min(driftCharge + dt, 2.6f);
  }

  // --- physics tick: forces -> velocity vector -> position ---
  physics::Tuning tune;
  // Skill scales acceleration too, not just the top-speed cap: the AI's
  // rubber band (ai.cpp) then tunes BOTH speed and accel like classic NFS
  // catch-up logic (docs/INSPIRATION.md §1). Player skill = 1.0 -> no-op.
  tune.accelF = accel * skill;
  tune.brakeF = brakeDecel;
  tune.steerRate = steerRate;
  physics::Forces f;
  f.throttle = throttle;
  f.brake = brake;
  f.steer = steer;
  f.drifting = drifting;
  f.accelMul = (boostTimer > 0 ? 1.45f : 1.f) * (offroad ? 0.6f : 1.f);
  f.dragLin = offroad ? 1.7f : 0.55f;
  f.gripMul = (drifting ? tune.driftGripMul : 1.f) * (offroad ? 0.6f : 1.f);
  f.maxSpeed = maxS;
  physics::stepVehicle(*this, f, tune, dt);

  // --- derived readouts (HUD / AI / selftest read `speed`) ---
  speed = std::clamp(longSpeed(), -tune.reverseMax, maxS);
  driftSlip = std::fabs(latSpeed());

  // --- project progress + lap logic (progress is continuous, unwrapped) ---
  float newS = track.projectProgress(pos, progress);
  int lapNow = int(std::floor(newS / track.totalLen));
  if (lapNow < 0) lapNow = 0; // never "negative laps" (pre-start wiggle / undo)
  if (lapNow > lapsDone) {
    // Crossed the start line forwards.
    lapsDone = lapNow;
    lastLap = raceTime - lapStartTime;
    lapStartTime = raceTime;
    if (lastLap > 0.5f && lastLap < bestLap) bestLap = lastLap;
    if (lapsDone >= targetLaps && !finished) {
      finished = true;
      finishTime = raceTime;
    }
  } else if (lapNow < lapsDone) {
    // Crossed backwards: undo.
    lapsDone = lapNow;
    lapStartTime = raceTime;
  }
  progress = newS;

  // --- boost pads ---
  int ni2 = track.nearestIndex(pos);
  lat = track.lateralDistance(pos, ni2);
  if (track.onBoostPad(progress, lat) && boostTimer < 0.9f) {
    boostTimer = std::max(boostTimer, 1.15f);
  }

  // --- ride the road (visual elevation; physics stays on the XZ plane) ---
  pos.y = track.surfaceHeight(pos, progress, lat);

  // --- respawn if way off track ---
  if (lat > track.halfWidth + 9.f) {
    Vec3 rp = track.pointAtS(progress);
    Vec3 t = track.tangentAtS(progress);
    pos = rp; // on the road surface, at road elevation
    yaw = std::atan2(t.z, t.x);
    vel = Vec3{0, 0, 0};
    yawRate = 0.f;
    speed = 0;
    boostTimer = 0;
    driftCharge = 0;
    drifting = false;
    driftSlip = 0;
    driftDir = 0;
    respawnLock = 0.7f;
  }
}

} // namespace nk