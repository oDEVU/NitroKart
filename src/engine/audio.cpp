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

void AudioEngine::setScreech(float intensity) {
  screech_ = std::clamp(intensity, 0.f, 1.f);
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
  // B3: collision bump (short low thud + noise crack) and continuous
  // drift screech (resonant noise + tonal carrier, intensity-driven).
  bool bump = false;
  float bumpAmp = 0.f;
  float bumpPhase = 0.f;
  float screechVolSmooth = 0.f;
  float screechNoise = 0.f;
  float screechPhase = 0.f;

  auto whiteNoise = [&]() {
    // xorshift32 -> [-1,1]
    noiseState ^= noiseState << 13;
    noiseState ^= noiseState >> 17;
    noiseState ^= noiseState << 5;
    return float(int32_t(noiseState)) * (1.f / 2147483648.f);
  };

  while (running_) {
    // Latch a pending event. Layers are independent now (notes + whoosh +
    // bump can overlap): the old `!whoosh` gate silently DROPPED any event
    // latched during a whoosh — fine when the whoosh died in 3 ms, but it
    // would eat lap/item tones once the whoosh tail is audible (~0.2 s).
    int ev = pendingEvent_.exchange(-1);
    if (ev >= 0) {
      notes = nullptr; // any new event cancels an in-progress tone run
      switch (ev) {
        case 0: notes = kCountdownNotes; noteCount = 1; break;
        case 1: notes = kGoNotes; noteCount = 1; break;
        case 2: notes = kItemNotes; noteCount = 2; break;
        case 3: notes = kLapNotes; noteCount = 1; break;
        case 5: notes = kFanfareNotes; noteCount = 4; break;
        case 4: whoosh = true; whooshAmp = 0.5f; break;
        case 6: bump = true; bumpAmp = 0.6f; bumpPhase = 0.f; break;
        default: break;
      }
      if (notes) {
        noteIdx = 0;
        noteT = 0.f;
        tonePhase = 0.f;
      }
    }

    bool muted = muted_;
    float sn = speedNorm_;
    float scAmt = screech_; // cached per chunk (was: unused boostTarget)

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

      // --- B3: collision bump (event 6): short low thud + noise crack.
      // Decay per SAMPLE: 0.9996 -> ~0.2 s audible tail (the old whoosh
      // decayed 0.965/sample = ~3 ms = an inaudible click; fixed below).
      if (bump) {
        bumpPhase += 2.f * float(kPi) * 108.f / float(kRate);
        if (bumpPhase > float(kPi) * 2.f) bumpPhase -= float(kPi) * 2.f;
        bumpAmp *= 0.9996f;
        s += std::sin(bumpPhase) * bumpAmp * 0.55f;
        s += std::sin(bumpPhase * 2.7f) * bumpAmp * 0.2f; // metallic edge
        s += whiteNoise() * bumpAmp * 0.25f;              // impact crack
        if (bumpAmp < 0.01f) bump = false;
      }

      // --- B3: drift screech (continuous, intensity-driven): resonant
      // noise + tonal carrier reads as tire squeal; freq rises with slide
      // intensity, volume ramps in/out over ~30 ms so drifts don't pop.
      float scT = muted ? 0.f : scAmt * 0.22f;
      screechVolSmooth += (scT - screechVolSmooth) * 0.003f;
      screechNoise += (whiteNoise() - screechNoise) * 0.45f;
      screechPhase += 2.f * float(kPi) * (940.f + 380.f * scAmt) / float(kRate);
      if (screechPhase > float(kPi) * 2.f) screechPhase -= float(kPi) * 2.f;
      s += (std::sin(screechPhase) * 0.55f + screechNoise * 0.45f) *
           screechVolSmooth;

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
        // Decay per SAMPLE: 0.9995 -> ~0.2 s audible tail. (The old 0.965
        // decayed to nothing in ~3 ms — the "boost whoosh" was an
        // inaudible click, found during the B3 audio pass.)
        whooshAmp *= 0.9995f;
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
