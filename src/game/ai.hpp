// ai.hpp — per-kart AI driver (pure CPU, headless-testable).
#pragma once

#include "kart.hpp"
#include "track.hpp"

namespace nk {

// B3 (docs/INSPIRATION.md §2): rivals are not four identical brains. Each
// role shapes the racing line and the mistake profile:
//   STEADY     — consistent pacing kart; brakes early, tidy line.
//   AGGRESSIVE — commits hard into corners (brakes late), stronger
//                overtaking bias; occasionally misses a brake entirely.
//   ERRATIC    — loose line with seeded wobble spikes (over-commitment);
//                recovers, but looks human-fallible.
enum AiRole {
  STEADY = 0,
  AGGRESSIVE = 1,
  ERRATIC = 2,
};

class AIController {
public:
  // baseSkill: scales the kart's effective top speed (rubber band rides on
  // top). role: behavior trait (default STEADY keeps headless scenarios
  // byte-identical to the pre-B3 controller).
  void reset(float baseSkill, uint64_t seed, int role = STEADY);

  // Drive the kart: sets throttle/brake/steer and adjusts `k.skill`
  // (rubber-band toward the player). `playerProgress` is the player's
  // continuous arc-length position. `others`/`nOthers`: the full field —
  // used for simple proximity avoidance (bias the target line away from a
  // nearby kart, INSPIRATION §2); nullptr disables avoidance.
  void update(Kart& k, const Track& tr, float raceTime,
              float playerProgress, int targetLaps,
              const Kart* others = nullptr, int nOthers = 0);

private:
  float baseSkill = 0.9f;
  int role = STEADY;
  float wobblePhase = 0.f; // lateral wander phase offset
  float wobbleFreq = 0.9f; // rad/s
  float wobbleAmp = 2.6f;  // meters of lateral wander

  // B3 seeded mistakes (deterministic per controller seed; bounded so the
  // selftest invariants hold):
  //  - ERRATIC: wobble spikes (brief over-commitment of the line).
  //  - AGGRESSIVE: late-braking misses (carries speed into a corner).
  struct Rng rng; // seeded, advanced only on mistake scheduling
  float nextMistakeT = 0.f;  // race time the next mistake may open
  float mistakeStartT = 0.f; // ...current window [start, end)
  float mistakeEndT = 0.f;
  float spikeAmp = 0.f;      // ERRATIC wobble spike amplitude (m)
};

} // namespace nk
