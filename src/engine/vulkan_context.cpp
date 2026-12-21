// vulkan_context.cpp — implementation of the low-level Vulkan context.
#include "vulkan_context.hpp"
#include "font.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace nk {

using namespace std::string_literals;

const char* vkResultName(VkResult r) {
  switch (r) {
    case VK_SUCCESS: return "SUCCESS";
    case VK_NOT_READY: return "NOT_READY";
    case VK_TIMEOUT: return "TIMEOUT";
    case VK_EVENT_SET: return "EVENT_SET";
    case VK_EVENT_RESET: return "EVENT_RESET";
    case VK_INCOMPLETE: return "INCOMPLETE";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "DEVICE_LOST";
    case VK_ERROR_LAYER_NOT_PRESENT: return "LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "EXTENSION_NOT_PRESENT";
    case VK_ERROR_OUT_OF_DATE_KHR: return "OUT_OF_DATE";
    case VK_SUBOPTIMAL_KHR: return "SUBOPTIMAL";
    default: return "UNKNOWN";
  }
}

bool VulkanContext::init(SDL_Window* window, uint32_t w, uint32_t h, bool validation,
                         std::string* err) {
  window_ = window;
  winW_ = w;
  winH_ = h;
  if (!createInstance(validation, err)) return false;
  if (!createSurface()) { *err = "SDL_Vulkan_CreateSurface failed"; return false; }
  if (!pickPhysicalDevice(err)) return false;
  if (!createLogicalDevice(err)) return false;
  if (!createTransferResources()) { *err = "transfer command pool failed"; return false; }
  if (!createFontSampler()) { *err = "font sampler failed"; return false; }
  if (!createPostSampler()) { *err = "post sampler failed"; return false; }
  if (!createFontAtlas()) { *err = "font atlas upload failed"; return false; }
  if (!createSwapchain(w, h, err)) return false;
  if (!createDepth(w, h, err)) return false;
  if (!createOffscreenBloom(err)) return false; // scene colour + bloom targets
  if (!createRenderPass()) { *err = "scene render pass failed"; return false; }
  if (!createPostRenderPasses()) { *err = "post render passes failed"; return false; }
  if (!createFramebuffers(err)) return false;
  if (!createDescriptorResources()) { *err = "descriptors failed"; return false; }
  bindPostSets(); // bind offscreen/bloom views into the post sets
  if (!createUniformBuffers()) { *err = "uniform buffers failed"; return false; }
  if (!createSync()) { *err = "sync objects failed"; return false; }
  return true;
}

bool VulkanContext::createInstance(bool validation, std::string* err) {
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "NITRO KART";
  app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
  app.pEngineName = "nk";
  // Shaders are compiled --target-env vulkan1.2 (SPIR-V 1.5), which requires
  // the instance to declare Vulkan >= 1.2. We only use 1.0-core features,
  // so declaring 1.2 is safe and makes the SPIR-V version legal.
  app.apiVersion = VK_API_VERSION_1_2;

  uint32_t extCount = 0;
  const char* const* extNames = SDL_Vulkan_GetInstanceExtensions(&extCount);
  if (!extNames) { *err = "no instance extensions from SDL"; return false; }

  std::vector<const char*> extensions(extNames, extNames + extCount);

  std::vector<const char*> layers;
  if (validation) {
    uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    std::vector<VkLayerProperties> available(layerCount);
    vkEnumerateInstanceLayerProperties(&layerCount, available.data());
    for (auto& l : available) {
      if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
        layers.push_back("VK_LAYER_KHRONOS_validation");
        break;
      }
    }
    if (layers.empty()) { *err = "validation layers requested but unavailable"; return false; }
  }

  VkInstanceCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ci.pApplicationInfo = &app;
  ci.enabledLayerCount = (uint32_t)layers.size();
  ci.ppEnabledLayerNames = layers.empty() ? nullptr : layers.data();
  ci.enabledExtensionCount = extCount;
  ci.ppEnabledExtensionNames = extensions.data();

  VkResult r = vkCreateInstance(&ci, nullptr, &instance_);
  if (r != VK_SUCCESS) { *err = std::string("vkCreateInstance: ") + vkResultName(r); return false; }
  return true;
}

bool VulkanContext::createSurface() {
  return SDL_Vulkan_CreateSurface(window_, instance_, nullptr, &surface_) != 0;
}

bool VulkanContext::pickPhysicalDevice(std::string* err) {
  uint32_t count = 0;
  vkEnumeratePhysicalDevices(instance_, &count, nullptr);
  if (count == 0) { *err = "no Vulkan physical devices"; return false; }
  std::vector<VkPhysicalDevice> devices(count);
  vkEnumeratePhysicalDevices(instance_, &count, devices.data());

  uint32_t qFamilyCount = 0;
  VkPhysicalDeviceFeatures features{};

  for (auto d : devices) {
    vkGetPhysicalDeviceFeatures(d, &features);

    // queue families
    uint32_t famCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d, &famCount, nullptr);
    std::vector<VkQueueFamilyProperties> fams(famCount);
    vkGetPhysicalDeviceQueueFamilyProperties(d, &famCount, fams.data());

    int gfx = -1, pres = -1;
    for (uint32_t i = 0; i < famCount; i++) {
      if (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
        if (gfx < 0) gfx = (int)i;
        VkBool32 presentSupport = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface_, &presentSupport);
        if (presentSupport && pres < 0) pres = (int)i;
      }
    }
    if (gfx < 0 || pres < 0) continue;

    // swapchain support
    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(d, surface_, &fmtCount, nullptr);
    if (fmtCount == 0) continue;

    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(d, &props);
    // SPIR-V 1.5 shader modules require a Vulkan >= 1.2 device.
    if (props.apiVersion < VK_API_VERSION_1_2) continue;

    // score: discrete > integrated > other; also prefer having a present family
    float score = 0;
    if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 100;
    else if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 50;
    else score = 10;

    if (score > bestScore_) {
      bestScore_ = score;
      physical_ = d;
      gfxFamily_ = (uint32_t)gfx;
      presentFamily_ = (uint32_t)pres;
    }
  }
  if (physical_ == VK_NULL_HANDLE) { *err = "no suitable Vulkan device"; return false; }
  return true;
}

bool VulkanContext::createLogicalDevice(std::string* err) {
  float priority = 1.0f;
  std::vector<VkDeviceQueueCreateInfo> qInfos;
  std::vector<uint32_t> families;
  families.push_back(gfxFamily_);
  if (presentFamily_ != gfxFamily_) families.push_back(presentFamily_);
  for (uint32_t f : families) {
    VkDeviceQueueCreateInfo qi{};
    qi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qi.queueFamilyIndex = f;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    qInfos.push_back(qi);
  }

  const char* exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkPhysicalDeviceFeatures features{}; // none required

  VkDeviceCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  ci.queueCreateInfoCount = (uint32_t)qInfos.size();
  ci.pQueueCreateInfos = qInfos.data();
  ci.enabledExtensionCount = 1;
  ci.ppEnabledExtensionNames = exts;
  ci.pEnabledFeatures = &features;

  VkResult r = vkCreateDevice(physical_, &ci, nullptr, &device_);
  if (r != VK_SUCCESS) { *err = std::string("vkCreateDevice: ") + vkResultName(r); return false; }

  vkGetDeviceQueue(device_, gfxFamily_, 0, &graphicsQ_);
  vkGetDeviceQueue(device_, presentFamily_, 0, &presentQ_);

  VkPhysicalDeviceProperties props{};
  vkGetPhysicalDeviceProperties(physical_, &props);
  maxPushSize_ = props.limits.maxPushConstantsSize;
  if (maxPushSize_ < sizeof(DrawPush)) {
    *err = "push constants too small (" + std::to_string(maxPushSize_) + ")";
    return false;
  }
  return true;
}

uint32_t VulkanContext::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags props) {
  VkPhysicalDeviceMemoryProperties mem{};
  vkGetPhysicalDeviceMemoryProperties(physical_, &mem);
  for (uint32_t i = 0; i < mem.memoryTypeCount; i++) {
    if ((typeFilter & (1 << i)) && (mem.memoryTypes[i].propertyFlags & props) == props)
      return i;
  }
  return ~0u;
}

bool VulkanContext::allocMemory(VkDeviceSize size, uint32_t typeFilter,
                                VkMemoryPropertyFlags props, VkDeviceMemory* out) {
  uint32_t mt = findMemoryType(typeFilter, props);
  if (mt == ~0u) return false;
  VkMemoryAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ai.allocationSize = size;
  ai.memoryTypeIndex = mt;
  return vkAllocateMemory(device_, &ai, nullptr, out) == VK_SUCCESS;
}

bool VulkanContext::createSwapchain(uint32_t w, uint32_t h, std::string* err) {
  VkSurfaceCapabilitiesKHR caps{};
  vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps);

  uint32_t fmtCount = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fmtCount, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(fmtCount);
  vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &fmtCount, formats.data());

  // prefer B8G8R8A8_UNORM / SRGB
  VkSurfaceFormatKHR chosen = formats[0];
  for (auto& f : formats) {
    if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
      chosen = f;
      break;
    }
  }
  format_ = chosen.format;

  uint32_t imageCount = caps.minImageCount + 1;
  if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;
  if (imageCount < 2) imageCount = 2;

  VkExtent2D extent;
  if (caps.currentExtent.width != ~0u) {
    extent = caps.currentExtent;
  } else {
    extent = {w, h};
    extent.width = std::clamp(extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    extent.height = std::clamp(extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);
  }
  extent_ = extent;

  VkCompositeAlphaFlagBitsKHR composite = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
  if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR)
    composite = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
  else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR)
    composite = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
  else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR)
    composite = VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;

  VkSwapchainCreateInfoKHR ci{};
  ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
  ci.surface = surface_;
  ci.minImageCount = imageCount;
  ci.imageFormat = format_;
  ci.imageColorSpace = chosen.colorSpace;
  ci.imageExtent = extent_;
  ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  uint32_t qIndices[] = {gfxFamily_, presentFamily_};
  if (gfxFamily_ != presentFamily_) {
    ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
    ci.queueFamilyIndexCount = 2;
    ci.pQueueFamilyIndices = qIndices;
  } else {
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  }
  ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = composite;
  ci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
  ci.clipped = VK_TRUE;
  ci.oldSwapchain = VK_NULL_HANDLE;

  VkResult r = vkCreateSwapchainKHR(device_, &ci, nullptr, &swapchain_);
  if (r != VK_SUCCESS) { *err = std::string("vkCreateSwapchainKHR: ") + vkResultName(r); return false; }

  uint32_t n = imageCount;
  vkGetSwapchainImagesKHR(device_, swapchain_, &n, nullptr);
  std::vector<VkImage> images(n);
  vkGetSwapchainImagesKHR(device_, swapchain_, &n, images.data());
  imageCount_ = n;
  swapchainViews_.resize(n);
  for (uint32_t i = 0; i < n; i++) {
    VkImageViewCreateInfo iv{};
    iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    iv.image = images[i];
    iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv.format = format_;
    iv.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                     VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
    iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(device_, &iv, nullptr, &swapchainViews_[i]) != VK_SUCCESS) {
      *err = "image view failed";
      return false;
    }
  }

  // framebuffers are created separately (need depth view) — see createFramebuffers()
  return true;
}

bool VulkanContext::createFramebuffers(std::string* err) {
  // Scene framebuffer: offscreen colour + depth (single — graphics work is
  // serialised, so all frames-in-flight share it).
  {
    VkFramebufferCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass = renderPass_;
    fi.attachmentCount = 2;
    VkImageView attachments[2] = {offscreenView_, depthView_};
    fi.pAttachments = attachments;
    fi.width = extent_.width;
    fi.height = extent_.height;
    fi.layers = 1;
    if (vkCreateFramebuffer(device_, &fi, nullptr, &sceneFB_) != VK_SUCCESS) {
      *err = "scene framebuffer failed";
      return false;
    }
  }
  // Bloom framebuffers (half res): bright writes A, blur H writes B, blur V
  // writes C; composite reads C. Each target is written once (fresh image),
  // so the shared postRP_ (initialLayout=UNDEFINED) is layout-correct.
  uint32_t bw = std::max(1u, extent_.width / 2), bh = std::max(1u, extent_.height / 2);
  for (int k = 0; k < 4; k++) {
    VkFramebufferCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass = postRP_;
    fi.attachmentCount = 1;
    VkImageView att = (k == 0) ? bloomAView_ : (k == 1) ? bloomBView_
                   : (k == 2) ? bloomCView_ : aoView_;
    fi.pAttachments = &att;
    fi.width = bw;
    fi.height = bh;
    fi.layers = 1;
    VkFramebuffer* out = (k == 0) ? &bloomFB_A_ : (k == 1) ? &bloomFB_B_
                       : (k == 2) ? &bloomFB_C_ : &aoFB_;
    if (vkCreateFramebuffer(device_, &fi, nullptr, out) != VK_SUCCESS) {
      *err = "post framebuffer failed";
      return false;
    }
  }
  // Composite framebuffers (one per swapchain image; the HUD draws into the
  // same pass/attachment right after the composite triangle).
  compositeFBs_.resize(imageCount_);
  for (uint32_t i = 0; i < imageCount_; i++) {
    VkFramebufferCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fi.renderPass = compositeRP_;
    fi.attachmentCount = 1;
    VkImageView att = swapchainViews_[i];
    fi.pAttachments = &att;
    fi.width = extent_.width;
    fi.height = extent_.height;
    fi.layers = 1;
    if (vkCreateFramebuffer(device_, &fi, nullptr, &compositeFBs_[i]) != VK_SUCCESS) {
      *err = "composite framebuffer failed";
      return false;
    }
  }
  return true;
}

void VulkanContext::destroySceneAndBloomFramebuffers() {
  if (sceneFB_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, sceneFB_, nullptr); sceneFB_ = VK_NULL_HANDLE; }
  if (bloomFB_A_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, bloomFB_A_, nullptr); bloomFB_A_ = VK_NULL_HANDLE; }
  if (bloomFB_B_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, bloomFB_B_, nullptr); bloomFB_B_ = VK_NULL_HANDLE; }
  if (bloomFB_C_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, bloomFB_C_, nullptr); bloomFB_C_ = VK_NULL_HANDLE; }
  if (aoFB_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, aoFB_, nullptr); aoFB_ = VK_NULL_HANDLE; }
}

void VulkanContext::destroySwapchain() {
  for (auto f : compositeFBs_) vkDestroyFramebuffer(device_, f, nullptr);
  compositeFBs_.clear();
  for (auto v : swapchainViews_) vkDestroyImageView(device_, v, nullptr);
  swapchainViews_.clear();
  if (swapchain_ != VK_NULL_HANDLE) {
    vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    swapchain_ = VK_NULL_HANDLE;
  }
}

bool VulkanContext::createDepth(uint32_t w, uint32_t h, std::string* err) {
  (void)w;
  (void)h; // extent comes from the swapchain (extent_)
  VkImageCreateInfo ic{};
  ic.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ic.imageType = VK_IMAGE_TYPE_2D;
  ic.format = VK_FORMAT_D32_SFLOAT;
  ic.extent = {extent_.width, extent_.height, 1};
  ic.mipLevels = 1;
  ic.arrayLayers = 1;
  ic.samples = VK_SAMPLE_COUNT_1_BIT;
  ic.tiling = VK_IMAGE_TILING_OPTIMAL;
  // SAMPLED: the SSAO pass reads depth through a descriptor after the scene
  // pass (scene RP stores depth and ends it SHADER_READ for that reason).
  ic.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(device_, &ic, nullptr, &depthImage_) != VK_SUCCESS) { *err = "depth image failed"; return false; }

  VkMemoryRequirements req{};
  vkGetImageMemoryRequirements(device_, depthImage_, &req);
  if (!allocMemory(req.size, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &depthMem_)) {
    *err = "depth mem failed";
    return false;
  }
  vkBindImageMemory(device_, depthImage_, depthMem_, 0);

  VkImageViewCreateInfo iv{};
  iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  iv.image = depthImage_;
  iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
  iv.format = VK_FORMAT_D32_SFLOAT;
  iv.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  if (vkCreateImageView(device_, &iv, nullptr, &depthView_) != VK_SUCCESS) { *err = "depth view failed"; return false; }
  return true;
}

void VulkanContext::destroyDepth() {
  if (depthView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, depthView_, nullptr);
  depthView_ = VK_NULL_HANDLE;
  if (depthImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, depthImage_, nullptr);
  depthImage_ = VK_NULL_HANDLE;
  if (depthMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, depthMem_, nullptr);
  depthMem_ = VK_NULL_HANDLE;
}

// --- generic colour image (offscreen / bloom targets) ---
bool VulkanContext::createColorImage(VkFormat fmt, uint32_t w, uint32_t h,
                                     VkImageUsageFlags usage, VkImage* img,
                                     VkDeviceMemory* mem, VkImageView* view) {
  VkImageCreateInfo ic{};
  ic.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ic.imageType = VK_IMAGE_TYPE_2D;
  ic.format = fmt;
  ic.extent = {w, h, 1};
  ic.mipLevels = 1;
  ic.arrayLayers = 1;
  ic.samples = VK_SAMPLE_COUNT_1_BIT;
  ic.tiling = VK_IMAGE_TILING_OPTIMAL;
  ic.usage = usage;
  ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(device_, &ic, nullptr, img) != VK_SUCCESS) return false;
  VkMemoryRequirements req{};
  vkGetImageMemoryRequirements(device_, *img, &req);
  if (!allocMemory(req.size, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, mem)) {
    vkDestroyImage(device_, *img, nullptr);
    *img = VK_NULL_HANDLE;
    return false;
  }
  vkBindImageMemory(device_, *img, *mem, 0);
  VkImageViewCreateInfo iv{};
  iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  iv.image = *img;
  iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
  iv.format = fmt;
  iv.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                   VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
  iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (vkCreateImageView(device_, &iv, nullptr, view) != VK_SUCCESS) return false;
  return true;
}

// --- offscreen scene colour + half-res bloom ping-pong ---
bool VulkanContext::createOffscreenBloom(std::string* err) {
  const VkImageUsageFlags cu = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                               VK_IMAGE_USAGE_SAMPLED_BIT;
  if (!createColorImage(format_, extent_.width, extent_.height, cu,
                        &offscreenImage_, &offscreenMem_, &offscreenView_)) {
    *err = "offscreen image failed";
    return false;
  }
  uint32_t bw = std::max(1u, extent_.width / 2), bh = std::max(1u, extent_.height / 2);
  if (!createColorImage(format_, bw, bh, cu, &bloomA_, &bloomAMem_, &bloomAView_)) {
    *err = "bloom A image failed";
    return false;
  }
  if (!createColorImage(format_, bw, bh, cu, &bloomB_, &bloomBMem_, &bloomBView_)) {
    *err = "bloom B image failed";
    return false;
  }
  if (!createColorImage(format_, bw, bh, cu, &bloomC_, &bloomCMem_, &bloomCView_)) {
    *err = "bloom C image failed";
    return false;
  }
  // SSAO target (half res, same single-write pattern as the bloom images).
  if (!createColorImage(format_, bw, bh, cu, &aoImage_, &aoMem_, &aoView_)) {
    *err = "AO image failed";
    return false;
  }
  return true;
}

void VulkanContext::destroyOffscreenBloom() {
  destroySceneAndBloomFramebuffers();
  if (offscreenView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, offscreenView_, nullptr);
  offscreenView_ = VK_NULL_HANDLE;
  if (offscreenImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, offscreenImage_, nullptr);
  offscreenImage_ = VK_NULL_HANDLE;
  if (offscreenMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, offscreenMem_, nullptr);
  offscreenMem_ = VK_NULL_HANDLE;
  if (bloomAView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, bloomAView_, nullptr);
  bloomAView_ = VK_NULL_HANDLE;
  if (bloomA_ != VK_NULL_HANDLE) vkDestroyImage(device_, bloomA_, nullptr);
  bloomA_ = VK_NULL_HANDLE;
  if (bloomAMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, bloomAMem_, nullptr);
  bloomAMem_ = VK_NULL_HANDLE;
  if (bloomBView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, bloomBView_, nullptr);
  bloomBView_ = VK_NULL_HANDLE;
  if (bloomB_ != VK_NULL_HANDLE) vkDestroyImage(device_, bloomB_, nullptr);
  bloomB_ = VK_NULL_HANDLE;
  if (bloomBMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, bloomBMem_, nullptr);
  bloomBMem_ = VK_NULL_HANDLE;
  if (bloomCView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, bloomCView_, nullptr);
  bloomCView_ = VK_NULL_HANDLE;
  if (bloomC_ != VK_NULL_HANDLE) vkDestroyImage(device_, bloomC_, nullptr);
  bloomC_ = VK_NULL_HANDLE;
  if (bloomCMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, bloomCMem_, nullptr);
  bloomCMem_ = VK_NULL_HANDLE;
  if (aoView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, aoView_, nullptr);
  aoView_ = VK_NULL_HANDLE;
  if (aoImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, aoImage_, nullptr);
  aoImage_ = VK_NULL_HANDLE;
  if (aoMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, aoMem_, nullptr);
  aoMem_ = VK_NULL_HANDLE;
}

// --- single-colour-attachment render pass (bright / blur / composite) ---
bool VulkanContext::createSimpleRenderPass(VkFormat fmt, VkImageLayout init,
                                           VkAttachmentLoadOp load,
                                           VkImageLayout finalLayout,
                                           VkRenderPass* out) {
  VkAttachmentDescription att{};
  att.format = fmt;
  att.samples = VK_SAMPLE_COUNT_1_BIT;
  att.loadOp = load;
  att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  att.initialLayout = init;
  att.finalLayout = finalLayout;
  VkAttachmentReference ref{};
  ref.attachment = 0;
  ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &ref;
  VkRenderPassCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  ci.attachmentCount = 1;
  ci.pAttachments = &att;
  ci.subpassCount = 1;
  ci.pSubpasses = &sub;
  return vkCreateRenderPass(device_, &ci, nullptr, out) == VK_SUCCESS;
}

bool VulkanContext::createPostRenderPasses() {
  // bright/blur share one RP (framebuffer picks bloomA vs bloomB); colour
  // ends SHADER_READ_ONLY so the next pass (or composite) can sample it.
  if (!createSimpleRenderPass(format_, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, &postRP_))
    return false;
  // composite writes the swapchain AND hosts the HUD draw in the same pass
  // (pipeline switch after the fullscreen triangle). The attachment stays
  // COLOR_ATTACHMENT_OPTIMAL for the whole pass; ending it transitions to
  // PRESENT_SRC for presentation. initialLayout=UNDEFINED + loadOp=DONT_CARE:
  // the fullscreen triangle overwrites every pixel (same pattern the old
  // scene pass used on the swapchain).
  if (!createSimpleRenderPass(format_, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                              VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, &compositeRP_))
    return false;
  return true;
}

bool VulkanContext::createPostSampler() {
  VkSamplerCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  ci.magFilter = VK_FILTER_LINEAR;
  ci.minFilter = VK_FILTER_LINEAR;
  ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.anisotropyEnable = VK_FALSE;
  ci.maxLod = 1.0f;
  ci.minLod = 0.0f;
  ci.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
  ci.unnormalizedCoordinates = VK_FALSE;
  if (vkCreateSampler(device_, &ci, nullptr, &postSampler_) != VK_SUCCESS) return false;
  // Depth sampler: NEAREST — interpolating depth across pixels corrupts the
  // SSAO reconstruction (and any future depth-based effect).
  ci.magFilter = VK_FILTER_NEAREST;
  ci.minFilter = VK_FILTER_NEAREST;
  return vkCreateSampler(device_, &ci, nullptr, &depthSampler_) == VK_SUCCESS;
}

bool VulkanContext::createRenderPass() {
  // Scene pass: renders into the OFFSCREEN colour image (not the swapchain)
  // so the bloom chain can sample it. finalLayout = SHADER_READ_ONLY so the
  // bright pass can read it.
  VkAttachmentDescription attachments[2] = {};
  attachments[0].format = format_;
  attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
  attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  attachments[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  attachments[1].format = VK_FORMAT_D32_SFLOAT;
  attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
  attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  // STORE + SHADER_READ final layout: the SSAO pass samples depth through a
  // descriptor after this pass. (DONT_CARE store does NOT guarantee readable
  // contents afterwards — that would be undefined for SSAO.)
  attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  attachments[1].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkAttachmentReference colorRef{};
  colorRef.attachment = 0;
  colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  VkAttachmentReference depthRef{};
  depthRef.attachment = 1;
  depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &colorRef;
  subpass.pDepthStencilAttachment = &depthRef;

  VkRenderPassCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  ci.attachmentCount = 2;
  ci.pAttachments = attachments;
  ci.subpassCount = 1;
  ci.pSubpasses = &subpass;
  // single subpass, no external dependencies needed
  return vkCreateRenderPass(device_, &ci, nullptr, &renderPass_) == VK_SUCCESS;
}

bool VulkanContext::createDescriptorResources() {
  // layouts
  {
    VkDescriptorSetLayoutBinding uboBinding{};
    uboBinding.binding = 0;
    uboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboBinding.descriptorCount = 1;
    uboBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 1;
    li.pBindings = &uboBinding;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &sceneDSLayout_) != VK_SUCCESS) return false;
  }
  {
    VkDescriptorSetLayoutBinding samplerBinding{};
    samplerBinding.binding = 0;
    samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    samplerBinding.descriptorCount = 1;
    samplerBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 1;
    li.pBindings = &samplerBinding;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &hudDSLayout_) != VK_SUCCESS) return false;
  }
  // post layout: 1 sampler (bright reads scene; blur reads one bloom image)
  {
    VkDescriptorSetLayoutBinding sb{};
    sb.binding = 0;
    sb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb.descriptorCount = 1;
    sb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 1;
    li.pBindings = &sb;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &post1DSLayout_) != VK_SUCCESS) return false;
  }
  // post layout: 3 samplers (composite: sceneTex + bloomTex + aoTex)
  {
    VkDescriptorSetLayoutBinding sb[3] = {};
    sb[0].binding = 0;
    sb[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[0].descriptorCount = 1;
    sb[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[1].binding = 1;
    sb[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[1].descriptorCount = 1;
    sb[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[2].binding = 2;
    sb[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[2].descriptorCount = 1;
    sb[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 3;
    li.pBindings = sb;
    if (vkCreateDescriptorSetLayout(device_, &li, nullptr, &post2DSLayout_) != VK_SUCCESS) return false;
  }

  // pool — scene UBOs (2) + font (1) + bright/blurA/blurB/ssao (1 each) +
  // composite (3: scene+bloom+ao) = 8 combined samplers; 9 sets
  // (2 scene + hud + 5 post). Headroom of one set/sampler kept.
  VkDescriptorPoolSize sizes[2] = {};
  sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  sizes[0].descriptorCount = kMaxFramesInFlight;
  sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  sizes[1].descriptorCount = 9;
  VkDescriptorPoolCreateInfo pi{};
  pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pi.maxSets = 9;
  pi.poolSizeCount = 2;
  pi.pPoolSizes = sizes;
  if (vkCreateDescriptorPool(device_, &pi, nullptr, &descriptorPool_) != VK_SUCCESS) return false;

  // scene sets (one per frame in flight)
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    VkDescriptorSetLayout layouts[] = {sceneDSLayout_};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(device_, &ai, &sceneSets_[i]) != VK_SUCCESS) return false;
  }
  // hud set
  {
    VkDescriptorSetLayout layouts[] = {hudDSLayout_};
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = layouts;
    if (vkAllocateDescriptorSets(device_, &ai, &hudSet_) != VK_SUCCESS) return false;

    VkDescriptorImageInfo imgInfo{};
    imgInfo.sampler = fontSampler_;
    imgInfo.imageView = fontView_;
    imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = hudSet_;
    write.dstBinding = 0;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imgInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
  }

  // post sets (allocated here; image bindings written by bindPostSets())
  {
    VkDescriptorSetAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = descriptorPool_;
    ai.descriptorSetCount = 1;
    VkDescriptorSetLayout l1 = post1DSLayout_;
    ai.pSetLayouts = &l1;
    if (vkAllocateDescriptorSets(device_, &ai, &brightSet_) != VK_SUCCESS) return false;
    ai.pSetLayouts = &l1;
    if (vkAllocateDescriptorSets(device_, &ai, &blurSetA_) != VK_SUCCESS) return false;
    ai.pSetLayouts = &l1;
    if (vkAllocateDescriptorSets(device_, &ai, &blurSetB_) != VK_SUCCESS) return false;
    VkDescriptorSetLayout l2 = post2DSLayout_;
    ai.pSetLayouts = &l2;
    if (vkAllocateDescriptorSets(device_, &ai, &compositeSet_) != VK_SUCCESS) return false;
    // ssao set (post1 layout: depth sampler; image binding written by
    // bindPostSets(), like the bloom sets).
    ai.pSetLayouts = &l1;
    if (vkAllocateDescriptorSets(device_, &ai, &ssaoSet_) != VK_SUCCESS) return false;
  }
  return true;
}

// Bind offscreen/bloom views into the post descriptor sets. Called at init
// and again after a resize recreates the images.
void VulkanContext::bindPostSets() {
  VkDescriptorImageInfo offInfo{};
  offInfo.sampler = postSampler_;
  offInfo.imageView = offscreenView_;
  offInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo aInfo{};
  aInfo.sampler = postSampler_;
  aInfo.imageView = bloomAView_;
  aInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo bInfo{};
  bInfo.sampler = postSampler_;
  bInfo.imageView = bloomBView_;
  bInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo cInfo{};
  cInfo.sampler = postSampler_;
  cInfo.imageView = bloomCView_;
  cInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo aoInfo{};
  aoInfo.sampler = postSampler_;
  aoInfo.imageView = aoView_;
  aoInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkDescriptorImageInfo dInfo{};
  dInfo.sampler = depthSampler_; // NEAREST — depth must not interpolate
  dInfo.imageView = depthView_;
  dInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

  VkWriteDescriptorSet writes[7] = {};
  // bright: binding0 = sceneTex (offscreen)
  writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[0].dstSet = brightSet_;
  writes[0].dstBinding = 0;
  writes[0].descriptorCount = 1;
  writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[0].pImageInfo = &offInfo;
  // blurA: binding0 = bloomA (blur H reads it)
  writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[1].dstSet = blurSetA_;
  writes[1].dstBinding = 0;
  writes[1].descriptorCount = 1;
  writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[1].pImageInfo = &aInfo;
  // blurB: binding0 = bloomB (blur V reads it)
  writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[2].dstSet = blurSetB_;
  writes[2].dstBinding = 0;
  writes[2].descriptorCount = 1;
  writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[2].pImageInfo = &bInfo;
  // composite: binding0 = sceneTex (offscreen), binding1 = bloomTex (bloomC),
  // binding2 = aoTex (SSAO visibility)
  writes[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[3].dstSet = compositeSet_;
  writes[3].dstBinding = 0;
  writes[3].descriptorCount = 1;
  writes[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[3].pImageInfo = &offInfo;
  writes[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[4].dstSet = compositeSet_;
  writes[4].dstBinding = 1;
  writes[4].descriptorCount = 1;
  writes[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[4].pImageInfo = &cInfo;
  writes[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[5].dstSet = compositeSet_;
  writes[5].dstBinding = 2;
  writes[5].descriptorCount = 1;
  writes[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[5].pImageInfo = &aoInfo;
  // ssao: binding0 = depthTex (NEAREST sampler)
  writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  writes[6].dstSet = ssaoSet_;
  writes[6].dstBinding = 0;
  writes[6].descriptorCount = 1;
  writes[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  writes[6].pImageInfo = &dInfo;
  vkUpdateDescriptorSets(device_, 7, writes, 0, nullptr);
}

bool VulkanContext::createUniformBuffers() {
  VkDeviceSize size = sizeof(SceneUBO);
  VkBufferCreateInfo bc{};
  bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bc.size = size;
  bc.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
  bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    if (vkCreateBuffer(device_, &bc, nullptr, &uboBuffers_[i]) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device_, uboBuffers_[i], &req);
    if (!allocMemory(req.size, req.memoryTypeBits,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &uboMem_[i]))
      return false;
    vkBindBufferMemory(device_, uboBuffers_[i], uboMem_[i], 0);
    void* mapped = nullptr;
    if (vkMapMemory(device_, uboMem_[i], 0, size, 0, &mapped) != VK_SUCCESS) return false;
    uboPtrs_[i] = (SceneUBO*)mapped;

    // write into the frame's descriptor set
    VkDescriptorBufferInfo bi{};
    bi.buffer = uboBuffers_[i];
    bi.offset = 0;
    bi.range = size;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = sceneSets_[i];
    write.dstBinding = 0;
    write.dstArrayElement = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &bi;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
  }
  return true;
}

bool VulkanContext::createSync() {
  VkSemaphoreCreateInfo sc{};
  sc.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  VkFenceCreateInfo fc{};
  fc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  // Pre-signal the in-flight fences: on the first frames (before any submit
  // has reused them) the fence wait must not block on a never-signaled fence.
  fc.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    if (vkCreateSemaphore(device_, &sc, nullptr, &imageAvailableSem_[i]) != VK_SUCCESS) return false;
    if (vkCreateSemaphore(device_, &sc, nullptr, &renderFinishedSem_[i]) != VK_SUCCESS) return false;
    if (vkCreateFence(device_, &fc, nullptr, &inFlightFences_[i]) != VK_SUCCESS) return false;
  }
  return true;
}

bool VulkanContext::createTransferResources() {
  VkCommandPoolCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  ci.queueFamilyIndex = gfxFamily_;
  ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  if (vkCreateCommandPool(device_, &ci, nullptr, &transferPool_) != VK_SUCCESS) return false;

  // one command pool per frame-in-flight slot: resetting pool[f] can never
  // invalidate the *other* slot's in-flight command buffer (a shared pool
  // would, which is illegal — VUID-vkResetCommandPool-commandPool-00040).
  ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    if (vkCreateCommandPool(device_, &ci, nullptr, &cmdPools_[i]) != VK_SUCCESS)
      return false;
    // Pre-allocate this slot's command buffer ONCE. beginFrame resets it in
    // place (vkResetCommandBuffer); the old code reset the pool and
    // re-allocated every frame, and that reset+alloc cycle made the driver
    // allocator grow ~1.5 MB/s (v3 leak hunt: "lags after a while").
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = cmdPools_[i];
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &ai, &cmdBuffs_[i]) != VK_SUCCESS)
      return false;
  }
  return true;
}

bool VulkanContext::createFontSampler() {
  VkSamplerCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  ci.magFilter = VK_FILTER_NEAREST;
  ci.minFilter = VK_FILTER_NEAREST;
  ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  ci.anisotropyEnable = VK_FALSE;
  ci.maxLod = 1.0f;
  ci.minLod = 0.0f;
  ci.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
  ci.unnormalizedCoordinates = VK_FALSE;
  return vkCreateSampler(device_, &ci, nullptr, &fontSampler_) == VK_SUCCESS;
}

bool VulkanContext::createFontAtlas() {
  const FontAtlasData& data = FontAtlasData::get();
  return uploadImage(data.pixels.data(), FontAtlasData::kW, FontAtlasData::kH,
                     VK_FORMAT_R8_UNORM, &fontImage_, &fontMem_, &fontView_);
}

bool VulkanContext::uploadImage(const void* data, uint32_t w, uint32_t h, VkFormat fmt,
                                VkImage* outImage, VkDeviceMemory* outMem,
                                VkImageView* outView) {
  VkDeviceSize size = w * h; // R8: 1 byte/px (only used for R8 here)
  // staging
  VkBufferCreateInfo bc{};
  bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bc.size = size;
  bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer staging = VK_NULL_HANDLE;
  if (vkCreateBuffer(device_, &bc, nullptr, &staging) != VK_SUCCESS) return false;
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(device_, staging, &req);
  VkDeviceMemory stagingMem = VK_NULL_HANDLE;
  // req.size (not the raw size): the driver rounds buffer requirements up to
  // its alignment, and binding an under-sized allocation trips
  // VUID-vkBindBufferMemory-None-10741.
  if (!allocMemory(req.size, req.memoryTypeBits,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &stagingMem)) {
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  vkBindBufferMemory(device_, staging, stagingMem, 0);
  void* mapped = nullptr;
  if (vkMapMemory(device_, stagingMem, 0, size, 0, &mapped) != VK_SUCCESS) {
    vkFreeMemory(device_, stagingMem, nullptr);
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  std::memcpy(mapped, data, (size_t)size);
  vkUnmapMemory(device_, stagingMem);

  // destination image
  VkImageCreateInfo ic{};
  ic.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  ic.imageType = VK_IMAGE_TYPE_2D;
  ic.format = fmt;
  ic.extent = {w, h, 1};
  ic.mipLevels = 1;
  ic.arrayLayers = 1;
  ic.samples = VK_SAMPLE_COUNT_1_BIT;
  ic.tiling = VK_IMAGE_TILING_OPTIMAL;
  ic.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(device_, &ic, nullptr, outImage) != VK_SUCCESS) {
    vkDestroyBuffer(device_, staging, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);
    return false;
  }
  vkGetImageMemoryRequirements(device_, *outImage, &req);
  if (!allocMemory(req.size, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, outMem)) {
    vkDestroyImage(device_, *outImage, nullptr);
    *outImage = VK_NULL_HANDLE;
    vkDestroyBuffer(device_, staging, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);
    return false;
  }
  vkBindImageMemory(device_, *outImage, *outMem, 0);

  // one-shot command buffer: barrier -> copy -> barrier
  VkCommandBufferAllocateInfo ca{};
  ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  ca.commandPool = transferPool_;
  ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ca.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  if (vkAllocateCommandBuffers(device_, &ca, &cmd) != VK_SUCCESS) return false;

  VkCommandBufferBeginInfo bi{};
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cmd, &bi);

  VkImageMemoryBarrier toTransfer{};
  toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  toTransfer.srcAccessMask = 0;
  toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  toTransfer.image = *outImage;
  toTransfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                       0, 0, nullptr, 0, nullptr, 1, &toTransfer);

  VkBufferImageCopy region{};
  region.bufferOffset = 0;
  region.bufferRowLength = 0;
  region.bufferImageHeight = 0;
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageOffset = {0, 0, 0};
  region.imageExtent = {w, h, 1};
  vkCmdCopyBufferToImage(cmd, staging, *outImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

  VkImageMemoryBarrier toShader{};
  toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  toShader.image = *outImage;
  toShader.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       0, 0, nullptr, 0, nullptr, 1, &toShader);

  vkEndCommandBuffer(cmd);

  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmd;
  VkFence fence = VK_NULL_HANDLE;
  VkFenceCreateInfo fc{};
  fc.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if (vkCreateFence(device_, &fc, nullptr, &fence) != VK_SUCCESS) return false;
  vkQueueSubmit(graphicsQ_, 1, &si, fence);
  vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
  vkDestroyFence(device_, fence, nullptr);
  vkFreeMemory(device_, stagingMem, nullptr);
  vkDestroyBuffer(device_, staging, nullptr);
  vkFreeCommandBuffers(device_, transferPool_, 1, &cmd);

  // image view
  VkImageViewCreateInfo iv{};
  iv.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  iv.image = *outImage;
  iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
  iv.format = fmt;
  iv.components = {VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                   VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY};
  iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (vkCreateImageView(device_, &iv, nullptr, outView) != VK_SUCCESS) return false;
  return true;
}

bool VulkanContext::createVertexBuffer(const void* data, size_t size, VkBuffer* outBuf,
                                       VkDeviceMemory* outMem) {
  VkBufferCreateInfo bc{};
  bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bc.size = size;
  bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VkBuffer staging = VK_NULL_HANDLE;
  if (vkCreateBuffer(device_, &bc, nullptr, &staging) != VK_SUCCESS) return false;
  VkMemoryRequirements req{};
  vkGetBufferMemoryRequirements(device_, staging, &req);
  VkDeviceMemory stagingMem = VK_NULL_HANDLE;
  // req.size (not the raw size): the driver rounds buffer requirements up to
  // its alignment, and binding an under-sized allocation trips
  // VUID-vkBindBufferMemory-None-10741.
  if (!allocMemory(req.size, req.memoryTypeBits,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                   &stagingMem)) {
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  vkBindBufferMemory(device_, staging, stagingMem, 0);
  void* mapped = nullptr;
  if (vkMapMemory(device_, stagingMem, 0, size, 0, &mapped) != VK_SUCCESS) {
    vkFreeMemory(device_, stagingMem, nullptr);
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  std::memcpy(mapped, data, size);
  vkUnmapMemory(device_, stagingMem);

  // device-local destination
  bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  VkBuffer buffer = VK_NULL_HANDLE;
  if (vkCreateBuffer(device_, &bc, nullptr, &buffer) != VK_SUCCESS) {
    vkFreeMemory(device_, stagingMem, nullptr);
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  vkGetBufferMemoryRequirements(device_, buffer, &req);
  if (!allocMemory(req.size, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, outMem)) {
    vkDestroyBuffer(device_, buffer, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  vkBindBufferMemory(device_, buffer, *outMem, 0);

  // copy
  VkCommandBufferAllocateInfo ca{};
  ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  ca.commandPool = transferPool_;
  ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ca.commandBufferCount = 1;
  VkCommandBuffer cmd = VK_NULL_HANDLE;
  if (vkAllocateCommandBuffers(device_, &ca, &cmd) != VK_SUCCESS) {
    vkFreeMemory(device_, *outMem, nullptr);
    vkDestroyBuffer(device_, buffer, nullptr);
    vkFreeMemory(device_, stagingMem, nullptr);
    vkDestroyBuffer(device_, staging, nullptr);
    return false;
  }
  VkCommandBufferBeginInfo bi{};
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cmd, &bi);
  VkBufferCopy region{};
  region.size = size;
  vkCmdCopyBuffer(cmd, staging, buffer, 1, &region);
  vkEndCommandBuffer(cmd);
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmd;
  vkQueueSubmit(graphicsQ_, 1, &si, VK_NULL_HANDLE);
  vkQueueWaitIdle(graphicsQ_);
  vkFreeCommandBuffers(device_, transferPool_, 1, &cmd);
  vkFreeMemory(device_, stagingMem, nullptr);
  vkDestroyBuffer(device_, staging, nullptr);

  *outBuf = buffer;
  return true;
}

void VulkanContext::destroyVertexBuffer(VkBuffer buf, VkDeviceMemory mem) {
  if (buf != VK_NULL_HANDLE) vkDestroyBuffer(device_, buf, nullptr);
  if (mem != VK_NULL_HANDLE) vkFreeMemory(device_, mem, nullptr);
}

bool VulkanContext::beginFrame(uint32_t* imageIndexOut) {
  uint32_t f = currentFrame_;
  VkResult wr = vkWaitForFences(device_, 1, &inFlightFences_[f], VK_TRUE, UINT64_MAX);
  if (wr != VK_SUCCESS) return false;
  // The fence is signaled now; reset it so the upcoming submit can signal it
  // again (submitting with an already-signaled fence is illegal).
  vkResetFences(device_, 1, &inFlightFences_[f]);

  // Make sure the previous present(s) have completed before we re-signal the
  // render-finished semaphores. Without this, submit() can signal a semaphore
  // the swapchain is still using (VUID-VkQueueSubmit-pSignalSemaphores-00067).
  // With FIFO presentation this doubles as a vsync-style throttle.
  vkQueueWaitIdle(presentQ_);

  // Reset this slot's pre-allocated command buffer in place (no per-frame
  // pool reset + allocate — see the pool-creation comment: that cycle grew
  // the driver allocator without bound).
  if (cmdBuffs_[f] == VK_NULL_HANDLE) {
    VkCommandBufferAllocateInfo ca{};
    ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ca.commandPool = cmdPools_[f];
    ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ca.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &ca, &cmdBuffs_[f]) != VK_SUCCESS)
      return false;
  } else {
    VkResult rr = vkResetCommandBuffer(cmdBuffs_[f], 0);
    if (rr != VK_SUCCESS) return false;
  }

  // acquire
  VkResult ar = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
                                      imageAvailableSem_[f], VK_NULL_HANDLE, imageIndexOut);
  if (ar == VK_ERROR_OUT_OF_DATE_KHR || ar == VK_SUBOPTIMAL_KHR) {
    waitIdle();
    std::string err;
    // Mirror resize(): the swapchain went out of date (surface changed), so
    // everything that references it — or the offscreen/bloom targets sized
    // from it — must be torn down and rebuilt together.
    destroySwapchain();
    destroyOffscreenBloom(); // scene FB + bloom FBs + offscreen/bloom images
    destroyDepth();
    if (!createSwapchain(winW_, winH_, &err) || !createDepth(winW_, winH_, &err) ||
        !createOffscreenBloom(&err) || !createFramebuffers(&err))
      return false;
    bindPostSets(); // re-bind post descriptors to the (new) images
    ar = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
                               imageAvailableSem_[f], VK_NULL_HANDLE, imageIndexOut);
    if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) return false;
  } else if (ar != VK_SUCCESS) {
    return false;
  }

  // begin command buffer + render pass
  VkCommandBufferBeginInfo bi{};
  bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  bi.flags = 0;
  if (vkBeginCommandBuffer(cmdBuffs_[f], &bi) != VK_SUCCESS) return false;

  // Scene pass renders into the offscreen colour image + depth (single
  // framebuffer — graphics work is serialised by the FIFO present + the
  // presentQ idle above, so frames-in-flight never overlap on these).
  VkClearValue clears[2] = {};
  clears[0].color = clearColor_;
  clears[1].depthStencil = {1.0f, 0};
  VkRenderPassBeginInfo rp{};
  rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rp.renderPass = renderPass_;
  rp.framebuffer = sceneFB_;
  rp.renderArea = {{0, 0}, extent_};
  rp.clearValueCount = 2;
  rp.pClearValues = clears;

  vkCmdBeginRenderPass(cmdBuffs_[f], &rp, VK_SUBPASS_CONTENTS_INLINE);

  VkViewport vp{};
  vp.x = 0; vp.y = 0;
  vp.width = (float)extent_.width; vp.height = (float)extent_.height;
  vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
  vkCmdSetViewport(cmdBuffs_[f], 0, 1, &vp);
  VkRect2D sc{{0, 0}, extent_};
  vkCmdSetScissor(cmdBuffs_[f], 0, 1, &sc);
  return true;
}

void VulkanContext::endFrame(uint32_t frame) {
  // All render passes (scene, bright, blur, composite+HUD) have already been
  // begun AND ended by the Renderer's draw calls, so the command buffer is
  // complete — just finish it and submit. (The composite pass's finalLayout
  // transition to PRESENT_SRC happened at its vkCmdEndRenderPass.)
  vkEndCommandBuffer(cmdBuffs_[frame]);

  VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.waitSemaphoreCount = 1;
  si.pWaitSemaphores = &imageAvailableSem_[frame];
  si.pWaitDstStageMask = &waitStage;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cmdBuffs_[frame];
  si.signalSemaphoreCount = 1;
  si.pSignalSemaphores = &renderFinishedSem_[frame];
  vkQueueSubmit(graphicsQ_, 1, &si, inFlightFences_[frame]);
}

void VulkanContext::present(uint32_t frame, uint32_t imageIndex) {
  VkPresentInfoKHR pi{};
  pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  pi.waitSemaphoreCount = 1;
  pi.pWaitSemaphores = &renderFinishedSem_[frame];
  pi.swapchainCount = 1;
  pi.pSwapchains = &swapchain_;
  pi.pImageIndices = &imageIndex;
  pi.pResults = nullptr;
  vkQueuePresentKHR(presentQ_, &pi);
  currentFrame_ = (frame + 1) % kMaxFramesInFlight;
}

void VulkanContext::waitIdle() {
  vkDeviceWaitIdle(device_);
}

// --- DEBUG ONLY: read back post-chain images to raw files ------------------
// Runs after the frame's submit (called from Game::renderScene with the
// --dump-post flag). One-shot command buffer on a temporary pool:
//   SHADER_READ -> TRANSFER_SRC barrier, vkCmdCopyImageToBuffer into
//   host-visible staging, TRANSFER_WRITE -> HOST_READ barrier, submit,
//   wait, memcpy to files. Not part of the normal render path.
void VulkanContext::debugDumpPost(const char* dir) {
  vkQueueWaitIdle(graphicsQ_);

  const uint32_t w = extent_.width, h = extent_.height;
  const uint32_t bw = std::max(1u, w / 2), bh = std::max(1u, h / 2);

  // Staging buffers (host visible + coherent).
  struct Stage { VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE; };
  Stage stages[3];
  const VkDeviceSize sizes[3] = {(VkDeviceSize)bw * bh * 4, // AO (RGBA)
                                 (VkDeviceSize)w * h * 4,   // depth (f32)
                                 (VkDeviceSize)w * h * 4};  // scene (RGBA)
  const VkImage imgs[3] = {aoImage_, depthImage_, offscreenImage_};
  const VkImageAspectFlags aspects[3] = {VK_IMAGE_ASPECT_COLOR_BIT,
                                         VK_IMAGE_ASPECT_DEPTH_BIT,
                                         VK_IMAGE_ASPECT_COLOR_BIT};
  bool ok = true;
  for (int i = 0; i < 3 && ok; i++) {
    if (imgs[i] == VK_NULL_HANDLE) { ok = false; break; }
    VkBufferCreateInfo bc{};
    bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bc.size = sizes[i];
    bc.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (vkCreateBuffer(device_, &bc, nullptr, &stages[i].buf) != VK_SUCCESS) { ok = false; break; }
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(device_, stages[i].buf, &req);
    if (!allocMemory(req.size, req.memoryTypeBits,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &stages[i].mem)) { ok = false; break; }
    if (vkBindBufferMemory(device_, stages[i].buf, stages[i].mem, 0) != VK_SUCCESS) { ok = false; break; }
  }

  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandPoolCreateInfo pci{};
  pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pci.queueFamilyIndex = gfxFamily_;
  if (ok && vkCreateCommandPool(device_, &pci, nullptr, &pool) != VK_SUCCESS) ok = false;

  VkCommandBuffer cb = VK_NULL_HANDLE;
  if (ok) {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &ai, &cb) != VK_SUCCESS) ok = false;
  }

  if (ok) {
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) ok = false;
  }

  if (ok) {
    for (int i = 0; i < 3; i++) {
      // written as attachment/sample target last frame -> transfer source
      VkImageMemoryBarrier to{};
      to.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      to.srcAccessMask = VK_ACCESS_SHADER_READ_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
      to.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      to.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      to.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      to.image = imgs[i];
      to.subresourceRange = {aspects[i], 0, 1, 0, 1};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                           0, nullptr, 0, nullptr, 1, &to);
      VkBufferImageCopy copy{};
      copy.bufferOffset = 0;
      copy.bufferRowLength = 0;
      copy.bufferImageHeight = 0;
      copy.imageSubresource = {aspects[i], 0, 0, 1};
      copy.imageOffset = {0, 0, 0};
      copy.imageExtent = {i == 0 ? bw : w, i == 0 ? bh : h, 1};
      vkCmdCopyImageToBuffer(cb, imgs[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             stages[i].buf, 1, &copy);
      // transfer read -> host read
      VkImageMemoryBarrier host{};
      host.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
      host.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      host.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      host.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      host.image = imgs[i];
      host.subresourceRange = {aspects[i], 0, 1, 0, 1};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT, 0,
                           0, nullptr, 0, nullptr, 1, &host);
    }
    if (vkEndCommandBuffer(cb) != VK_SUCCESS) ok = false;
  }

  if (ok) {
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    if (vkQueueSubmit(graphicsQ_, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) ok = false;
    if (ok && vkQueueWaitIdle(graphicsQ_) != VK_SUCCESS) ok = false;
  }

  if (ok) {
    // Write files: ao.rgba / depth.f32 / scene.rgba + meta.txt
    const char* names[3] = {"ao.rgba", "depth.f32", "scene.rgba"};
    void* mapped[3] = {nullptr, nullptr, nullptr};
    for (int i = 0; i < 3; i++) {
      if (vkMapMemory(device_, stages[i].mem, 0, sizes[i], 0, &mapped[i]) != VK_SUCCESS) { ok = false; break; }
    }
    if (ok) {
      for (int i = 0; i < 3; i++) {
        std::string path = std::string(dir) + "/" + names[i];
        std::FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) { ok = false; break; }
        std::size_t written = std::fwrite(mapped[i], 1, sizes[i], f);
        std::fclose(f);
        if (written != sizes[i]) { ok = false; break; }
        vkUnmapMemory(device_, stages[i].mem);
      }
      std::string meta = std::string(dir) + "/meta.txt";
      std::FILE* f = std::fopen(meta.c_str(), "wb");
      if (f) {
        std::fprintf(f, "full %ux%u half %ux%u surfaceFormat %d\n", w, h, bw, bh,
                     (int)format_);
        std::fclose(f);
      }
    }
    std::printf("[dump] post-chain images -> %s (%s)\n", dir, ok ? "ok" : "FAILED");
  }

  if (cb != VK_NULL_HANDLE) vkFreeCommandBuffers(device_, pool, 1, &cb);
  if (pool != VK_NULL_HANDLE) vkDestroyCommandPool(device_, pool, nullptr);
  for (int i = 0; i < 3; i++) {
    if (stages[i].buf != VK_NULL_HANDLE) vkDestroyBuffer(device_, stages[i].buf, nullptr);
    if (stages[i].mem != VK_NULL_HANDLE) vkFreeMemory(device_, stages[i].mem, nullptr);
    stages[i].buf = VK_NULL_HANDLE;
  }
}

bool VulkanContext::resize(uint32_t w, uint32_t h, std::string* err) {
  winW_ = w;
  winH_ = h;
  waitIdle();
  destroySwapchain();       // composite FBs + views + swapchain
  destroyOffscreenBloom();  // scene FB + bloom FBs + offscreen/bloom images
  destroyDepth();
  if (!createSwapchain(w, h, err)) return false;
  if (!createDepth(w, h, err)) return false;
  if (!createOffscreenBloom(err)) return false;
  if (!createFramebuffers(err)) return false;
  bindPostSets(); // re-bind post descriptors to the (new) images
  return true;
}

void VulkanContext::shutdown() {
  waitIdle();
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    vkDestroyFence(device_, inFlightFences_[i], nullptr);
    vkDestroySemaphore(device_, imageAvailableSem_[i], nullptr);
    vkDestroySemaphore(device_, renderFinishedSem_[i], nullptr);
  }
  // destroySwapchain() destroys the composite framebuffers + swapchain views;
  // destroyOffscreenBloom() the scene/bloom framebuffers + offscreen/bloom
  // images; then depth. Render passes / layouts / samplers follow.
  destroySwapchain();
  destroyOffscreenBloom();
  destroyDepth();
  if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, renderPass_, nullptr);
  if (postRP_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, postRP_, nullptr);
  if (compositeRP_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, compositeRP_, nullptr);
  if (descriptorPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
  if (sceneDSLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, sceneDSLayout_, nullptr);
  if (hudDSLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, hudDSLayout_, nullptr);
  if (post1DSLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, post1DSLayout_, nullptr);
  if (post2DSLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, post2DSLayout_, nullptr);
  if (postSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, postSampler_, nullptr);
  if (depthSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, depthSampler_, nullptr);
  if (fontView_ != VK_NULL_HANDLE) vkDestroyImageView(device_, fontView_, nullptr);
  if (fontImage_ != VK_NULL_HANDLE) vkDestroyImage(device_, fontImage_, nullptr);
  if (fontMem_ != VK_NULL_HANDLE) vkFreeMemory(device_, fontMem_, nullptr);
  if (fontSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, fontSampler_, nullptr);
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    if (uboBuffers_[i] != VK_NULL_HANDLE) vkDestroyBuffer(device_, uboBuffers_[i], nullptr);
    if (uboMem_[i] != VK_NULL_HANDLE) vkFreeMemory(device_, uboMem_[i], nullptr);
  }
  for (uint32_t i = 0; i < kMaxFramesInFlight; i++) {
    if (cmdPools_[i] != VK_NULL_HANDLE) vkDestroyCommandPool(device_, cmdPools_[i], nullptr);
  }
  if (transferPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, transferPool_, nullptr);
  if (device_ != VK_NULL_HANDLE) vkDestroyDevice(device_, nullptr);
  if (surface_ != VK_NULL_HANDLE) vkDestroySurfaceKHR(instance_, surface_, nullptr);
  if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
}

} // namespace nk