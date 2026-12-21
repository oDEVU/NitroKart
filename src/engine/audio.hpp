// audio.hpp — procedural SDL3 audio (engine hum, beeps, whoosh, fanfare).
// Everything is synthesized on a background thread; no audio assets.
#pragma once

#include <atomic>
#include <thread>
#include <cstdint>

namespace nk {

class AudioEngine {
public:
  bool init(); // false = audio unavailable; the game keeps running silently
  void shutdown();
  bool ok() const { return ok_; }

  // Called every frame from the game loop.
  void setEngine(float speedNorm, bool boosting);
  // B3: continuous drift screech layer (tire squeal). intensity 0..1 from
  // the player's drift slip; the audio thread ramps it in/out smoothly.
  // Continuous (not a one-shot) because a drift lasts seconds — a burst
  // would cut off mid-slide.
  void setScreech(float intensity);
  // One-shot sounds: 0=countdown beep, 1=GO, 2=item pickup, 3=lap,
  // 4=boost whoosh, 5=finish fanfare, 6=collision bump.
  void playEvent(int event);
  void setMuted(bool m) { muted_ = m; }

private:
  void threadMain();

  bool ok_ = false;
  std::atomic<float> speedNorm_{0.f};
  std::atomic<bool> boosting_{false};
  std::atomic<float> screech_{0.f};
  std::atomic<bool> muted_{false};
  std::atomic<int> pendingEvent_{-1};
  std::atomic<bool> running_{false};
  std::thread th_;
  uint32_t devId_ = 0;
  void* stream_ = nullptr; // SDL_AudioStream*
};

} // namespace nk
