// audio.cpp — procedural synthesis via SDL3 audio streams.
//
// SDL3 3.4.20 model: open a playback device, create an SDL_AudioStream that
// converts from our source format (S16 mono 44.1k) to the device format,
// bind it, and feed it from a background thread. No audio files involved.
#include "audio.hpp"
#include "../math/math.hpp"
#include <SDL3/SDL_audio.h>
#include <cmath>
#include <cstring>
#include <vector>
#include <algorithm>
#include <chrono>

namespace nk {

namespace {

struct Note {
  float freq;
  float dur;
};

// One-shot event note tables.
const Note kCountdownNotes[] = {{660.f, 0.16f}};
const Note kGoNotes[] = {{880.f, 0.30f}};
const Note kItemNotes[] = {{1046.f, 0.09f}, {1318.f, 0.14f}};
const Note kLapNotes[] = {{1568.f, 0.20f}};
const Note kFanfareNotes[] = {{523.f, 0.16f}, {659.f, 0.16f},
                              {784.f, 0.16f}, {1046.f, 0.42f}};

const int kRate = 44100;
constexpr int kChunk = 1024; // ~23 ms per chunk

} // namespace

bool AudioEngine::init() {
  SDL_AudioSpec devSpec{};
  devId_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
  if (devId_ == 0) return false; // no audio device: run silently

  int sampleFrames = 0;
  if (!SDL_GetAudioDeviceFormat(devId_, &devSpec, &sampleFrames)) {
    SDL_CloseAudioDevice(devId_);
    devId_ = 0;
    return false;
  }

  SDL_AudioSpec src{};
  src.format = SDL_AUDIO_S16;
  src.channels = 1;
  src.freq = kRate;
  SDL_AudioStream* stream = SDL_CreateAudioStream(&src, &devSpec);
  if (!stream) {
    SDL_CloseAudioDevice(devId_);
    devId_ = 0;
    return false;
  }
  if (!SDL_BindAudioStream(devId_, stream)) {
    SDL_DestroyAudioStream(stream);
    SDL_CloseAudioDevice(devId_);
    devId_ = 0;
    return false;
  }
  stream_ = stream;
  running_ = true;
  th_ = std::thread(&AudioEngine::threadMain, this);
  ok_ = true;
  return true;
}

void AudioEngine::shutdown() {
  running_ = false;
  if (th_.joinable()) th_.join();
  if (stream_) {
    SDL_UnbindAudioStream((SDL_AudioStream*)stream_);
    SDL_DestroyAudioStream((SDL_AudioStream*)stream_);
    stream_ = nullptr;
  }
  if (devId_) {
    SDL_CloseAudioDevice(devId_);
    devId_ = 0;
  }
  ok_ = false;
}

void AudioEngine::setEngine(float speedNorm, bool boosting) {
  speedNorm_ = std::clamp(speedNorm, 0.f, 1.f);
  boosting_ = boosting;
}

void AudioEngine::playEvent(int event) {
  if (muted_) return;
  pendingEvent_ = event;
}

void AudioEngine::threadMain() {
  SDL_AudioStream* stream = (SDL_AudioStream*)stream_;
  std::vector<int16_t> buf(kChunk);

  float enginePhase = 0.f;
  float engineVolSmooth = 0.f;
  float boostNoise = 0.f;
  uint32_t noiseState = 0x12345678u;

  // Event playback state.
  const Note* notes = nullptr;
  int noteCount = 0;
  int noteIdx = 0;
  float noteT = 0.f;
  float tonePhase = 0.f;
  bool whoosh = false;
  float whooshAmp = 0.f;

  auto whiteNoise = [&]() {
    // xorshift32 -> [-1,1]
    noiseState ^= noiseState << 13;
    noiseState ^= noiseState >> 17;
    noiseState ^= noiseState << 5;
    return float(int32_t(noiseState)) * (1.f / 2147483648.f);
  };

  while (running_) {
    // Latch a pending event.
    int ev = pendingEvent_.exchange(-1);
    if (ev >= 0 && !whoosh) {
      notes = nullptr;
      switch (ev) {
        case 0: notes = kCountdownNotes; noteCount = 1; break;
        case 1: notes = kGoNotes; noteCount = 1; break;
        case 2: notes = kItemNotes; noteCount = 2; break;
        case 3: notes = kLapNotes; noteCount = 1; break;
        case 5: notes = kFanfareNotes; noteCount = 4; break;
        case 4: whoosh = true; whooshAmp = 0.5f; break;
      }
      if (notes) {
        noteIdx = 0;
        noteT = 0.f;
        tonePhase = 0.f;
      }
    }

    bool muted = muted_;
    float sn = speedNorm_;
    float boostTarget = boosting_ ? 1.f : 0.f;

    for (int i = 0; i < kChunk; i++) {
      float s = 0.f;

      // --- engine hum: sawtooth + octave sine ---
      float freq = 55.f + sn * 140.f;
      enginePhase += 2.f * float(kPi) * freq / float(kRate);
      if (enginePhase > float(kPi)) enginePhase -= 2.f * float(kPi);
      float saw = enginePhase / float(kPi) - 1.f; // [-1,1]
      float targetVol = muted ? 0.f : (0.10f + 0.38f * sn);
      engineVolSmooth += (targetVol - engineVolSmooth) * 0.02f;
      s += saw * engineVolSmooth * 0.5f;
      s += std::sin(enginePhase * 2.f) * engineVolSmooth * 0.2f;

      // --- boost whoosh layer (noise through one-pole lowpass) ---
      boostNoise += (whiteNoise() - boostNoise) * 0.25f;
      float boostAmt = boosting_ ? 1.f : 0.f;
      s += boostNoise * boostAmt * 0.10f;

      // --- one-shot event tones ---
      if (notes && noteIdx < noteCount) {
        float dur = notes[noteIdx].dur;
        tonePhase += 2.f * float(kPi) * notes[noteIdx].freq / float(kRate);
        if (tonePhase > float(kPi) * 2.f) tonePhase -= float(kPi) * 2.f;
        // Envelope: quick attack, linear decay.
        float env = std::min(1.f, noteT / 0.01f) * (1.f - 0.7f * (noteT / dur));
        s += std::sin(tonePhase) * env * 0.45f;
        noteT += 1.f / float(kRate);
        if (noteT >= dur) {
          noteIdx++;
          noteT = 0.f;
          tonePhase = 0.f;
        }
      }
      if (whoosh) {
        whooshAmp *= 0.965f;
        s += whiteNoise() * whooshAmp * 0.4f;
        if (whooshAmp < 0.01f) whoosh = false;
      }

      s = std::clamp(s, -1.f, 1.f);
      buf[i] = (int16_t)(s * 30000.f);
    }

    if (stream && !muted) {
      SDL_PutAudioStreamData(stream, buf.data(), int(kChunk * sizeof(int16_t)));
    }
    // Pace ourselves to EXACTLY the sample rate: kChunk samples per
    // kChunk/kRate seconds. The old fixed 20 ms sleep fed ~51 k samples/s
    // against a 44.1 k/s drain, so the surplus piled up in the stream
    // buffer forever (unbounded growth + growing latency over a session).
    std::this_thread::sleep_for(
        std::chrono::microseconds(int64_t(kChunk) * 1000000 / int64_t(kRate)));
  }
}

} // namespace nk
