// game.cpp — states, camera, input, scene + HUD rendering.
#include "game.hpp"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <chrono>
#include <thread>

namespace nk {

namespace {

std::string fmtTime(float t) {
  if (t < 0) t = 0;
  int m = int(t) / 60;
  int s = int(t) % 60;
  int cs = int((t - float(int(t))) * 100.f) % 100;
  char buf[24]; // generous: minutes digits unbounded, s/cs capped at 2 digits
  std::snprintf(buf, sizeof(buf), "%d:%02d.%02d", m, s, cs);
  return buf;
}

// Chase camera + projection tuned for speed feel (v3 playtest): the camera
// sits closer to the kart and the FOV opens up with speed — a wider lens
// at velocity reads as acceleration. Dynamic FOV is smoothed exponentially
// so it never pops; tan(fov/2) is recomputed per frame because the SSAO
// depth linearisation (ubo.timePad.y/z) must match the projection.
constexpr float kFovBase = 1.1864734f;   // 68 degrees
constexpr float kFovGain = 0.2792527f;   // +16 degrees at top speed
constexpr float kFovSmoothRate = 3.0f;   // 1/s exponential smoothing

} // namespace

bool Game::init(SDL_Window* window, uint32_t w, uint32_t h,
                const GameOptions& opts, std::string* err) {
  window_ = window;
  width_ = w;
  height_ = h;
  opts_ = opts;

  if (!renderer_.init(window_, width_, height_, opts_.validate, err)) return false;
  std::printf("[game] renderer init OK\n");
  fflush(stdout);

  race_.init(opts_.seed, opts_.layout);
  worldMesh_ = renderer_.createMesh(race_.track.worldVerts);
  itemMesh_ = renderer_.createMesh(Track::buildItemBoxMesh());
  for (int i = 0; i < Race::kKarts; i++) {
    kartMesh_[i] = renderer_.createMesh(Track::buildKartMesh(race_.karts[i].color));
  }
  if (!worldMesh_.valid() || !itemMesh_.valid() || !kartMesh_[0].valid()) {
    *err = "mesh upload failed";
    return false;
  }

  renderer_.setClearColor(Vec4{0.62f, 0.72f, 0.86f, 1.f});
  audio_.init(); // best effort: game runs silently if no audio device
  playerAI_.reset(0.96f, 0xBEEFu);

  computeBounds(); // track bbox for the orbit camera + minimap

  fovSmooth_ = kFovBase;
  state_ = kMenu;
  return true;
}

// Track bounding box (orbit camera + minimap). Recomputed whenever the
// circuit changes (B1 course picker).
void Game::computeBounds() {
  bMinX_ = bMaxX_ = race_.track.centerline[0].x;
  bMinZ_ = bMaxZ_ = race_.track.centerline[0].z;
  for (const auto& p : race_.track.centerline) {
    bMinX_ = std::min(bMinX_, p.x); bMaxX_ = std::max(bMaxX_, p.x);
    bMinZ_ = std::min(bMinZ_, p.z); bMaxZ_ = std::max(bMaxZ_, p.z);
  }
}

// B1: switch the selected circuit from the title screen. Rebuilds the CPU
// track (race_.init), re-uploads the world mesh, and refreshes the orbit
// camera / minimap bounds. Menu-only (the track is fixed once racing starts).
void Game::selectLayout(int idx) {
  idx = std::clamp(idx, 0, Track::layoutCount() - 1);
  if (idx == race_.layoutIdx) return;
  race_.init(opts_.seed, idx);
  renderer_.destroyMesh(worldMesh_);
  worldMesh_ = renderer_.createMesh(race_.track.worldVerts);
  computeBounds();
  menuT_ = 0.f; // restart the orbit animation on the new circuit
}

// B1/B4/B5: cycle the value on the currently-selected menu row. Row 0 =
// circuit (rebuilds track+mesh), row 1 = kart archetype, row 2 = lap count
// (3 / 5 / 7). Kart/lap choices are stored on the Race and applied when the
// race starts; only a course change rebuilds geometry.
void Game::menuCycle(int dir) {
  switch (menuRow_) {
    case 0:
      selectLayout((race_.layoutIdx + dir + Track::layoutCount()) %
                   Track::layoutCount());
      break;
    case 1:
      race_.kartClass = (race_.kartClass + dir + kartClassCount()) %
                        kartClassCount();
      break;
    case 2: {
      static const int opts[3] = {3, 5, 7};
      int idx = 0;
      for (int i = 0; i < 3; i++)
        if (opts[i] == race_.laps) idx = i;
      race_.laps = opts[(idx + dir + 3) % 3];
      break;
    }
  }
}

void Game::run(float maxSeconds) {
  using Clock = std::chrono::steady_clock;
  auto frameStart = Clock::now();
  auto last = frameStart;
  const auto budget = std::chrono::milliseconds(16); // ~60 fps
  std::printf("[game] frame loop start\n");
  fflush(stdout);

  while (!quit_) {
    auto now = Clock::now();
    float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);
    last = now;
    totalTime_ += dt;

    handleEvents();
    updateInput();
    updateCamera(dt);

    if (state_ == kRacing) race_.step(dt);
    if (state_ == kMenu) menuT_ += dt;
    // --auto smoke runs: show the menu briefly, then race automatically.
    if (opts_.autoDrive && state_ == kMenu && menuT_ > 1.0f) startRace();
    postStep();
    if (state_ == kRacing && race_.isFinished()) state_ = kResults;

    renderScene(); // includes HUD (built + drawn inside the render pass)

    // Lightweight FPS readout (once per second) — perf evidence + debug aid.
    frameCount_++;
    fpsAccum_ += dt;
    if (fpsAccum_ >= 1.0f) {
      std::printf("[game] %.1f fps\n", frameCount_ / fpsAccum_);
      fflush(stdout);
      frameCount_ = 0;
      fpsAccum_ -= 1.0f;
    }

    if (maxSeconds > 0.f && totalTime_ >= maxSeconds) break;

    auto target = frameStart + budget;
    frameStart = last;
    if (target > Clock::now()) std::this_thread::sleep_until(target);
  }
}

void Game::shutdown() {
  renderer_.waitIdle();
  renderer_.destroyMesh(worldMesh_);
  renderer_.destroyMesh(itemMesh_);
  for (int i = 0; i < Race::kKarts; i++) renderer_.destroyMesh(kartMesh_[i]);
  audio_.shutdown();
  renderer_.shutdown();
}

// --------------------------------------------------------------------------
// Events + input
// --------------------------------------------------------------------------

void Game::handleEvents() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {
    if (e.type == SDL_EVENT_QUIT) { quit_ = true; continue; }
    if (e.type == SDL_EVENT_WINDOW_RESIZED) {
      width_ = uint32_t(e.window.data1);
      height_ = uint32_t(e.window.data2);
      std::string err;
      renderer_.resize(width_, height_, &err);
    }
  }
}

void Game::updateInput() {
  const bool* keys = SDL_GetKeyboardState(nullptr);
  auto held = [&](SDL_Scancode sc) -> bool {
    return keys && sc < 512 && keys[sc];
  };
  bool enterEdge = held(SDL_SCANCODE_RETURN) && !prevKeys_[SDL_SCANCODE_RETURN];
  bool escEdge = held(SDL_SCANCODE_ESCAPE) && !prevKeys_[SDL_SCANCODE_ESCAPE];
  bool rEdge = held(SDL_SCANCODE_R) && !prevKeys_[SDL_SCANCODE_R];
  bool mEdge = held(SDL_SCANCODE_M) && !prevKeys_[SDL_SCANCODE_M];
  bool leftEdge = held(SDL_SCANCODE_LEFT) && !prevKeys_[SDL_SCANCODE_LEFT];
  bool rightEdge = held(SDL_SCANCODE_RIGHT) && !prevKeys_[SDL_SCANCODE_RIGHT];
  bool upEdge = held(SDL_SCANCODE_UP) && !prevKeys_[SDL_SCANCODE_UP];
  bool downEdge = held(SDL_SCANCODE_DOWN) && !prevKeys_[SDL_SCANCODE_DOWN];

  // --- state transitions ---
  if (mEdge) {
    muted_ = !muted_;
    audio_.setMuted(muted_);
  }
  switch (state_) {
    case kMenu:
      // B1/B4/B5 picker: up/down move between rows (course / kart / laps),
      // left/right cycle the value on the selected row (wrapping).
      if (upEdge) menuRow_ = std::max(0, menuRow_ - 1);
      if (downEdge) menuRow_ = std::min(2, menuRow_ + 1);
      if (leftEdge) menuCycle(-1);
      if (rightEdge) menuCycle(+1);
      if (enterEdge) startRace();
      if (escEdge) quit_ = true;
      break;
    case kRacing:
      if (escEdge) state_ = kPaused;
      if (rEdge) startRace();
      break;
    case kPaused:
      if (escEdge || enterEdge) state_ = kRacing;
      if (rEdge) startRace();
      break;
    case kResults:
      if (enterEdge || rEdge) startRace();
      if (escEdge) quit_ = true;
      break;
  }

  // --- driving input (only while racing) ---
  if (state_ == kRacing) {
    if (opts_.autoDrive) {
      playerAI_.update(race_.karts[0], race_.track, race_.time,
                       race_.karts[1].progress, race_.laps);
      race_.input = {race_.karts[0].throttle, race_.karts[0].brake,
                     race_.karts[0].steer, race_.karts[0].drift};
    } else {
      float throttle = (held(SDL_SCANCODE_W) || held(SDL_SCANCODE_UP)) ? 1.f : 0.f;
      float brake = (held(SDL_SCANCODE_S) || held(SDL_SCANCODE_DOWN)) ? 1.f : 0.f;
      float steer = (held(SDL_SCANCODE_D) || held(SDL_SCANCODE_RIGHT) ? 1.f : 0.f) -
                    (held(SDL_SCANCODE_A) || held(SDL_SCANCODE_LEFT) ? 1.f : 0.f);
      // Drift button: either Shift (arcade kart convention — dedicated,
      // so drifting isn't tangled with braking any more).
      float drift = (held(SDL_SCANCODE_LSHIFT) || held(SDL_SCANCODE_RSHIFT)) ? 1.f : 0.f;
      race_.input = {throttle, brake, steer, drift};
    }
  }

  // Snapshot for next frame's edge detection.
  for (int i = 0; i < 512; i++) prevKeys_[i] = (keys && i < 512) ? keys[i] : false;
}

void Game::startRace() {
  race_.reset();
  state_ = kRacing;
  lastPlayerLaps_ = 0;
  lastCountdownInt_ = 4;
  lastItem_ = -1;
  goPlayed_ = false;
  finishedPlayed_ = false;
  prevBoost_ = 0.f;
  prevSlow_ = 0.f;
  hudMsg_.clear();
  hudMsgT_ = 0.f;
  // Snap the camera behind the player kart to avoid a swoop from the menu.
  const Kart& p = race_.karts[race_.playerIdx];
  Vec3 f = p.forward();
  camPos_ = p.pos - f * 7.2f + Vec3{0, 3.3f, 0};
  camTarget_ = p.pos + f * 8.f + Vec3{0, 1.2f, 0};
  fovSmooth_ = kFovBase;
}

// --------------------------------------------------------------------------
// Camera
// --------------------------------------------------------------------------

void Game::updateCamera(float dt) {
  Vec3 desired;
  if (state_ == kMenu) {
    Vec3 center{(bMinX_ + bMaxX_) * 0.5f, 0, (bMinZ_ + bMaxZ_) * 0.5f};
    float radius = std::max(bMaxX_ - bMinX_, bMaxZ_ - bMinZ_) * 0.75f + 60.f;
    float a = menuT_ * 0.12f;
    desired = center + Vec3{std::cos(a) * radius, 55.f, std::sin(a) * radius};
    camTarget_ = center;
  } else {
    // Chase cam sits closer to the kart than the old 9.5 m / 4.6 m perch
    // (v3 playtest: "increase speed feel by moving camera closer").
    const Kart& p = race_.karts[race_.playerIdx];
    Vec3 f = p.forward();
    desired = p.pos - f * 7.2f + Vec3{0, 3.3f, 0};
    camTarget_ = p.pos + f * 8.f + Vec3{0, 1.2f, 0};
  }
  float t = 1.f - std::exp(-dt * 5.f);
  camPos_ = camPos_ + (desired - camPos_) * t;

  // Dynamic FOV: opens up with the player's speed (speed feel). Smoothed
  // exponentially so it never pops; the menu rests at the base angle.
  float pSpeed = state_ == kMenu ? 0.f : race_.karts[race_.playerIdx].speed;
  float fovTarget = kFovBase + kFovGain * std::clamp(std::fabs(pSpeed) / 41.67f, 0.f, 1.f);
  fovSmooth_ += (fovTarget - fovSmooth_) * (1.f - std::exp(-dt * kFovSmoothRate));

  camFwd_ = (camTarget_ - camPos_).normalized();
  camRight_ = camFwd_.cross(Vec3{0, 1, 0}).normalized();
  camUp_ = camRight_.cross(camFwd_).normalized();
}

// --------------------------------------------------------------------------
// Scene
// --------------------------------------------------------------------------

void Game::renderScene() {
  buildHud(); // build HUD quads (CPU) so they can be drawn inside the pass
  SceneUBO ubo{};
  float aspect = height_ > 0 ? float(width_) / float(height_) : 1.f;
  float fov = fovSmooth_;
  ubo.viewProj = Mat4::perspective(fov, aspect, 0.5f, 900.f) *
                Mat4::lookAt(camPos_, camTarget_, Vec3{0, 1, 0});
  ubo.lightDir = Vec4{0.497f, 0.795f, 0.348f, 0};
  ubo.cameraPos = Vec4{camPos_.x, camPos_.y, camPos_.z, 0};
  // v2 palette ("vivid cartoon sunny"): bright sunny haze (also the sky's
  // horizon colour)
  ubo.fog = Vec4{0.70f, 0.76f, 0.86f, 0.0016f};
  ubo.camFwd = Vec4{camFwd_.x, camFwd_.y, camFwd_.z, 0};
  ubo.camRight = Vec4{camRight_.x, camRight_.y, camRight_.z, 0};
  ubo.camUp = Vec4{camUp_.x, camUp_.y, camUp_.z, 0};
  // tan(fov/2) tracks the dynamic FOV (SSAO depth linearisation).
  float tanHalf = std::tan(fov * 0.5f);
  ubo.timePad = Vec4{totalTime_, tanHalf, tanHalf * aspect, 0};
  // x/y = resolution (composite vignette), z/w = near/far (SSAO depth
  // linearisation — must match the projection above).
  ubo.screen = Vec4{float(width_), float(height_), 0.5f, 900.f};

  uint32_t imageIndex = 0;
  if (!renderer_.beginFrame(ubo, &imageIndex)) return;

  renderer_.drawSky();
  renderer_.drawMesh(worldMesh_, Mat4::identity(), Vec4{1, 1, 1, 1});

  // Item boxes: hover + spin.
  for (const auto& b : race_.track.itemBoxes) {
    if (!b.available) continue;
    float hover = 1.1f + 0.25f * std::sin(totalTime_ * 2.5f + b.s);
    Mat4 model = Mat4::translation(b.pos + Vec3{0, hover, 0}) *
                 Mat4::rotationY(totalTime_ * 1.5f);
    renderer_.drawMesh(itemMesh_, model, Vec4{1, 1, 1, 1});
  }

  // Karts.
  for (int i = 0; i < Race::kKarts; i++) {
    const Kart& k = race_.karts[i];
    Mat4 model = Mat4::translation(k.pos) * Mat4::rotationY(k.yaw);
    renderer_.drawMesh(kartMesh_[i], model, Vec4{1, 1, 1, 1});
  }

  // Bloom chain (bright -> blur -> composite) + HUD, then end/submit.
  // runPost ends the scene pass, runs the post passes, draws the HUD in the
  // composite pass, and ends it — so endFrame just submits.
  renderer_.runPost(hud_.quads);
  renderer_.endFrame(renderer_.currentFrame(), imageIndex);

  // DEBUG ONLY (--dump-post): one-shot readback of the post-chain images
  // ~2.5 s into the race (camera settled, karts mid-track).
  if (dumpDir_ && state_ == kRacing && totalTime_ > 2.5f) {
    renderer_.debugDumpPost(dumpDir_);
    dumpDir_ = nullptr;
  }
}

// --------------------------------------------------------------------------
// Post-step: audio events + HUD messages
// --------------------------------------------------------------------------

void Game::postStep() {
  // B3: continuous engine + screech layers (cheap atomics; the audio
  // thread handles muting, so these run even when muted/off). Engine
  // speed normalizes to the player's OWN class top speed (kart classes
  // differ); screech intensity comes from drift slip. (setEngine existed
  // but was never called — the hum sat at idle for the whole v2/v3.)
  if (state_ == kRacing && !race_.isFinished()) {
    const Kart& p = race_.karts[race_.playerIdx];
    audio_.setEngine(std::min(p.speed / std::max(p.maxSpeed, 1.f), 1.f),
                     p.boostTimer > 0.f);
    audio_.setScreech(p.drifting
                          ? std::min(std::fabs(p.latSpeed()) / 6.f, 1.f)
                          : 0.f);
  } else {
    audio_.setEngine(0.f, false);
    audio_.setScreech(0.f);
  }

  if (!audio_.ok() || muted_) return;

  // Countdown beeps.
  if (race_.isCountdown()) {
    int c = int(std::ceil(race_.countdown));
    if (c != lastCountdownInt_ && c >= 1 && c <= 3) {
      lastCountdownInt_ = c;
      audio_.playEvent(0);
    }
  } else if (race_.goFlash > 0.f && !goPlayed_) {
    goPlayed_ = true;
    audio_.playEvent(1);
  }

  // Finish fanfare.
  if (race_.isFinished() && !finishedPlayed_) {
    finishedPlayed_ = true;
    audio_.playEvent(5);
  }

  // Lap messages (player kart).
  int ld = race_.karts[race_.playerIdx].lapsDone;
  if (ld != lastPlayerLaps_) {
    lastPlayerLaps_ = ld;
    if (race_.karts[race_.playerIdx].finished) {
      hudMsg_ = "FINISH!";
    } else if (ld + 1 == race_.laps) {
      hudMsg_ = "FINAL LAP!";
    } else {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "LAP %d DONE", ld);
      hudMsg_ = buf;
    }
    hudMsgT_ = 2.2f;
    audio_.playEvent(3);
  }

  // Item pickup flash.
  int li = race_.karts[race_.playerIdx].lastItem;
  if (li != lastItem_) {
    lastItem_ = li;
    if (li >= 0) {
      hudMsg_ = li == 0 ? "BOOST!" : (li == 1 ? "MEGA BOOST!" : "BOO!");
      hudMsgT_ = 1.6f;
      audio_.playEvent(2);
    }
  }

  // Boost whoosh on boostTimer jumps.
  float bt = race_.karts[race_.playerIdx].boostTimer;
  if (bt > prevBoost_ + 0.05f) audio_.playEvent(4);
  prevBoost_ = bt;

  // B3: collision bump (player involved in a significant contact this
  // tick — race.cpp sets the flag; the rebound itself is the visual).
  if (race_.playerBump) audio_.playEvent(6);

  // BOO victim flash: the player got slowed by a NEARBY rival's item. The
  // old build slowed the whole field silently — playtest-3: "slowed without
  // a reason". Now the victim sees why.
  float st = race_.karts[race_.playerIdx].slowTimer;
  if (st > prevSlow_ + 0.05f) {
    hudMsg_ = "BOO! SLOWED BY RIVAL";
    hudMsgT_ = 1.8f;
    audio_.playEvent(2);
  }
  prevSlow_ = st;
}

// --------------------------------------------------------------------------
// HUD
// --------------------------------------------------------------------------

void Game::buildHud() {
  hud_.begin(int(width_), int(height_));
  const Vec4 white{1, 1, 1, 1};
  const Vec4 gold{0.95f, 0.80f, 0.30f, 1};
  const Vec4 dim{0.75f, 0.78f, 0.82f, 1};

  switch (state_) {
    case kMenu: {
      const float cx = float(width_) * 0.5f;
      hud_.textCentered(cx, 55.f, 6.0f, gold, "NITRO KART");
      hud_.textCentered(cx, 135.f, 2.0f, white, "A 3D KART RACER IN VULKAN");

      // --- B1/B4/B5 picker: three scannable rows; the selected row is
      // highlighted (gold + ">") and carries a "< >" cycle hint.
      char vals[3][48];
      std::snprintf(vals[0], sizeof(vals[0]), "%s",
                    Track::layouts()[race_.layoutIdx].name);
      std::snprintf(vals[1], sizeof(vals[1]), "%s",
                    kartClassAt(race_.kartClass).name);
      std::snprintf(vals[2], sizeof(vals[2]), "%d LAPS", race_.laps);
      const char* labels[3] = {"COURSE", "KART", "LAPS"};
      const float py = 205.f;
      for (int r = 0; r < 3; r++) {
        const bool sel = (r == menuRow_);
        const float rx = cx - 235.f;
        const Vec4 col = sel ? gold : dim;
        hud_.textf(rx, py + r * 46.f, 1.5f, col, sel ? "> " : "   ");
        hud_.textf(rx + 27.f, py + r * 46.f, 1.5f, col, labels[r]);
        const float vw = hud_.textf(rx + 130.f, py + r * 46.f, 2.0f,
                                    sel ? gold : white, vals[r]);
        if (sel)
          hud_.textf(rx + 130.f + vw + 22.f, py + r * 46.f, 1.5f, dim, "<  >");
      }
      // Scannable description of the selected option (INSPIRATION §3.3:
      // punchy cards, not walls of text).
      char infoBuf[64];
      const char* info = "";
      if (menuRow_ == 1) {
        info = kartClassAt(race_.kartClass).blurb;
      } else if (menuRow_ == 0) {
        std::snprintf(infoBuf, sizeof(infoBuf), "%.0f m per lap",
                      race_.track.totalLen);
        info = infoBuf;
      }
      if (info[0]) hud_.textCentered(cx, 348.f, 1.3f, dim, info);

      if (std::sin(menuT_ * 3.f) > -0.4f) {
        hud_.textCentered(cx, 408.f, 2.5f, gold, "PRESS ENTER TO RACE");
      }
      const float y = float(height_) - 150.f;
      hud_.textCentered(cx, y, 1.5f, dim,
                        "UP / DOWN  SELECT      LEFT / RIGHT  CHANGE");
      hud_.textCentered(cx, y + 24.f, 1.5f, dim,
                        "W/S THROTTLE+BRAKE    A/D STEER    SHIFT DRIFT");
      hud_.textCentered(cx, y + 48.f, 1.5f, dim,
                        "ENTER START   ESC QUIT   R RESTART   M MUTE");
      break;
    }
    case kRacing: {
      // Lap + position (top-left).
      const Kart& p = race_.karts[race_.playerIdx];
      hud_.textf(16, 12, 2.0f, white, "LAP %d/%d",
                 std::min(p.lapsDone + 1, race_.laps), race_.laps);
      hud_.textf(16, 40, 2.0f, white, "POS %d/%d", race_.playerPosition(),
                 Race::kKarts);

      // Time + best lap (top-right).
      std::string timeStr = fmtTime(race_.time);
      float tw = timeStr.size() * 9.f * 2.f;
      hud_.text(float(width_) - tw - 16, 12, 2.0f, white, timeStr);
      if (p.bestLap < 1e8f) {
        std::string best = fmtTime(p.bestLap);
        float bw = best.size() * 9.f * 1.5f;
        hud_.textf(float(width_) - bw - 16, 44, 1.5f, dim, "BEST %s", best.c_str());
      }

      // Speed (bottom-left).
      hud_.textf(16, float(height_) - 44, 2.0f, white, "%d KM/H",
                 int(std::fabs(p.speed) * 3.6f));

      // Drift charge meter (above the speed): stage-coloured fill while
      // drifting — grey (charging) -> blue -> orange -> purple (max charge).
      // Release past the first stage fires the mini-turbo.
      if (p.drifting) {
        const float mx = 16.f, my = float(height_) - 66.f;
        const float mw = 130.f, mh = 8.f;
        hud_.rect(mx, my, mw, mh, Vec4{0.08f, 0.08f, 0.10f, 1}); // track
        float frac = p.driftCharge / 2.6f;
        if (frac > 1.f) frac = 1.f;
        Vec4 stage = p.driftCharge < 0.7f ? Vec4{0.45f, 0.50f, 0.62f, 1}
                   : p.driftCharge < 1.4f ? Vec4{0.30f, 0.55f, 0.95f, 1}
                   : p.driftCharge < 2.1f ? Vec4{0.95f, 0.60f, 0.20f, 1}
                                          : Vec4{0.78f, 0.38f, 0.88f, 1};
        hud_.rect(mx, my, mw * frac, mh, stage);
      }

      // Countdown / GO / messages (center).
      if (race_.isCountdown()) {
        int c = int(std::ceil(race_.countdown));
        hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.30f, 8.0f,
                          gold, std::to_string(c));
      } else if (race_.goFlash > 0.f) {
        hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.30f, 6.0f,
                          Vec4{0.3f, 0.9f, 0.4f, 1}, "GO!");
      } else if (hudMsgT_ > 0.f) {
        hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.30f, 3.0f,
                          gold, hudMsg_);
        hudMsgT_ -= 1.f / 60.f;
      }
      if (p.boostTimer > 0.05f) {
        hud_.textCentered(float(width_) * 0.5f, float(height_) - 60.f, 2.0f,
                          Vec4{0.95f, 0.72f, 0.2f, 1}, "BOOST!");
      } else if (p.slowTimer > 0.05f) {
        hud_.textCentered(float(width_) * 0.5f, float(height_) - 60.f, 2.0f,
                          Vec4{0.7f, 0.5f, 0.9f, 1}, "SLOWED!");
      }
      break;
    }
    case kPaused: {
      hud_.rect(0, 0, float(width_), float(height_), Vec4{0.05f, 0.06f, 0.08f, 1});
      hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.35f, 5.0f,
                        white, "PAUSED");
      hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.50f, 2.0f,
                        dim, "ENTER / ESC  RESUME    R  RESTART");
      break;
    }
    case kResults: {
      hud_.rect(0, 0, float(width_), float(height_), Vec4{0.05f, 0.06f, 0.08f, 1});
      hud_.textCentered(float(width_) * 0.5f, 80.f, 4.0f, gold, "RESULTS");
      float y = float(height_) * 0.30f;
      for (int i = 0; i < Race::kKarts; i++) {
        const Kart& k = race_.karts[race_.standings[i]];
        char line[80];
        if (k.finished) {
          std::snprintf(line, sizeof(line), "%d.  %-6s  %s", i + 1, k.name,
                        fmtTime(k.finishTime).c_str());
        } else {
          std::snprintf(line, sizeof(line), "%d.  %-6s  LAP %d", i + 1, k.name,
                        k.lapsDone);
        }
        hud_.textCentered(float(width_) * 0.5f, y + float(i) * 34.f, 2.0f,
                          i == 0 ? Vec4{0.3f, 0.9f, 0.4f, 1} : white, line);
      }
      // Player place headline.
      char headline[48];
      std::snprintf(headline, sizeof(headline), "YOU FINISHED %d%s",
                    race_.playerPosition(),
                    race_.playerPosition() == 1 ? "ST!" : "TH!");
      hud_.textCentered(float(width_) * 0.5f, float(height_) * 0.55f, 2.5f,
                        gold, headline);
      if (std::sin(totalTime_ * 3.f) > -0.4f) {
        hud_.textCentered(float(width_) * 0.5f, float(height_) - 90.f, 2.0f,
                          dim, "ENTER  RACE AGAIN     ESC  QUIT");
      }
      break;
    }
  }

  // Minimap in every in-race state.
  if (state_ != kMenu) renderMinimap(hud_);
}

void Game::renderMinimap(HudBatcher& hud) {
  const float mw = 170.f, mh = 120.f;
  float mx = float(width_) - mw - 14.f;
  float my = float(height_) - mh - 14.f;
  hud.rect(mx - 4, my - 4, mw + 8, mh + 8, Vec4{0.05f, 0.06f, 0.08f, 1});

  float spanX = std::max(1.f, bMaxX_ - bMinX_);
  float spanZ = std::max(1.f, bMaxZ_ - bMinZ_);
  float s = std::min((mw - 8) / spanX, (mh - 8) / spanZ);
  auto mapX = [&](float x) { return mx + 4 + (x - bMinX_) * s; };
  auto mapZ = [&](float z) { return my + 4 + (z - bMinZ_) * s; };

  // Road: dots along the centerline.
  const Vec4 road{0.50f, 0.55f, 0.62f, 1};
  for (size_t i = 0; i < race_.track.centerline.size(); i += 4) {
    const auto& p = race_.track.centerline[i];
    hud.rect(mapX(p.x) - 1, mapZ(p.z) - 1, 2, 2, road);
  }

  // Karts: player biggest.
  for (int i = 0; i < Race::kKarts; i++) {
    const Kart& k = race_.karts[i];
    float r = i == race_.playerIdx ? 2.5f : 1.5f;
    Vec4 c = i == race_.playerIdx ? Vec4{1, 0.4f, 0.35f, 1} : k.color;
    hud.rect(mapX(k.pos.x) - r, mapZ(k.pos.z) - r, r * 2, r * 2, c);
  }
}

} // namespace nk
