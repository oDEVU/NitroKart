// vulkan_context.hpp — low-level Vulkan: instance, device, swapchain,
// render pass, depth, descriptor pool/sets, UBO ring, sync, transfers.
#pragma once

#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include <cstdint>
#include "../math/math.hpp"

struct SDL_Window; // SDL3 opaque type

namespace nk {

const char* vkResultName(VkResult r); // defined below, used by helpers

// Scene UBO — must match the layout in scene.vert / scene.frag / sky.frag.
struct SceneUBO {
  Mat4 viewProj;  // 64
  Vec4 lightDir;  // 16  direction TOWARD the sun (normalized)
  Vec4 cameraPos; // 16
  Vec4 fog;       // 16  rgb = fog color, a = density
  Vec4 camFwd;    // 16
  Vec4 camRight;  // 16
  Vec4 camUp;     // 16
  Vec4 timePad;   // 16  x = time, y = tan(fovY/2), z = tan(fovY/2)*aspect
  Vec4 screen;    // 16  x = width px, y = height px (screen-space vignette)
};
static_assert(sizeof(SceneUBO) == 192, "SceneUBO layout broken");

// Push constants for the scene pipeline (model + tint).
struct DrawPush {
  Mat4 model; // 64
  Vec4 tint;  // 16
};
static_assert(sizeof(DrawPush) == 80);

class VulkanContext {
public:
  static constexpr uint32_t kMaxFramesInFlight = 2;

  bool init(SDL_Window* window, uint32_t w, uint32_t h, bool validation,
            std::string* err);
  void shutdown();

  // Accessors
  VkInstance instance() const { return instance_; }
  VkPhysicalDevice physicalDevice() const { return physical_; }
  VkDevice device() const { return device_; }
  VkQueue graphicsQueue() const { return graphicsQ_; }
  VkQueue presentQueue() const { return presentQ_; }
  uint32_t graphicsFamily() const { return gfxFamily_; }
  uint32_t presentFamily() const { return presentFamily_; }
  uint32_t imageCount() const { return imageCount_; }
  VkExtent2D extent() const { return extent_; }
  VkFormat surfaceFormat() const { return format_; }
  VkRenderPass renderPass() const { return renderPass_; }
  VkDescriptorSetLayout sceneSetLayout() const { return sceneDSLayout_; }
  VkDescriptorSetLayout hudSetLayout() const { return hudDSLayout_; }
  VkSampler fontSampler() const { return fontSampler_; }
  VkDescriptorSet hudDescriptorSet() const { return hudSet_; }
  uint32_t currentFrame() const { return currentFrame_; }
  void setClearColor(float r, float g, float b, float a) {
    clearColor_ = {{r, g, b, a}};
  }
  uint32_t maxPushConstants() const { return maxPushSize_; }

  // Frame loop helpers
  // Waits the in-flight fence, resets/allocates the command buffer and
  // acquires a swapchain image (recreating the swapchain if needed).
  // Returns false only if recreation failed.
  bool beginFrame(uint32_t* imageIndexOut);
  void endFrame(uint32_t frame); // ends render pass + submits
  void present(uint32_t frame, uint32_t imageIndex);
  void waitIdle();

  VkCommandBuffer commandBuffer(uint32_t frame) const { return cmdBuffs_[frame]; }

  // Resources
  VkDescriptorSet sceneDescriptorSet(uint32_t frame) const { return sceneSets_[frame]; }
  SceneUBO* uniformPointer(uint32_t frame) const { return uboPtrs_[frame]; }

  bool createVertexBuffer(const void* data, size_t size, VkBuffer* outBuf,
                          VkDeviceMemory* outMem);
  void destroyVertexBuffer(VkBuffer buf, VkDeviceMemory mem);

  // One-shot image upload (font atlas at init). Records its own commands.
  bool uploadImage(const void* data, uint32_t w, uint32_t h, VkFormat fmt,
                   VkImage* outImage, VkDeviceMemory* outMem,
                   VkImageView* outView);

  bool resize(uint32_t w, uint32_t h, std::string* err);

private:
  bool createInstance(bool validation, std::string* err);
  bool createSurface();
  bool pickPhysicalDevice(std::string* err);
  bool createLogicalDevice(std::string* err);
  bool createSwapchain(uint32_t w, uint32_t h, std::string* err);
  void destroySwapchain();
  bool createFramebuffers(std::string* err);
  bool createDepth(uint32_t w, uint32_t h, std::string* err);
  void destroyDepth();
  bool createRenderPass();
  bool createDescriptorResources();
  bool createUniformBuffers();
  bool createSync();
  bool createTransferResources();
  uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props);
  bool allocMemory(VkDeviceSize size, uint32_t typeFilter, VkMemoryPropertyFlags props,
                   VkDeviceMemory* out);
  bool createFontSampler();
  bool createFontAtlas();

  SDL_Window* window_ = nullptr;
  uint32_t winW_ = 1280, winH_ = 720;
  float bestScore_ = 0;

  VkInstance instance_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_ = VK_NULL_HANDLE;
  VkDevice device_ = VK_NULL_HANDLE;
  VkQueue graphicsQ_ = VK_NULL_HANDLE, presentQ_ = VK_NULL_HANDLE;
  uint32_t gfxFamily_ = 0, presentFamily_ = 0;
  uint32_t maxPushSize_ = 0;

  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  uint32_t imageCount_ = 0;
  VkFormat format_ = VK_FORMAT_UNDEFINED;
  VkExtent2D extent_ = {0, 0};
  std::vector<VkImageView> swapchainViews_;
  std::vector<VkFramebuffer> framebuffers_;
  VkClearColorValue clearColor_ = {{0.62f, 0.72f, 0.86f, 1.0f}}; // horizon-ish

  VkImage depthImage_ = VK_NULL_HANDLE;
  VkDeviceMemory depthMem_ = VK_NULL_HANDLE;
  VkImageView depthView_ = VK_NULL_HANDLE;

  VkRenderPass renderPass_ = VK_NULL_HANDLE;

  VkDescriptorSetLayout sceneDSLayout_ = VK_NULL_HANDLE, hudDSLayout_ = VK_NULL_HANDLE;
  VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
  VkDescriptorSet sceneSets_[kMaxFramesInFlight] = {};
  VkDescriptorSet hudSet_ = VK_NULL_HANDLE;

  // UBO ring (host visible, coherent)
  VkBuffer uboBuffers_[kMaxFramesInFlight] = {};
  VkDeviceMemory uboMem_[kMaxFramesInFlight] = {};
  SceneUBO* uboPtrs_[kMaxFramesInFlight] = {};

  // Font atlas
  VkImage fontImage_ = VK_NULL_HANDLE;
  VkDeviceMemory fontMem_ = VK_NULL_HANDLE;
  VkImageView fontView_ = VK_NULL_HANDLE;
  VkSampler fontSampler_ = VK_NULL_HANDLE;

  // Per-frame command buffers + sync
  VkCommandPool cmdPools_[kMaxFramesInFlight] = {}; // one pool per frame-in-flight slot
  VkCommandPool transferPool_ = VK_NULL_HANDLE;
  VkCommandBuffer cmdBuffs_[kMaxFramesInFlight] = {};
  VkFence inFlightFences_[kMaxFramesInFlight] = {};
  VkSemaphore imageAvailableSem_[kMaxFramesInFlight] = {};
  VkSemaphore renderFinishedSem_[kMaxFramesInFlight] = {};
  uint32_t currentFrame_ = 0;
};

} // namespace nk