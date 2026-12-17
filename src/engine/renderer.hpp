// renderer.hpp — high-level rendering API (pipelines, meshes, HUD, sky).
#pragma once

#include "vulkan_context.hpp"
#include "mesh.hpp"
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include <cstdint>

struct SDL_Window;

namespace nk {

class Renderer {
public:
  bool init(SDL_Window* window, uint32_t w, uint32_t h, bool validation,
            std::string* err);
  void shutdown();
  bool resize(uint32_t w, uint32_t h, std::string* err);

  // Frame flow:
  //   uint32_t f = currentFrame();
  //   beginFrame(ubo, &imageIndex) -> draws -> endFrame(f, imageIndex)
  uint32_t currentFrame() const { return frame_; }
  bool beginFrame(const SceneUBO& ubo, uint32_t* imageIndexOut);
  void drawSky();
  void drawMesh(const Mesh& mesh, const Mat4& model, const Vec4& tint);
  void drawHud(const std::vector<HudVertex>& verts);
  void endFrame(uint32_t frame, uint32_t imageIndex);
  void waitIdle();

  // Meshes (uploaded once, drawn many times)
  Mesh createMesh(const std::vector<Vertex>& verts);
  void destroyMesh(Mesh& mesh);

  uint32_t imageCount() const { return ctx_.imageCount(); }
  VkExtent2D extent() const { return ctx_.extent(); }
  void setClearColor(Vec4 c);
  VulkanContext& ctx() { return ctx_; }

private:
  static constexpr uint32_t kMaxFIF = VulkanContext::kMaxFramesInFlight;

  bool createPipelines(std::string* err);
  void destroyPipelines();
  bool createHudBuffers();
  void destroyHudBuffers();

  VulkanContext ctx_;
  uint32_t frame_ = 0;

  VkPipelineLayout sceneLayout_ = VK_NULL_HANDLE; // UBO + push(model,tint)
  VkPipelineLayout hudLayout_ = VK_NULL_HANDLE;   // font sampler
  VkPipeline scenePipe_ = VK_NULL_HANDLE;
  VkPipeline skyPipe_ = VK_NULL_HANDLE;
  VkPipeline hudPipe_ = VK_NULL_HANDLE;

  // HUD dynamic vertex ring (host visible + coherent)
  static constexpr uint32_t kHudCapacity = 4096 * 6; // vertices
  VkBuffer hudBuffers_[kMaxFIF] = {};
  VkDeviceMemory hudMem_[kMaxFIF] = {};
  HudVertex* hudPtrs_[kMaxFIF] = {};
};

} // namespace nk