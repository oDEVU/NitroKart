// main.cpp — NITRO KART entry point.
//
// v0 (bootstrap): opens a window, initializes the Vulkan renderer and runs
// a clear-only frame loop to validate the toolchain. Game logic lands on
// top of this in the next steps.
#include <SDL3/SDL.h>
#include "engine/renderer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
  uint32_t width = 1280, height = 720;
  bool validation = false;
  for (int i = 1; i < argc; i++) {
    if (std::string(argv[i]) == "--validate") validation = true;
    else if (std::string(argv[i]) == "--width" && i + 1 < argc) width = std::atoi(argv[++i]);
    else if (std::string(argv[i]) == "--height" && i + 1 < argc) height = std::atoi(argv[++i]);
  }

  if (!SDL_Init(SDL_INIT_VIDEO)) {
    std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
    return 1;
  }

  SDL_Window* window = SDL_CreateWindow("NITRO KART", (int)width, (int)height, 0);
  if (!window) {
    std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  nk::Renderer renderer;
  std::string err;
  if (!renderer.init(window, width, height, validation, &err)) {
    std::fprintf(stderr, "Renderer init failed: %s\n", err.c_str());
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 1;
  }
  std::printf("[nitro-kart] renderer initialized OK (device: %s)\n", "see --validate output");

  // Bootstrap frame loop: clear color only, runs until window closed or 3s.
  nk::SceneUBO ubo{};
  uint64_t start = SDL_GetTicksNS();
  bool running = true;
  int frames = 0;
  while (running && SDL_GetTicksNS() - start < 3'000'000'000ull) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE)
        running = false;
    }
    uint32_t imageIndex;
    if (!renderer.beginFrame(ubo, &imageIndex)) {
      std::fprintf(stderr, "beginFrame failed\n");
      running = false;
      break;
    }
    renderer.endFrame(renderer.currentFrame(), imageIndex);
    frames++;
    // small frame pacing so we don't spin the GPU
    SDL_Delay(16);
  }

  std::printf("[nitro-kart] bootstrap frames rendered: %d\n", frames);
  renderer.waitIdle();
  renderer.shutdown();
  SDL_DestroyWindow(window);
  SDL_Quit();
  return frames > 0 ? 0 : 1;
}