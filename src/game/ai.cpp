// ai.cpp — lookahead racing-line AI.
#include "ai.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

void AIController::reset(float baseSkill, uint64_t seed) {
  this->baseSkill = baseSkill;
  Rng rng(seed);
  wobblePhase = rng.range(0.f, 2.f * kPi);
  wobbleFreq = rng.range(0.6f, 1.3f);
  wobbleAmp = rng.range(1.6f, 3.4f);
}

void AIController::update(Kart& k, const Track& tr, float raceTime,
                          float playerProgress, int targetLaps) {
  (void)targetLaps; // karts finish internally; AI just coasts afterwards
  if (k.finished) {
    // Coast to a stop after finishing (no brake: it would engage reverse).
    k.throttle = 0;
    k.brake = 0;
    k.steer = 0;
    return;
  }

  // Rubber band: drift skill toward the player's pace (playtest-3: "AI cars
  // are slow" — the old ±10% band was too timid). ±20% now: karts well
  // behind the player speed up, karts ahead ease off, bounded.
  float gap = playerProgress - k.progress; // > 0: player ahead
  float rubber = std::clamp(gap / 220.f, -1.f, 1.f) * 0.20f;
  k.skill = baseSkill * (1.f + rubber);

  // Lookahead target on the centerline, with a mild lateral wander so
  // karts don't all drive the exact same line.
  float look = std::clamp(8.f + std::fabs(k.speed) * 1.1f, 10.f, 42.f);
  float ts = k.progress + look;
  Vec3 c = tr.pointAtS(ts);
  Vec3 t = tr.tangentAtS(ts);
  Vec3 n{-t.z, 0, t.x};
  float lat = wobbleAmp * std::sin(raceTime * wobbleFreq + wobblePhase);
  Vec3 target = c + n * lat;

  Vec3 toTarget = target - k.pos;
  float desired = std::atan2(toTarget.z, toTarget.x);
  float err = normalizeAngle(desired - k.yaw);

  k.steer = std::clamp(err * 2.4f, -1.f, 1.f);
  k.throttle = 1.f;

  float maxS = 26.f * k.skill;
  // Brake into sharp corners when carrying too much speed. Tire scrub now
  // bleeds speed in turns (playtest-3: braking should matter), so the AI
  // brakes a touch earlier and harder to keep its lap pace competitive.
  k.brake = (std::fabs(err) > 0.45f && std::fabs(k.speed) > 0.55f * maxS)
                ? 0.7f
                : 0.f;
}

} // namespace nk
