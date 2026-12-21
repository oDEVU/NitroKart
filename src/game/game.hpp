// game.hpp — top-level game: states, camera, input, rendering, HUD.
#pragma once

#include "../engine/renderer.hpp"
#include "../engine/audio.hpp"
#include "../engine/font.hpp"
#include "race.hpp"
#include "ai.hpp"
#include <string>
#include <array>
#include <cstdint>

struct SDL_Window;

namespace nk {

struct GameOptions {
  bool autoDrive = false; // AI drives the player kart (smoke runs)
  bool validate = false;  // Vulkan validation layers
  uint64_t seed = 0x1234;
  int layout = 0;         // B1: starting circuit (title-screen picker)
};

class Game {
public:
  bool init(SDL_Window* window, uint32_t w, uint32_t h,
            const GameOptions& opts, std::string* err);
  void run(float maxSeconds); // <= 0 = run until quit
  void shutdown();

  // DEBUG ONLY (--dump-post): one-shot readback of the post-chain images
  // (AO/depth/scene) to raw files ~1 s into the race. nullptr = off.
  void setDumpPost(const char* dir) { dumpDir_ = dir; }

private:
  enum : int { kMenu = 0, kRacing = 1, kPaused = 2, kResults = 3 };

  void handleEvents();
  void updateInput();
  void updateCamera(float dt);
  void renderScene();
  void buildHud();
  void renderMinimap(HudBatcher& hud);
  void postStep(); // audio + HUD messages after race_.step
  void startRace();
  void computeBounds();       // track bbox for the orbit camera + minimap
  void selectLayout(int idx); // B1: rebuild track + world mesh for a circuit
  void menuCycle(int dir);    // B1/B4/B5: cycle the value on the menu row

  Renderer renderer_;
  AudioEngine audio_;
  Race race_;
  GameOptions opts_;
  SDL_Window* window_ = nullptr;
  uint32_t width_ = 1280, height_ = 720;
  bool quit_ = false;

  Mesh worldMesh_, itemMesh_;
  Mesh kartMesh_[Race::kKarts];
  HudBatcher hud_;

  int state_ = kMenu;
  float menuT_ = 0.f;
  int menuRow_ = 0;        // B1/B4/B5: selected picker row (0=course,1=kart,2=laps)
  float totalTime_ = 0.f;
  int frameCount_ = 0;
  const char* dumpDir_ = nullptr; // DEBUG ONLY (--dump-post one-shot)
  float fpsAccum_ = 0.f; // seconds since last FPS print

  Vec3 camPos_{0, 6, -30};
  Vec3 camTarget_{0, 0, 0};
  float fovSmooth_ = 0.f; // dynamic chase-cam FOV (rad), smoothed
  Vec3 camFwd_{1, 0, 0}, camRight_{0, 0, 1}, camUp_{0, 1, 0};

  std::array<bool, 512> prevKeys_{};
  AIController playerAI_;
  int lastPlayerLaps_ = 0;
  int lastCountdownInt_ = 4;
  int lastItem_ = -1;
  bool goPlayed_ = false;
  bool finishedPlayed_ = false;
  float prevBoost_ = 0.f;
  float prevSlow_ = 0.f; // BOO-victim flash edge detection
  std::string hudMsg_;
  float hudMsgT_ = 0.f;
  bool muted_ = false;

  // Minimap bounds (track bounding box).
  float bMinX_ = 0, bMaxX_ = 0, bMinZ_ = 0, bMaxZ_ = 0;
};

} // namespace nk
