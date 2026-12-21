// kart.cpp — arcade kart physics.
#include "kart.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

void Kart::reset(const Track& track, float startS, float lateral) {
  Vec3 c = track.pointAtS(startS);
  Vec3 t = track.tangentAtS(startS);
  Vec3 n{-t.z, 0, t.x};
  // pointAtS carries the road elevation — karts start on the road surface.
  pos = Vec3{c.x + n.x * lateral, c.y, c.z + n.z * lateral};
  yaw = std::atan2(t.z, t.x);
  progress = std::fmod(startS, track.totalLen);
  if (progress < 0) progress += track.totalLen;
  lapsDone = 0;
  finished = false;
  finishTime = 0;
  lapStartTime = 0;
  lastLap = 0;
  bestLap = 1e9f;
  speed = 0;
  throttle = brake = steer = 0;
  boostTimer = slowTimer = driftCharge = respawnLock = 0;
  drifting = false;
  driftSlip = 0;
  driftDir = 0;
  lastItem = -1;
  lat = lateral;
}

void Kart::update(float dt, const Track& track, float raceTime, int targetLaps) {
  constexpr float kReverseMax = 6.f; // m/s backwards
  // --- timers ---
  boostTimer = std::max(0.f, boostTimer - dt);
  slowTimer = std::max(0.f, slowTimer - dt);
  if (respawnLock > 0) {
    respawnLock -= dt;
    throttle = brake = steer = 0;
  }

  // --- track context (before moving) ---
  int ni = track.nearestIndex(pos);
  lat = track.lateralDistance(pos, ni);
  bool offroad = lat > track.halfWidth + 0.9f;

  // --- effective speed limit ---
  float maxS = maxSpeed * skill;
  if (boostTimer > 0) maxS *= 1.38f;
  if (slowTimer > 0) maxS *= 0.72f;
  if (offroad) maxS *= 0.55f;

  // --- throttle / brake ---
  if (throttle > 0) {
    float a = accel * (boostTimer > 0 ? 1.45f : 1.f) * (offroad ? 0.6f : 1.f);
    speed += a * throttle * dt;
  }
  if (brake > 0) {
    if (speed > 0.f) {
      // Braking decelerates toward a stop, never past it.
      speed = std::max(0.f, speed - brakeDecel * brake * dt);
    } else {
      // Holding brake while stopped (or reversing): slowly reverse.
      speed -= 9.f * brake * dt;
      speed = std::max(speed, -kReverseMax);
    }
  }
  // coast drag when neither pressed
  if (throttle <= 0 && brake <= 0) {
    float drag = offroad ? 1.7f : 0.55f;
    speed *= std::max(0.f, 1.f - drag * dt);
    if (std::fabs(speed) < 0.4f) speed = 0;
  }
  // clamp
  speed = std::clamp(speed, -kReverseMax, maxS);

  // --- drift (arcade slide + charge) ---
  // Dedicated button (Shift). Entry needs speed; the slide direction locks
  // to the steer sign at entry — the kart slides OUTWARD of the turn while
  // the nose points sharper (Mario-Kart-style drift feel). Charge builds
  // while drifting; releasing past 0.7 s fires a mini-turbo scaled by the
  // charge. Drifting replaces braking (no brake penalty).
  bool wantDrift = drift > 0.5f && std::fabs(speed) > 0.45f * maxS;
  if (wantDrift && !drifting) {
    drifting = true;
    driftDir = (steer >= 0.f) ? 1 : -1;
    driftCharge = 0.f;
    driftSlip = 0.f;
  } else if (drifting && (drift <= 0.5f || std::fabs(speed) < 0.30f * maxS)) {
    // released (or spun down): cash the charge
    if (driftCharge >= 0.7f) {
      boostTimer = std::max(boostTimer, 0.45f + driftCharge * 0.45f);
    }
    drifting = false;
    driftCharge = 0.f;
    driftSlip = 0.f;
    driftDir = 0;
  } else if (drifting) {
    driftCharge = std::min(driftCharge + dt, 2.6f);
    // slide ramps smoothly toward ~30% of speed
    driftSlip += (0.30f * std::fabs(speed) - driftSlip) * std::min(1.f, 4.f * dt);
  }

  // --- steering ---
  float authority = std::clamp(std::fabs(speed) / 10.f, 0.f, 1.f);
  if (speed < 0) authority = -authority;
  // drifting bites harder: the slide needs sharper steering to hold the arc
  yaw += steer * steerRate * (drifting ? 1.45f : 1.f) * authority * dt;
  yaw = normalizeAngle(yaw);

  // --- move ---
  Vec3 f = forward();
  pos += f * (speed * dt);
  if (drifting && driftSlip > 0.f) {
    // slide outward of the turn (lat = +90° of heading; driftDir locks the
    // steer sign at entry, so the slide always opposes the turn centre)
    Vec3 lat{-f.z, 0.f, f.x};
    pos += lat * (-driftDir) * (driftSlip * dt);
  }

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

  // --- ride the road ---
  // Visual elevation follows the track's elevation profile: on the road the
  // kart rides roadY(progress); past the curb it blends to terrain height.
  // Physics stays on the flat XZ plane (laps use `progress`); only pos.y
  // changes, so nothing else in the sim is affected.
  pos.y = track.surfaceHeight(pos, progress, lat);

  // --- respawn if way off track ---
  if (lat > track.halfWidth + 9.f) {
    Vec3 rp = track.pointAtS(progress);
    Vec3 t = track.tangentAtS(progress);
    pos = rp; // on the road surface, at road elevation
    yaw = std::atan2(t.z, t.x);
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