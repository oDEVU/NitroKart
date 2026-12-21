// race.hpp — race orchestration: karts, items, collisions, standings.
// Pure CPU logic; the Game layer only feeds input and reads state.
#pragma once

#include "track.hpp"
#include "kart.hpp"
#include "ai.hpp"
#include "../math/math.hpp"
#include <vector>

namespace nk {

struct PlayerInput {
  float throttle = 0.f, brake = 0.f, steer = 0.f, drift = 0.f;
};

struct Race {
  static constexpr int kKarts = 4;

  Track track;
  int layoutIdx = 0;           // selected circuit (B1 course picker)
  int kartClass = 0;           // B4: player's selected kart archetype
  int laps = 3;                // B5: race length (3 / 5 / 7, menu-selectable)
  Kart karts[kKarts];          // index 0 = player, 1..3 = AI
  AIController ais[kKarts - 1];
  PlayerInput input;
  Rng itemRng{0x5EED1234};

  // --- state ---
  int state = 0;               // 0 = countdown, 1 = racing, 2 = finished
  float countdown = 3.0f;      // seconds remaining on the grid
  float goFlash = 0.f;         // seconds since GO (for HUD "GO!" flash)
  float time = 0.f;            // race clock (seconds)
  std::vector<int> standings;  // kart indices, best first
  bool playerBump = false;     // B3: player kart was in a significant
                               // collision this tick (audio hook; cleared
                               // at the top of each racing step)

  int playerIdx = 0;

  // Build the track for `layout` (clamped to the layout table) + reset.
  void init(uint64_t seed = 0x1234, int layout = 0);
  void reset(); // restart the race (same track, fresh karts)
  void step(float dt);

  bool isCountdown() const { return state == 0; }
  bool isRacing() const { return state == 1; }
  bool isFinished() const { return state == 2; }
  int playerPosition() const; // 1-based place of the player kart
};

} // namespace nk
