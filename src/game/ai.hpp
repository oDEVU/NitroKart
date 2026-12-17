// ai.hpp — per-kart AI driver (pure CPU, headless-testable).
#pragma once

#include "kart.hpp"
#include "track.hpp"

namespace nk {

class AIController {
public:
  // baseSkill: 0.78..0.92 scales the kart's effective top speed.
  void reset(float baseSkill, uint64_t seed);

  // Drive the kart: sets throttle/brake/steer and adjusts `k.skill`
  // (rubber-band toward the player). `playerProgress` is the player's
  // continuous arc-length position.
  void update(Kart& k, const Track& tr, float raceTime,
              float playerProgress, int targetLaps);

private:
  float baseSkill = 0.9f;
  float wobblePhase = 0.f; // lateral wander phase offset
  float wobbleFreq = 0.9f; // rad/s
  float wobbleAmp = 2.6f;  // meters of lateral wander
};

} // namespace nk
