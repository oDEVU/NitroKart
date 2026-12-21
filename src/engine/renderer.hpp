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
  //   beginFrame(ubo, &imageIndex) -> drawSky/drawMesh (scene pass)
  //   -> runPost(hudVerts)  [bright/blur/composite + HUD, ends all passes]
  //   -> endFrame(f, imageIndex)  [submit + present]
  uint32_t currentFrame() const { return frame_; }
  bool beginFrame(const SceneUBO& ubo, uint32_t* imageIndexOut);
  void drawSky();
  void drawMesh(const Mesh& mesh, const Mat4& model, const Vec4& tint);
  // Bloom chain + composite + HUD. Call AFTER the scene meshes and BEFORE
  // endFrame. Ends the scene render pass, runs bright/blur/composite, draws
  // the HUD in the composite pass, and ends it (-> PRESENT_SRC).
  void runPost(const std::vector<HudVertex>& hudVerts);
  void endFrame(uint32_t frame, uint32_t imageIndex);
  void waitIdle();

  // Meshes (uploaded once, drawn many times)
  Mesh createMesh(const std::vector<Vertex>& verts);
  void destroyMesh(Mesh& mesh);

  uint32_t imageCount() const { return ctx_.imageCount(); }
  // DEBUG ONLY (--dump-post): read back AO/depth/scene images to raw files.
  void debugDumpPost(const char* dir) { ctx_.debugDumpPost(dir); }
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
  VkPipelineLayout post1Layout_ = VK_NULL_HANDLE; // 1 sampler + push(params)
  VkPipelineLayout post2Layout_ = VK_NULL_HANDLE; // 3 samplers + push(params,res)
  VkPipelineLayout ssaoLayout_ = VK_NULL_HANDLE;  // scene UBO + depth sampler + push
  VkPipeline scenePipe_ = VK_NULL_HANDLE;
  VkPipeline skyPipe_ = VK_NULL_HANDLE;
  VkPipeline hudPipe_ = VK_NULL_HANDLE;     // drawn inside the composite pass
  VkPipeline brightPipe_ = VK_NULL_HANDLE;
  VkPipeline blurPipe_ = VK_NULL_HANDLE;
  VkPipeline compositePipe_ = VK_NULL_HANDLE;
  VkPipeline ssaoPipe_ = VK_NULL_HANDLE;
  uint32_t imageIndex_ = 0; // acquired swapchain image (for the composite FB)

  // HUD dynamic vertex ring (host visible + coherent)
  static constexpr uint32_t kHudCapacity = 4096 * 6; // vertices
  VkBuffer hudBuffers_[kMaxFIF] = {};
  VkDeviceMemory hudMem_[kMaxFIF] = {};
  HudVertex* hudPtrs_[kMaxFIF] = {};
};

} // namespace nk