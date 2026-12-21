// ai.cpp — lookahead racing-line AI with roles and bounded mistakes.
#include "ai.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

void AIController::reset(float baseSkill, uint64_t seed, int roleIn) {
  this->baseSkill = baseSkill;
  role = std::clamp(roleIn, int(STEADY), int(ERRATIC));
  rng = Rng(seed ^ 0x9E3779B97F4A7C15ull);
  wobblePhase = rng.range(0.f, 2.f * kPi);
  wobbleFreq = rng.range(0.6f, 1.3f);
  // Role shapes the line: erratic drivers wander more (and spike),
  // aggressive drivers hold a tidier line but commit harder, steady
  // drivers are the tame baseline.
  wobbleAmp = role == ERRATIC ? rng.range(1.2f, 2.4f)
            : role == AGGRESSIVE ? rng.range(1.4f, 2.6f)
                                 : rng.range(1.6f, 3.4f);
  // Mistake scheduling: seeded timeline, first mistake a few seconds in.
  nextMistakeT = rng.range(3.f, 8.f);
  mistakeStartT = 0.f;
  mistakeEndT = 0.f;
  spikeAmp = 0.f;
}

void AIController::update(Kart& k, const Track& tr, float raceTime,
                          float playerProgress, int targetLaps,
                          const Kart* others, int nOthers) {
  (void)targetLaps; // karts finish internally; AI just coasts afterwards
  if (k.finished) {
    // Coast to a stop after finishing (no brake: it would engage reverse).
    k.throttle = 0;
    k.brake = 0;
    k.steer = 0;
    return;
  }

  // NFS-style rubber band (docs/INSPIRATION.md §1, playtest: "AI too slow,
  // I win with almost no pressure" — the old ±20%/220 m band was invisible
  // inside a single lap). React within ~120 m of gap at ±30%: skill scales
  // BOTH top speed (kart.cpp) and acceleration, so a trailing kart claws
  // back within a lap and a leading kart eases off — finishes stay close.
  // Bounded and physics-honest: no teleports, karts still race like cars.
  // NOTE: roles/mistakes below shape the LINE, never this skill — the
  // band's selftest contract (±30% saturation) is untouched.
  float gap = playerProgress - k.progress; // > 0: player ahead
  float rubber = std::clamp(gap / 120.f, -1.f, 1.f) * 0.30f;
  k.skill = baseSkill * (1.f + rubber);

  // --- B3 seeded mistakes (INSPIRATION §2: "occasionally very un-human
  // mistakes ... bounded, deterministic (seeded)"). Seeded timeline; each
  // mistake is a short window with a bounded effect:
  //   ERRATIC    -> wobble spike: the line over-commits by up to 3.2 m for
  //                ~1.2 s (smooth sin envelope), then recovers.
  //   AGGRESSIVE -> brake miss: braking is ignored for ~0.9 s, carrying
  //                speed into the corner (tire scrub still bleeds it).
  //   STEADY     -> none.
  if (raceTime >= nextMistakeT && raceTime >= mistakeEndT) {
    // Open the next mistake window.
    mistakeStartT = raceTime;
    mistakeEndT = raceTime + (role == ERRATIC ? 1.2f : 0.9f);
    spikeAmp = role == ERRATIC ? rng.range(1.6f, 3.2f) : 0.f;
    nextMistakeT = mistakeEndT +
                   rng.range(role == ERRATIC ? 4.f : 7.f,
                             role == ERRATIC ? 9.f : 14.f);
  }
  bool mistakeActive = raceTime >= mistakeStartT && raceTime < mistakeEndT;

  // Lookahead target on the centerline, with a mild lateral wander so
  // karts don't all drive the exact same line.
  float look = std::clamp(8.f + std::fabs(k.speed) * 1.1f, 10.f, 42.f);
  float ts = k.progress + look;
  Vec3 c = tr.pointAtS(ts);
  Vec3 t = tr.tangentAtS(ts);
  Vec3 n{-t.z, 0, t.x};
  float lat = wobbleAmp * std::sin(raceTime * wobbleFreq + wobblePhase);
  // ERRATIC spike envelope: smooth 0 -> amp -> 0 across the window.
  if (mistakeActive && role == ERRATIC && spikeAmp > 0.f) {
    float frac = (raceTime - mistakeStartT) / (mistakeEndT - mistakeStartT);
    lat += spikeAmp * std::sin(float(kPi) * frac);
  }
  Vec3 target = c + n * lat;

  // --- B3 simple avoidance (INSPIRATION §2): bias the target line away
  // from a nearby kart instead of "reading physics". In track frame: a
  // rival slightly ahead and close laterally pushes our target to the
  // open side. Bounded (±3 m) so the line stays drivable.
  float avoidLat = 0.f;
  if (others && nOthers > 0) {
    for (int o = 0; o < nOthers; o++) {
      if (others[o].id == k.id || others[o].finished) continue;
      float dp = others[o].progress - k.progress; // ahead of us by dp
      if (dp < -2.f || dp > 12.f) continue;       // behind or far: ignore
      float dl = others[o].lat - k.lat;
      if (std::fabs(dl) > 3.5f) continue;         // already wide of them
      float closeness = 1.f - std::fabs(dp - 4.f) / 8.f; // peaks ~4 m ahead
      // Bias to the open side: rival on our +lat side -> target -lat.
      avoidLat += (dl >= 0.f ? -1.f : 1.f) * std::clamp(closeness, 0.f, 1.f) * 2.2f;
    }
  }
  avoidLat = std::clamp(avoidLat, -3.f, 3.f);
  target = target + n * avoidLat;

  Vec3 toTarget = target - k.pos;
  float desired = std::atan2(toTarget.z, toTarget.x);
  float err = normalizeAngle(desired - k.yaw);

  k.steer = std::clamp(err * 2.4f, -1.f, 1.f);
  k.throttle = 1.f;

  float maxS = 26.f * k.skill;
  // Brake into sharp corners when carrying too much speed. Tire scrub now
  // bleeds speed in turns (playtest-3: braking should matter), so the AI
  // brakes a touch earlier and harder to keep its lap pace competitive.
  // Role shapes WHEN: steady brakes early/tidy, aggressive commits late
  // (and may miss the brake entirely during a mistake window).
  float errTh = role == AGGRESSIVE ? 0.60f : 0.45f;
  float spdTh = role == AGGRESSIVE ? 0.42f : 0.55f;
  bool shouldBrake = std::fabs(err) > errTh && std::fabs(k.speed) > spdTh * maxS;
  k.brake = (shouldBrake && !(mistakeActive && role == AGGRESSIVE)) ? 0.7f
                                                                    : 0.f;
}

} // namespace nk
