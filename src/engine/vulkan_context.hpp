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
  VkRenderPass renderPass() const { return renderPass_; } // scene: offscreen + depth
  // Post-processing render passes (bright/blur share postRP_; composite also
  // hosts the HUD draw).
  VkRenderPass postRenderPass() const { return postRP_; }
  VkRenderPass compositeRenderPass() const { return compositeRP_; }
  VkDescriptorSetLayout sceneSetLayout() const { return sceneDSLayout_; }
  VkDescriptorSetLayout hudSetLayout() const { return hudDSLayout_; }
  // Post sampler layouts: 1 sampler (bright/blur) / 2 samplers (composite).
  VkDescriptorSetLayout post1SetLayout() const { return post1DSLayout_; }
  VkDescriptorSetLayout post2SetLayout() const { return post2DSLayout_; }
  VkSampler fontSampler() const { return fontSampler_; }
  VkSampler postSampler() const { return postSampler_; }
  VkDescriptorSet hudDescriptorSet() const { return hudSet_; }
  // Post descriptor sets (bright reads offscreen; blurH reads bloomA, blurV
  // reads bloomB; composite reads offscreen + bloomC).
  VkDescriptorSet brightSet() const { return brightSet_; }
  VkDescriptorSet blurSetA() const { return blurSetA_; }
  VkDescriptorSet blurSetB() const { return blurSetB_; }
  VkDescriptorSet compositeSet() const { return compositeSet_; }
  // Offscreen scene colour + bloom images (graphics work is serialised by
  // the FIFO present + presentQ idle in beginFrame, so single images are safe).
  VkImageView offscreenView() const { return offscreenView_; }
  VkImageView bloomAView() const { return bloomAView_; }
  VkImageView bloomBView() const { return bloomBView_; }
  VkImageView bloomCView() const { return bloomCView_; }
  // Raw image handles — used by the Renderer for inter-pass image barriers.
  VkImage offscreenImage() const { return offscreenImage_; }
  VkImage bloomAImage() const { return bloomA_; }
  VkImage bloomBImage() const { return bloomB_; }
  VkImage bloomCImage() const { return bloomC_; }
  VkImage depthImage() const { return depthImage_; }
  VkImage aoImage() const { return aoImage_; }
  VkFramebuffer sceneFramebuffer() const { return sceneFB_; }
  VkFramebuffer bloomFramebufferA() const { return bloomFB_A_; }
  VkFramebuffer bloomFramebufferB() const { return bloomFB_B_; }
  VkFramebuffer bloomFramebufferC() const { return bloomFB_C_; }
  VkFramebuffer aoFramebuffer() const { return aoFB_; }
  VkFramebuffer compositeFramebuffer(uint32_t i) const { return compositeFBs_[i]; }
  VkDescriptorSet ssaoSet() const { return ssaoSet_; }
  // Re-bind the post descriptor sets to the current images (init + resize).
  void bindPostSets();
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

  // DEBUG ONLY (--dump-post): read back the post-chain images (half-res AO,
  // full-res depth, full-res scene colour) to raw files for offline analysis.
  // Runs its own one-shot command buffer after the frame is submitted; not
  // used in normal operation. Writes <dir>/ao.rgba, <dir>/depth.f32,
  // <dir>/scene.rgba and <dir>/meta.txt (dims + format).
  void debugDumpPost(const char* dir);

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
  bool createRenderPass();              // scene: offscreen colour + depth
  bool createPostRenderPasses();        // postRP_ / compositeRP_
  bool createOffscreenBloom(std::string* err);
  void destroyOffscreenBloom();
  void destroySceneAndBloomFramebuffers();
  bool createColorImage(VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage,
                        VkImage* img, VkDeviceMemory* mem, VkImageView* view);
  bool createSimpleRenderPass(VkFormat fmt, VkImageLayout init, VkAttachmentLoadOp load,
                              VkImageLayout finalLayout, VkRenderPass* out);
  bool createDescriptorResources();
  bool createUniformBuffers();
  bool createSync();
  bool createTransferResources();
  uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props);
  bool allocMemory(VkDeviceSize size, uint32_t typeFilter, VkMemoryPropertyFlags props,
                   VkDeviceMemory* out);
  bool createFontSampler();
  bool createPostSampler();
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
  std::vector<VkFramebuffer> compositeFBs_; // per swapchain image: composite + HUD
  VkClearColorValue clearColor_ = {{0.62f, 0.72f, 0.86f, 1.0f}}; // horizon-ish

  VkImage depthImage_ = VK_NULL_HANDLE;
  VkDeviceMemory depthMem_ = VK_NULL_HANDLE;
  VkImageView depthView_ = VK_NULL_HANDLE;

  // Offscreen scene colour (bloom source) + three half-res bloom images.
  // One blur iteration (H then V): bright->A, blurH: A->B, blurV: B->C,
  // composite reads C. Every write targets a *fresh* UNDEFINED image, so a
  // single post render pass (initialLayout=UNDEFINED) is layout-correct for
  // all three — no ping-pong layout transitions to juggle.
  VkImage offscreenImage_ = VK_NULL_HANDLE;
  VkDeviceMemory offscreenMem_ = VK_NULL_HANDLE;
  VkImageView offscreenView_ = VK_NULL_HANDLE;
  VkImage bloomA_ = VK_NULL_HANDLE, bloomB_ = VK_NULL_HANDLE, bloomC_ = VK_NULL_HANDLE;
  VkDeviceMemory bloomAMem_ = VK_NULL_HANDLE, bloomBMem_ = VK_NULL_HANDLE,
                  bloomCMem_ = VK_NULL_HANDLE;
  VkImageView bloomAView_ = VK_NULL_HANDLE, bloomBView_ = VK_NULL_HANDLE,
                  bloomCView_ = VK_NULL_HANDLE;
  // SSAO target: half-res AO visibility (written once per frame, sampled by
  // the composite — same single-write pattern as the bloom images).
  VkImage aoImage_ = VK_NULL_HANDLE;
  VkDeviceMemory aoMem_ = VK_NULL_HANDLE;
  VkImageView aoView_ = VK_NULL_HANDLE;

  // Framebuffers: scene (offscreen+depth), bloom A/B/C, AO, composite (per image).
  VkFramebuffer sceneFB_ = VK_NULL_HANDLE;
  VkFramebuffer bloomFB_A_ = VK_NULL_HANDLE, bloomFB_B_ = VK_NULL_HANDLE,
                  bloomFB_C_ = VK_NULL_HANDLE, aoFB_ = VK_NULL_HANDLE;

  VkRenderPass renderPass_ = VK_NULL_HANDLE; // scene
  VkRenderPass postRP_ = VK_NULL_HANDLE, compositeRP_ = VK_NULL_HANDLE;

  VkDescriptorSetLayout sceneDSLayout_ = VK_NULL_HANDLE, hudDSLayout_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout post1DSLayout_ = VK_NULL_HANDLE, post2DSLayout_ = VK_NULL_HANDLE;
  VkSampler postSampler_ = VK_NULL_HANDLE;
  VkSampler depthSampler_ = VK_NULL_HANDLE; // NEAREST: depth reads must not interpolate
  VkDescriptorPool descriptorPool_ = VK_NULL_HANDLE;
  VkDescriptorSet sceneSets_[kMaxFramesInFlight] = {};
  VkDescriptorSet hudSet_ = VK_NULL_HANDLE;
  VkDescriptorSet brightSet_ = VK_NULL_HANDLE, blurSetA_ = VK_NULL_HANDLE,
                  blurSetB_ = VK_NULL_HANDLE, compositeSet_ = VK_NULL_HANDLE,
                  ssaoSet_ = VK_NULL_HANDLE;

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