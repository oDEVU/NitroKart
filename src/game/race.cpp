// race.cpp — race setup + per-tick simulation.
#include "race.hpp"
#include <cmath>
#include <algorithm>

namespace nk {

void Race::init(uint64_t seed, int layout) {
  layoutIdx = std::clamp(layout, 0, Track::layoutCount() - 1);
  track = Track::build(Track::layouts()[layoutIdx].controlPoints, seed);
  reset();
}

void Race::reset() {
  state = 0;
  countdown = 3.0f;
  goFlash = 0.f;
  time = 0.f;
  input = {};

  // Item boxes back in play.
  for (auto& b : track.itemBoxes) {
    b.available = true;
    b.respawnT = 0.f;
  }

  // Grid: all karts at s=0, spread laterally across the road.
  const float lats[4] = {-4.5f, -1.5f, 1.5f, 4.5f};
  const char* names[4] = {"YOU", "COMET", "BLITZ", "VOLT"};

  // B4: kart archetypes. The player drives the selected class; the three AI
  // rivals take the OTHER three (in order), so the field always spans all
  // four archetypes with distinct vivid paints (the v2 "cartoon sunny"
  // palette lives in the KartClass table). Class stats replace the old fixed
  // 150 km/h / 16 / 27 / 2.3 defaults. AI pace (skill) stays controller-
  // managed (rubber band), so the class only sets the base chassis.
  int pc = std::clamp(kartClass, 0, kartClassCount() - 1);
  int aiClass[3];
  int na = 0;
  for (int c = 0; c < kartClassCount() && na < 3; c++)
    if (c != pc) aiClass[na++] = c;

  for (int i = 0; i < kKarts; i++) {
    const KartClass& kc = kartClassAt(i == 0 ? pc : aiClass[i - 1]);
    karts[i].id = i;
    karts[i].name = names[i];
    karts[i].color = kc.color;
    karts[i].maxSpeed = kc.maxSpeedKmh / 3.6f; // HUD shows m/s * 3.6
    karts[i].accel = kc.accel;
    karts[i].brakeDecel = kc.brakeDecel;
    karts[i].steerRate = kc.steerRate;
    karts[i].skill = 1.0f; // player: no band; AI: overwritten each tick
    karts[i].reset(track, 0.f, lats[i]);
  }

  // AI controllers (karts 1..3). Player kart has no AI.
  // B3 (INSPIRATION §2): role-based rivals — COMET is the aggressive
  // blocker (commits hard into corners), BLITZ the steady pacing kart,
  // VOLT the erratic one (seeded wobble spikes). Skills stay as-is: pace
  // is rubber-band territory; roles shape the line + mistake profile.
  const float aiSkills[3] = {0.90f, 0.84f, 0.78f};
  const int aiRoles[3] = {AGGRESSIVE, STEADY, ERRATIC};
  for (int i = 0; i < 3; i++) {
    ais[i].reset(aiSkills[i], 0xA111CEu + uint64_t(i) * 7919u, aiRoles[i]);
  }
  playerBump = false;

  itemRng = Rng(0x5EED1234);
  standings = {0, 1, 2, 3};
}

void Race::step(float dt) {
  if (state == 0) {
    countdown -= dt;
    if (countdown <= 0.f) {
      state = 1;
      time = 0.f;
      goFlash = 0.9f;
    }
    return;
  }
  if (state == 2) return; // race over: everything frozen for results

  goFlash = std::max(0.f, goFlash - dt);
  time += dt;
  playerBump = false; // per-tick audio hook (see collision loop below)
  track.updateItems(dt);

  // --- inputs ---
  karts[playerIdx].throttle = input.throttle;
  karts[playerIdx].brake = input.brake;
  karts[playerIdx].steer = input.steer;
  karts[playerIdx].drift = input.drift;
  for (int i = 1; i < kKarts; i++) {
    // Full field passed for simple proximity avoidance (INSPIRATION §2).
    ais[i - 1].update(karts[i], track, time, karts[playerIdx].progress,
                      laps, karts, kKarts);
  }

  // --- physics ---
  for (int i = 0; i < kKarts; i++) {
    karts[i].update(dt, track, time, laps);
  }

  // --- item boxes ---
  for (int i = 0; i < kKarts; i++) {
    int b = track.pickupItemBox(karts[i].pos, karts[i].progress, karts[i].lat);
    if (b >= 0) {
      track.itemBoxes[b].available = false;
      track.itemBoxes[b].respawnT = 5.0f;
      int item = int(itemRng.uniform() * 3.f); // 0 boost, 1 mega, 2 boo
      karts[i].lastItem = item;
      if (item == 0) {
        karts[i].boostTimer = std::max(karts[i].boostTimer, 1.2f);
      } else if (item == 1) {
        karts[i].boostTimer = std::max(karts[i].boostTimer, 2.6f);
      } else {
        // BOO: scare NEARBY rivals only (playtest-3: the old rule slowed
        // EVERY other kart for 3 s, so a player on track "far from other
        // cars" got mysteriously slowed whenever anyone else drew a BOO).
        // Now: karts within 60 m of the owner, 1.8 s; the victim's HUD
        // says why (game.cpp postStep "BOO! SLOWED BY RIVAL").
        for (int j = 0; j < kKarts; j++) {
          if (j == i) continue;
          Vec3 d = karts[j].pos - karts[i].pos;
          float dist = std::sqrt(d.x * d.x + d.z * d.z);
          if (dist < 60.f) karts[j].slowTimer = std::max(karts[j].slowTimer, 1.8f);
        }
      }
    }
  }

  // --- kart-vs-kart collisions (impulse-based, physics.hpp) ---
  // Hitbox radius: the baked kart is 2.19 x 1.43 m, so a 1.3 m radius (2.6 m
  // diameter — wider than the kart) made karts "collide" while visually far
  // apart. 0.8 m (1.6 m diameter) sits between width and length: bumps fire
  // when the karts actually touch.
  //
  // v2 physics redo: collisions exchange momentum with impulses (restitution
  // bounce + tangential friction scrub) instead of teleporting the karts
  // apart — total momentum is conserved exactly, and a bump feels like a
  // bump: karts rebound off each other and scrub speed along the contact.
  constexpr float kRad = 0.8f;
  const physics::Tuning ct; // only restitution/friction are read here
  for (int i = 0; i < kKarts; i++) {
    for (int j = i + 1; j < kKarts; j++) {
      // B3: bump audio hook — significant CONTACT (touching + approaching
      // faster than 5 m/s along the contact normal) involving the player
      // plays the collision thud. AI-vs-AI bumps stay silent (the rebound
      // is visible; a bump every time two rivals brush would be noise).
      if (i == 0 || j == 0) {
        Vec3 d = karts[j].pos - karts[i].pos;
        float dist = std::sqrt(d.x * d.x + d.z * d.z);
        if (dist < 2.f * kRad && dist > 1e-4f) {
          Vec3 n = d * (1.f / dist);
          float vRelN = (karts[j].vel - karts[i].vel).dot(n);
          if (vRelN < -5.f) playerBump = true;
        }
      }
      physics::collideKarts(karts[i], karts[j], kRad, ct);
    }
  }

  // --- standings ---
  {
    std::vector<int> order = {0, 1, 2, 3};
    std::sort(order.begin(), order.end(), [&](int a, int b) {
      const Kart& ka = karts[a];
      const Kart& kb = karts[b];
      if (ka.finished && kb.finished) return ka.finishTime < kb.finishTime;
      if (ka.finished) return true;
      if (kb.finished) return false;
      if (ka.lapsDone != kb.lapsDone) return ka.lapsDone > kb.lapsDone;
      return ka.progress > kb.progress;
    });
    standings = order;
  }

  // --- race end: player crossed the finish line ---
  if (karts[playerIdx].finished) {
    state = 2;
  }
}

int Race::playerPosition() const {
  for (int i = 0; i < (int)standings.size(); i++) {
    if (standings[i] == playerIdx) return i + 1;
  }
  return 1;
}

} // namespace nk
