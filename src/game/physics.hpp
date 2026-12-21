// physics.hpp — arcade kart physics core (force/impulse based).
//
// This replaces the old kinematic model — scalar speed stepped along the
// heading, drift "slide" scripted as a positional offset, collisions as
// positional teleports — with a real rigid-body integration:
//
//   * Velocity is a VECTOR. Forces (engine, brake, tire grip, drag)
//     accelerate it; position integrates velocity. Nothing teleports.
//   * The heading rotates at yawRate, but the velocity vector evolves in
//     the rotating body frame WITH the frame-rotation (centrifugal) terms
//     — the textbook vehicle-dynamics formulation. This is what makes
//     drift slides EMERGENT: grip drops while drifting, so the velocity
//     vector keeps pointing along the old heading while the nose bites
//     into the turn, and the kart slides outward of the corner on its own.
//   * Lateral tire grip is a stiff spring-damper on lateral velocity
//     (rate gripStiff [1/s] × grip multiplier): high grip in normal
//     driving (velocity tracks heading within ~30 ms), low grip while
//     drifting (a visible slide with a ~120 ms time constant).
//   * Kart-vs-kart collisions are impulse-based: momentum exchange along
//     the contact normal (restitution) + tangential friction. Equal and
//     opposite impulses conserve total momentum exactly.
//
// Vertical motion stays a visual surface-follow (the game has no jumps and
// the road elevation is a smooth profile; a suspension spring would lag
// ~0.9 m above the road on the steepest slopes, so pos.y is snapped to
// surfaceHeight and vel stays in the XZ plane).
//
// Pure CPU, dependency-free, deterministic — runs headless in --selftest.

#pragma once

#include "../math/math.hpp"
#include <cmath>
#include <algorithm>

namespace nk::physics {

// One arcade kart body. vel is world-frame (XZ motion); pos.y is the visual
// surface height managed by the caller (Kart::update).
struct RigidState {
  Vec3 pos{0, 0, 0};
  Vec3 vel{0, 0, 0};   // m/s, world frame (y component unused)
  float yaw = 0;       // heading (rad, XZ plane)
  float yawRate = 0;   // rad/s

  Vec3 heading() const { return {std::cos(yaw), 0.f, std::sin(yaw)}; }
  Vec3 lateral() const { return {-std::sin(yaw), 0.f, std::cos(yaw)}; }
  // Signed speed along / across the heading.
  float longSpeed() const { return vel.dot(heading()); }
  float latSpeed() const { return vel.dot(lateral()); }
};

// Tunable constants (all force magnitudes are accelerations; kart mass = 1).
struct Tuning {
  // --- longitudinal ---
  float accelF = 16.f;        // engine accel at throttle=1 (m/s^2)
  float brakeF = 27.f;        // brake decel
  float reverseF = 9.f;       // reverse accel while stopped & braking
  float reverseMax = 6.f;     // m/s backwards cap
  // --- tire grip ---
  float gripStiff = 30.f;     // lateral-velocity spring rate (1/s)
  float driftGripMul = 0.28f; // grip multiplier while drifting
  // --- steering ---
  float steerRate = 2.3f;     // rad/s at steerAuthoritySpeed
  float steerAuthoritySpeed = 10.f; // m/s for full steering authority
  float driftBite = 1.3f;     // yaw-rate multiplier while drifting
  float maxSlipFrac = 0.45;   // spin guard: |lat| <= frac*|long| + 1 (m/s)
  // Tire scrub while steering: cornering bleeds speed proportional to steer
  // input and speed (quadratic ramp to full by 16 m/s — biting at ORDINARY
  // corner speeds, not just top speed; playtest: "steering scrub not
  // working"). At full steer >= 16 m/s the scrub OUTWEIGHS engine accel
  // (16), so flat-out-ing a corner bleeds speed and the player must brake
  // or drift into turns. Drifting keeps bite (the slide is the point):
  // scrub is cut while drifting, making drift the fast cornering tool.
  float steerScrub = 22.f;    // m/s^2 at full steer, >= 16 m/s
  float driftScrubCut = 0.55f; // scrub * (1 - cut) while drifting
  // --- collisions ---
  // Near-elastic bounce: "racing games are about speed" — karts rebound off
  // each other instead of killing each other's speed. restitution 0.9 keeps
  // ~90% of speed magnitude (directions reverse); tangential scrub is
  // minimal (0.05) so grazing contacts don't drag speed down.
  float restitution = 0.9f;   // bounce factor on contact
  float collideFriction = 0.05f; // tangential relative velocity removed
};

// Per-tick force inputs (multipliers are computed by the caller from
// boost/slow/offroad/drift state — same modifiers as the old model).
struct Forces {
  float throttle = 0, brake = 0, steer = 0;
  bool drifting = false;
  float accelMul = 1.f;   // engine force multiplier (boost 1.45, offroad 0.6)
  float dragLin = 0.55f;  // coast drag rate (1/s; offroad 1.7)
  float gripMul = 1.f;    // tire grip multiplier (drift 0.28, offroad 0.6)
  float maxSpeed = 41.67f; // top speed (m/s), boost/offroad-scaled
};

// One physics tick (semi-implicit Euler). Order matters:
//   1. yawRate from steering input (speed-scaled authority, drift bite);
//      yaw advances by yawRate*dt.
//   2. Decompose velocity into the instantaneous (post-update) heading
//      frame and integrate the body-frame components with the
//      frame-rotation terms:
//        d(long)/dt = a_long + yawRate * lat      (frame rotation)
//        d(lat)/dt  = a_lat  - yawRate * long     (centrifugal slide)
//      where a_lat = -gripStiff * gripMul * lat is the tire grip spring.
//   3. Rebuild the world velocity in that same frame, clamp, integrate
//      position. (Decomposing/rebuilding in the instantaneous frame vs
//      the pre-update frame differs only at O(dt^2) per tick — the grip
//      spring is what slowly turns the velocity vector toward the nose;
//      the centrifugal term is what makes it lag outward while drifting.)
inline void stepVehicle(RigidState& s, const Forces& f, const Tuning& t,
                        float dt) {
  // --- steering ---
  float authority =
      std::clamp(std::fabs(s.longSpeed()) / t.steerAuthoritySpeed, 0.f, 1.f);
  if (s.longSpeed() < 0.f) authority = -authority; // reverse: steering inverts
  s.yawRate = f.steer * t.steerRate * (f.drifting ? t.driftBite : 1.f) * authority;
  s.yaw = normalizeAngle(s.yaw + s.yawRate * dt);

  // --- decompose velocity in the current (old) heading frame ---
  Vec3 h = s.heading(), l = s.lateral();
  float vLong = s.vel.dot(h);
  float vLat = s.vel.dot(l);

  // --- longitudinal acceleration ---
  float aLong = 0.f;
  if (f.throttle > 0.f && vLong < f.maxSpeed) {
    aLong += t.accelF * f.throttle * f.accelMul;
  }
  if (f.brake > 0.f) {
    if (vLong > 0.25f) aLong -= t.brakeF * f.brake;   // braking, no stop-overshoot
    else aLong -= t.reverseF * f.brake;               // stopped & braking -> reverse
  }
  if (f.throttle <= 0.f && f.brake <= 0.f) {
    aLong -= f.dragLin * vLong; // coast drag (linear, both directions)
  }
  // Tire scrub while steering (see Tuning::steerScrub): cornering costs
  // speed so braking/drift matter; cut while drifting.
  float speedFrac = std::clamp(std::fabs(vLong) / 16.f, 0.f, 1.f);
  aLong -= t.steerScrub * std::fabs(f.steer) * speedFrac * speedFrac *
            (f.drifting ? (1.f - t.driftScrubCut) : 1.f);

  // --- lateral: tire grip spring + centrifugal frame term ---
  float g = t.gripStiff * f.gripMul;
  float aLat = -g * vLat;

  float newLong = vLong + (aLong + s.yawRate * vLat) * dt;
  float newLat = vLat + (aLat - s.yawRate * vLong) * dt;

  // Spin guard + arcade top-speed clamp.
  float maxLat = t.maxSlipFrac * std::fabs(newLong) + 1.f;
  newLat = std::clamp(newLat, -maxLat, maxLat);
  newLong = std::clamp(newLong, -t.reverseMax, f.maxSpeed);

  // Rebuild world velocity in the OLD frame (inertial direction kept).
  s.vel = h * newLong + l * newLat;

  // --- integrate position ---
  s.pos = s.pos + s.vel * dt;
}

// Impulse collision between two karts modelled as circles of radius r in
// the XZ plane (equal mass). Approach -> normal impulse with restitution
// (momentum exchange, exactly equal and opposite) + tangential friction
// damping; plus a small positional de-overlap so karts never stick inside
// each other. Velocities only — no teleports.
inline void collideKarts(RigidState& a, RigidState& b, float r, const Tuning& t) {
  Vec3 d{b.pos.x - a.pos.x, 0.f, b.pos.z - a.pos.z};
  float dist2 = d.x * d.x + d.z * d.z;
  float r2 = (2.f * r) * (2.f * r);
  if (dist2 >= r2 || dist2 < 1e-8f) return;
  float dist = std::sqrt(dist2);
  Vec3 n{d.x / dist, 0.f, d.z / dist};
  float overlap = 2.f * r - dist;

  Vec3 vRel = b.vel - a.vel;
  float vRelN = vRel.dot(n); // < 0 => approaching
  if (vRelN < 0.f) {
    float j = -(1.f + t.restitution) * vRelN * 0.5f; // equal mass
    a.vel = a.vel - n * j;
    b.vel = b.vel + n * j;
    // Tangential friction: bleed a fraction of the relative tangential
    // velocity (scrubbing along the contact, equal and opposite).
    Vec3 vT = vRel - n * vRelN;
    a.vel = a.vel + vT * (t.collideFriction * 0.5f);
    b.vel = b.vel - vT * (t.collideFriction * 0.5f);
  }
  // Keep karts from sitting inside each other between frames.
  a.pos = a.pos - n * (overlap * 0.15f);
  b.pos = b.pos + n * (overlap * 0.15f);
}

} // namespace nk::physics