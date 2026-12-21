// renderer.cpp — pipeline creation + draw call implementation.
#include "renderer.hpp"
#include "font.hpp"
#include <SDL3/SDL.h>
#include <cstring>
#include <cstdio>
#include <algorithm>

// Generated SPIR-V headers (from build dir)
#include "scene_vert.h"
#include "scene_frag.h"
#include "sky_vert.h"
#include "sky_frag.h"
#include "hud_vert.h"
#include "hud_frag.h"
#include "post_vert.h"
#include "bright_frag.h"
#include "blur_frag.h"
#include "composite_frag.h"
#include "ssao_frag.h"

namespace nk {

bool Renderer::init(SDL_Window* window, uint32_t w, uint32_t h, bool validation,
                    std::string* err) {
  if (!ctx_.init(window, w, h, validation, err)) return false;
  if (!createPipelines(err)) return false;
  if (!createHudBuffers()) { *err = "HUD buffers failed"; return false; }
  return true;
}

void Renderer::shutdown() {
  destroyHudBuffers();
  destroyPipelines();
  ctx_.shutdown();
}

bool Renderer::resize(uint32_t w, uint32_t h, std::string* err) {
  return ctx_.resize(w, h, err);
}

// --------------------------------------------------------------------------
// Pipelines
// --------------------------------------------------------------------------

static void writeSPIRV(VkShaderModuleCreateInfo& ci, const uint32_t* words, uint32_t len) {
  ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  ci.codeSize = len * 4;
  ci.pCode = words;
}

bool Renderer::createPipelines(std::string* err) {
  // --- layouts ---
  {
    VkPushConstantRange pc{};
    pc.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pc.offset = 0;
    pc.size = sizeof(DrawPush);
    VkDescriptorSetLayout sceneDS = ctx_.sceneSetLayout();
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &sceneDS;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(ctx_.device(), &li, nullptr, &sceneLayout_) != VK_SUCCESS) {
      *err = "scene layout failed";
      return false;
    }
  }
  {
    VkDescriptorSetLayout hudDS = ctx_.hudSetLayout();
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &hudDS;
    if (vkCreatePipelineLayout(ctx_.device(), &li, nullptr, &hudLayout_) != VK_SUCCESS) {
      *err = "hud layout failed";
      return false;
    }
  }

  // --- shared pipeline state ---
  VkPipelineVertexInputStateCreateInfo vi{};
  vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;

  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;

  std::vector<VkDynamicState> dynStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dyn{};
  dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dyn.dynamicStateCount = (uint32_t)dynStates.size();
  dyn.pDynamicStates = dynStates.data();

  auto makePipe = [&](const uint32_t* vWords, uint32_t vLen, const uint32_t* fWords,
                      uint32_t fLen, VkPipelineLayout layout,
                      const VkPipelineVertexInputStateCreateInfo* vin, bool cullBack,
                      bool depthTest, bool depthWrite, VkRenderPass rp,
                      bool blendOn, VkPipeline* out) -> bool {
    VkShaderModuleCreateInfo vci{}, fci{};
    writeSPIRV(vci, vWords, vLen);
    writeSPIRV(fci, fWords, fLen);
    VkShaderModule vm = VK_NULL_HANDLE, fm = VK_NULL_HANDLE;
    if (vkCreateShaderModule(ctx_.device(), &vci, nullptr, &vm) != VK_SUCCESS ||
        vkCreateShaderModule(ctx_.device(), &fci, nullptr, &fm) != VK_SUCCESS) {
      if (vm != VK_NULL_HANDLE) vkDestroyShaderModule(ctx_.device(), vm, nullptr);
      if (fm != VK_NULL_HANDLE) vkDestroyShaderModule(ctx_.device(), fm, nullptr);
      return false;
    }

    VkGraphicsPipelineCreateInfo gi{};
    gi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gi.stageCount = 2;
    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vm;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fm;
    stages[1].pName = "main";
    gi.pStages = stages;
    gi.pVertexInputState = vin ? vin : &vi; // vi empty when vin==nullptr? careful below
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = &ds;
    // Per-call blend state (the shared `cb` above stays blend-OFF for every
    // other pipeline — post passes must never blend). HUD-only alpha blend:
    // semi-transparent UI panels over the world; text keeps hard edges
    // because hud.frag alpha-tests the atlas (discard < 0.5), so only
    // panel quads (vertex alpha < 1) actually blend.
    VkPipelineColorBlendAttachmentState bAttach = blend;
    VkPipelineColorBlendStateCreateInfo bState = cb;
    if (blendOn) {
      bAttach.blendEnable = VK_TRUE;
      bAttach.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
      bAttach.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
      bAttach.colorBlendOp = VK_BLEND_OP_ADD;
      // Never write alpha: blended HUD alpha (<1) would let the compositor
      // show the desktop wallpaper THROUGH the window. The swapchain must
      // stay fully opaque; blending happens inside the window, over the
      // game scene, not over the desktop.
      bAttach.colorWriteMask &= ~VK_COLOR_COMPONENT_A_BIT;
    }
    bState.pAttachments = &bAttach;
    gi.pColorBlendState = &bState;
    gi.pDynamicState = &dyn;
    gi.layout = layout;
    gi.renderPass = rp;
    gi.subpass = 0;

    rs.cullMode = cullBack ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    // Meshes are built CCW-as-seen-from-outside in a y-up world (GL-style
    // winding; face normal = (b-a) x (c-a)). Vulkan decides front vs back
    // from the signed area in FRAMEBUFFER coordinates (y points down) —
    // opposite sign convention to OpenGL, so the enum names are misleading.
    // With the y-flipped projection above, COUNTER_CLOCKWISE is what makes
    // outward faces front-facing here. (CW was empirically wrong: it culled
    // every road/curb quad — "no ground at all".)
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    ds.depthTestEnable = depthTest;
    ds.depthWriteEnable = depthWrite;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;

    VkResult r = vkCreateGraphicsPipelines(ctx_.device(), VK_NULL_HANDLE, 1, &gi,
                                           nullptr, out);
    vkDestroyShaderModule(ctx_.device(), vm, nullptr);
    vkDestroyShaderModule(ctx_.device(), fm, nullptr);
    return r == VK_SUCCESS;
  };

  // scene vertex input
  VkVertexInputBindingDescription sceneBinding{};
  sceneBinding.binding = 0;
  sceneBinding.stride = sizeof(Vertex);
  sceneBinding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
  VkVertexInputAttributeDescription sceneAttrs[4] = {};
  sceneAttrs[0].location = 0; sceneAttrs[0].binding = 0;
  sceneAttrs[0].format = VK_FORMAT_R32G32B32_SFLOAT; sceneAttrs[0].offset = 0;
  sceneAttrs[1].location = 1; sceneAttrs[1].binding = 0;
  sceneAttrs[1].format = VK_FORMAT_R32G32B32A32_SFLOAT; sceneAttrs[1].offset = 12;
  sceneAttrs[2].location = 2; sceneAttrs[2].binding = 0;
  sceneAttrs[2].format = VK_FORMAT_R32G32B32_SFLOAT; sceneAttrs[2].offset = 28;
  sceneAttrs[3].location = 3; sceneAttrs[3].binding = 0;
  sceneAttrs[3].format = VK_FORMAT_R32_SFLOAT; sceneAttrs[3].offset = 36;
  VkPipelineVertexInputStateCreateInfo sceneVI{};
  sceneVI.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  sceneVI.vertexBindingDescriptionCount = 1;
  sceneVI.pVertexBindingDescriptions = &sceneBinding;
  sceneVI.vertexAttributeDescriptionCount = 4;
  sceneVI.pVertexAttributeDescriptions = sceneAttrs;

  // hud vertex input
  VkVertexInputBindingDescription hudBinding{};
  hudBinding.binding = 0;
  hudBinding.stride = sizeof(HudVertex);
  hudBinding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
  VkVertexInputAttributeDescription hudAttrs[3] = {};
  hudAttrs[0].location = 0; hudAttrs[0].binding = 0;
  hudAttrs[0].format = VK_FORMAT_R32G32_SFLOAT; hudAttrs[0].offset = 0;
  hudAttrs[1].location = 1; hudAttrs[1].binding = 0;
  hudAttrs[1].format = VK_FORMAT_R32G32_SFLOAT; hudAttrs[1].offset = 8;
  hudAttrs[2].location = 2; hudAttrs[2].binding = 0;
  hudAttrs[2].format = VK_FORMAT_R32G32B32A32_SFLOAT; hudAttrs[2].offset = 16;
  VkPipelineVertexInputStateCreateInfo hudVI{};
  hudVI.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  hudVI.vertexBindingDescriptionCount = 1;
  hudVI.pVertexBindingDescriptions = &hudBinding;
  hudVI.vertexAttributeDescriptionCount = 3;
  hudVI.pVertexAttributeDescriptions = hudAttrs;

  // no-vertex-input state (sky)
  VkPipelineVertexInputStateCreateInfo emptyVI{};
  emptyVI.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

  if (!makePipe(scene_vert_spv, scene_vert_spv_len, scene_frag_spv, scene_frag_spv_len,
                sceneLayout_, &sceneVI, true, true, true, ctx_.renderPass(), false,
                &scenePipe_)) {
    *err = "scene pipeline failed";
    return false;
  }
  if (!makePipe(sky_vert_spv, sky_vert_spv_len, sky_frag_spv, sky_frag_spv_len,
                sceneLayout_, &emptyVI, false, false, false, ctx_.renderPass(), false,
                &skyPipe_)) {
    *err = "sky pipeline failed";
    return false;
  }
  // HUD is drawn inside the composite render pass (after the fullscreen
  // triangle), so it lands on top of the post-processed scene and never
  // blooms. Same pipeline state as before, just a different render pass.
  if (!makePipe(hud_vert_spv, hud_vert_spv_len, hud_frag_spv, hud_frag_spv_len,
                hudLayout_, &hudVI, false, false, false, ctx_.compositeRenderPass(),
                true, &hudPipe_)) { // alpha blend ON: semi-transparent panels
    *err = "hud pipeline failed";
    return false;
  }

  // --- post-process pipelines (bright / blur / composite) ---
  // post layout 1: set0 = 1 sampler, push = vec4 params (bright + blur).
  {
    VkPushConstantRange pc{};
    pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = 16;
    VkDescriptorSetLayout ds = ctx_.post1SetLayout();
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &ds;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(ctx_.device(), &li, nullptr, &post1Layout_) != VK_SUCCESS) {
      *err = "post1 layout failed";
      return false;
    }
  }
  // post layout 2: set0 = 3 samplers (scene + bloom + ao),
  // push = params + screenRes (composite).
  {
    VkPushConstantRange pc{};
    pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = 32;
    VkDescriptorSetLayout ds = ctx_.post2SetLayout();
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 1;
    li.pSetLayouts = &ds;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(ctx_.device(), &li, nullptr, &post2Layout_) != VK_SUCCESS) {
      *err = "post2 layout failed";
      return false;
    }
  }
  // ssao layout: set0 = SceneUBO (camera basis + near/far), set1 = depth
  // sampler; push = AO params + half-res extent.
  {
    VkPushConstantRange pc{};
    pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pc.offset = 0;
    pc.size = 32;
    VkDescriptorSetLayout ds[2] = {ctx_.sceneSetLayout(), ctx_.post1SetLayout()};
    VkPipelineLayoutCreateInfo li{};
    li.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    li.setLayoutCount = 2;
    li.pSetLayouts = ds;
    li.pushConstantRangeCount = 1;
    li.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(ctx_.device(), &li, nullptr, &ssaoLayout_) != VK_SUCCESS) {
      *err = "ssao layout failed";
      return false;
    }
  }
  // bright / blur share post.vert (fullscreen triangle, no vertex input);
  // composite likewise. All: no cull, no depth.
  if (!makePipe(post_vert_spv, post_vert_spv_len, bright_frag_spv, bright_frag_spv_len,
                post1Layout_, &emptyVI, false, false, false, ctx_.postRenderPass(), false,
                &brightPipe_)) {
    *err = "bright pipeline failed";
    return false;
  }
  if (!makePipe(post_vert_spv, post_vert_spv_len, blur_frag_spv, blur_frag_spv_len,
                post1Layout_, &emptyVI, false, false, false, ctx_.postRenderPass(), false,
                &blurPipe_)) {
    *err = "blur pipeline failed";
    return false;
  }
  if (!makePipe(post_vert_spv, post_vert_spv_len, composite_frag_spv, composite_frag_spv_len,
                post2Layout_, &emptyVI, false, false, false, ctx_.compositeRenderPass(), false,
                &compositePipe_)) {
    *err = "composite pipeline failed";
    return false;
  }
  // ssao: half-res AO visibility image; reads depth via set1, camera data
  // via the scene UBO at set0. No cull, no depth test (it WRITES the AO
  // target; the scene depth is sampled, not tested).
  if (!makePipe(post_vert_spv, post_vert_spv_len, ssao_frag_spv, ssao_frag_spv_len,
                ssaoLayout_, &emptyVI, false, false, false, ctx_.postRenderPass(), false,
                &ssaoPipe_)) {
    *err = "ssao pipeline failed";
    return false;
  }
  return true;
}

void Renderer::destroyPipelines() {
  if (scenePipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), scenePipe_, nullptr);
  if (skyPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), skyPipe_, nullptr);
  if (hudPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), hudPipe_, nullptr);
  if (brightPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), brightPipe_, nullptr);
  if (blurPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), blurPipe_, nullptr);
  if (compositePipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), compositePipe_, nullptr);
  if (ssaoPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), ssaoPipe_, nullptr);
  scenePipe_ = skyPipe_ = hudPipe_ = brightPipe_ = blurPipe_ = compositePipe_ = ssaoPipe_ = VK_NULL_HANDLE;
  if (sceneLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), sceneLayout_, nullptr);
  if (hudLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), hudLayout_, nullptr);
  if (post1Layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), post1Layout_, nullptr);
  if (post2Layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), post2Layout_, nullptr);
  if (ssaoLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), ssaoLayout_, nullptr);
  sceneLayout_ = hudLayout_ = post1Layout_ = post2Layout_ = ssaoLayout_ = VK_NULL_HANDLE;
}

bool Renderer::createHudBuffers() {
  VkDeviceSize size = kHudCapacity * sizeof(HudVertex);
  VkBufferCreateInfo bc{};
  bc.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bc.size = size;
  bc.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  for (uint32_t i = 0; i < kMaxFIF; i++) {
    if (vkCreateBuffer(ctx_.device(), &bc, nullptr, &hudBuffers_[i]) != VK_SUCCESS)
      return false;
    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(ctx_.device(), hudBuffers_[i], &req);
    // reuse context's findMemoryType via a small helper: allocate device-local?
    // HUD buffer is written by CPU every frame -> host visible + coherent.
    VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    // find type through physical device properties
    VkPhysicalDeviceMemoryProperties mem{};
    vkGetPhysicalDeviceMemoryProperties(ctx_.physicalDevice(), &mem);
    uint32_t mt = ~0u;
    for (uint32_t t = 0; t < mem.memoryTypeCount; t++) {
      if ((req.memoryTypeBits & (1u << t)) && (mem.memoryTypes[t].propertyFlags & flags) == flags) {
        mt = t;
        break;
      }
    }
    if (mt == ~0u) return false;
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = mt;
    if (vkAllocateMemory(ctx_.device(), &ai, nullptr, &hudMem_[i]) != VK_SUCCESS)
      return false;
    vkBindBufferMemory(ctx_.device(), hudBuffers_[i], hudMem_[i], 0);
    void* mapped = nullptr;
    if (vkMapMemory(ctx_.device(), hudMem_[i], 0, size, 0, &mapped) != VK_SUCCESS)
      return false;
    hudPtrs_[i] = (HudVertex*)mapped;
  }
  return true;
}

void Renderer::destroyHudBuffers() {
  for (uint32_t i = 0; i < kMaxFIF; i++) {
    if (hudBuffers_[i] != VK_NULL_HANDLE) vkDestroyBuffer(ctx_.device(), hudBuffers_[i], nullptr);
    if (hudMem_[i] != VK_NULL_HANDLE) vkFreeMemory(ctx_.device(), hudMem_[i], nullptr);
    hudBuffers_[i] = VK_NULL_HANDLE;
    hudMem_[i] = VK_NULL_HANDLE;
    hudPtrs_[i] = nullptr;
  }
}

// --------------------------------------------------------------------------
// Frame
// --------------------------------------------------------------------------

bool Renderer::beginFrame(const SceneUBO& ubo, uint32_t* imageIndexOut) {
  frame_ = ctx_.currentFrame();
  std::memcpy(ctx_.uniformPointer(frame_), &ubo, sizeof(SceneUBO));
  bool ok = ctx_.beginFrame(imageIndexOut);
  imageIndex_ = *imageIndexOut; // remember for the composite framebuffer
  return ok;
}

void Renderer::drawSky() {
  VkCommandBuffer cb = ctx_.commandBuffer(frame_);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipe_);
  VkDescriptorSet set = ctx_.sceneDescriptorSet(frame_);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sceneLayout_, 0, 1,
                          &set, 0, nullptr);
  // Sky is a vertexless fullscreen triangle (gl_VertexIndex); the sky
  // pipeline has no vertex inputs, so no vertex buffer is bound.
  vkCmdDraw(cb, 3, 1, 0, 0);
}

void Renderer::drawMesh(const Mesh& mesh, const Mat4& model, const Vec4& tint) {
  if (!mesh.valid()) return;
  VkCommandBuffer cb = ctx_.commandBuffer(frame_);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, scenePipe_);
  VkDescriptorSet set = ctx_.sceneDescriptorSet(frame_);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, sceneLayout_, 0, 1,
                          &set, 0, nullptr);
  DrawPush push{};
  push.model = model;
  push.tint = tint;
  vkCmdPushConstants(cb, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(DrawPush), &push);
  VkBuffer buf = mesh.buffer;
  VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(cb, 0, 1, &buf, &offset);
  vkCmdDraw(cb, mesh.vertexCount, 1, 0, 0);
}

// --------------------------------------------------------------------------
// Post-process chain: SSAO + (bright -> blur H -> blur V) -> composite (+ HUD).
//
// The scene pass (begun in beginFrame, drawn by drawSky/drawMesh) renders
// into the offscreen colour image + depth. This function:
//   1. ends the scene pass (offscreen + depth -> SHADER_READ),
//   1b. runs SSAO at half res (depth -> ao visibility image),
//   2. runs the bloom chain at half res (bright -> A, blurH: A -> B,
//      blurV: B -> C),
//   3. runs the composite (offscreen·ao + bloomC + saturation + vignette)
//      into the swapchain and draws the HUD in the SAME pass on top (so HUD
//      text never blooms),
//   4. ends the composite pass (swapchain -> PRESENT_SRC).
//
// Explicit image barriers sit between passes: the render-pass-end implicit
// dependency has dstAccessMask=0, so it does not by itself make a written
// image visible to a later pass that samples it through a descriptor.
// --------------------------------------------------------------------------

void Renderer::runPost(const std::vector<HudVertex>& hudVerts) {
  VkCommandBuffer cb = ctx_.commandBuffer(frame_);
  const VkExtent2D full = ctx_.extent();
  const VkExtent2D half{std::max(1u, full.width / 2), std::max(1u, full.height / 2)};

  // Begin a post render pass (loadOp=DONT_CARE -> no clear values) + set the
  // viewport/scissor to the target extent.
  auto beginPass = [&](VkRenderPass rp, VkFramebuffer fb, VkExtent2D ext) {
    VkRenderPassBeginInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = rp;
    rpi.framebuffer = fb;
    rpi.renderArea = {{0, 0}, ext};
    rpi.clearValueCount = 0;
    rpi.pClearValues = nullptr;
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vp{};
    vp.x = 0; vp.y = 0;
    vp.width = static_cast<float>(ext.width);
    vp.height = static_cast<float>(ext.height);
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc{{0, 0}, ext};
    vkCmdSetScissor(cb, 0, 1, &sc);
  };

  // Barrier: image written as a color attachment (previous pass) -> sampled
  // by a fragment shader (next pass). Layout is already SHADER_READ (the
  // previous pass's finalLayout), so this is a pure access/stage dependency.
  auto syncRead = [&](VkImage img) {
    VkImageMemoryBarrier bar{};
    bar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    bar.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    bar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bar.image = img;
    bar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &bar);
  };

  // --- 1. end the scene pass ---
  vkCmdEndRenderPass(cb);
  syncRead(ctx_.offscreenImage()); // scene wrote offscreen; bright reads it

  // --- 1b. SSAO pass: depth -> ao (half res) ---
  // Depth was written by the scene pass's fragment stages (early/late
  // tests); SSAO samples it through a descriptor. Pure access/stage
  // dependency — the layout is already SHADER_READ (scene pass finalLayout).
  {
    VkImageMemoryBarrier dbar{};
    dbar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    dbar.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dbar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dbar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dbar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    dbar.image = ctx_.depthImage();
    dbar.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb,
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                         VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,
                         0, nullptr, 0, nullptr, 1, &dbar);
  }
  beginPass(ctx_.postRenderPass(), ctx_.aoFramebuffer(), half);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ssaoPipe_);
  VkDescriptorSet ssaoSets[2] = {ctx_.sceneDescriptorSet(frame_), ctx_.ssaoSet()};
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, ssaoLayout_, 0, 2,
                          ssaoSets, 0, nullptr);
  struct SsaoPush { Vec4 params; Vec4 halfRes; } sp{
      Vec4{2.5f, 0.03f, 1.0f, 0.f}, // radius (m), bias (m), strength, unused
      Vec4{float(half.width), float(half.height), 0.f, 0.f}};
  vkCmdPushConstants(cb, ssaoLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(sp), &sp);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRenderPass(cb);
  syncRead(ctx_.aoImage()); // SSAO wrote ao; composite reads it

  // --- 2a. bright pass: offscreen -> bloomA (soft-knee threshold) ---
  beginPass(ctx_.postRenderPass(), ctx_.bloomFramebufferA(), half);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, brightPipe_);
  VkDescriptorSet brightSet = ctx_.brightSet();
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post1Layout_, 0, 1,
                          &brightSet, 0, nullptr);
  struct BrightPush { Vec4 params; } bp{Vec4{0.65f, 0.35f, 0.f, 0.f}}; // threshold, knee
  vkCmdPushConstants(cb, post1Layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(bp), &bp);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRenderPass(cb);
  syncRead(ctx_.bloomAImage());

  // --- 2b. blur H: bloomA -> bloomB ---
  beginPass(ctx_.postRenderPass(), ctx_.bloomFramebufferB(), half);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, blurPipe_);
  VkDescriptorSet blurA = ctx_.blurSetA();
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post1Layout_, 0, 1,
                          &blurA, 0, nullptr);
  struct BlurPush { Vec4 params; } buh{Vec4{2.0f / float(half.width), 0.f, 0.f, 0.f}};
  vkCmdPushConstants(cb, post1Layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(buh), &buh);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRenderPass(cb);
  syncRead(ctx_.bloomBImage());

  // --- 2c. blur V: bloomB -> bloomC ---
  beginPass(ctx_.postRenderPass(), ctx_.bloomFramebufferC(), half);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, blurPipe_);
  VkDescriptorSet blurB = ctx_.blurSetB();
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post1Layout_, 0, 1,
                          &blurB, 0, nullptr);
  struct BlurPushV { Vec4 params; } buv{Vec4{0.f, 2.0f / float(half.height), 0.f, 0.f}};
  vkCmdPushConstants(cb, post1Layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(buv), &buv);
  vkCmdDraw(cb, 3, 1, 0, 0);
  vkCmdEndRenderPass(cb);
  syncRead(ctx_.bloomCImage());

  // --- 3. composite (+ HUD) into the swapchain ---
  beginPass(ctx_.compositeRenderPass(), ctx_.compositeFramebuffer(imageIndex_), full);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, compositePipe_);
  VkDescriptorSet compSet = ctx_.compositeSet();
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, post2Layout_, 0, 1,
                          &compSet, 0, nullptr);
  struct CompPush { Vec4 params; Vec4 screenRes; } cp{
      Vec4{0.55f, 1.15f, 1.6f, 0.f}, // bloom strength, saturation, AO gamma (power)
      Vec4{float(full.width), float(full.height), 0.f, 0.f}};
  vkCmdPushConstants(cb, post2Layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                     sizeof(cp), &cp);
  vkCmdDraw(cb, 3, 1, 0, 0); // fullscreen triangle

  // HUD in the same pass (pipeline switch); opaque glyphs over the scene.
  if (!hudVerts.empty() && hudVerts.size() <= kHudCapacity) {
    std::memcpy(hudPtrs_[frame_], hudVerts.data(), hudVerts.size() * sizeof(HudVertex));
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudPipe_);
    VkDescriptorSet hudSet = ctx_.hudDescriptorSet();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudLayout_, 0, 1,
                            &hudSet, 0, nullptr);
    VkBuffer buf = hudBuffers_[frame_];
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &buf, &offset);
    vkCmdDraw(cb, (uint32_t)hudVerts.size(), 1, 0, 0);
  }

  // --- 4. end the composite pass (swapchain -> PRESENT_SRC) ---
  vkCmdEndRenderPass(cb);
}

void Renderer::endFrame(uint32_t frame, uint32_t imageIndex) {
  ctx_.endFrame(frame);
  ctx_.present(frame, imageIndex);
}

void Renderer::waitIdle() { ctx_.waitIdle(); }

Mesh Renderer::createMesh(const std::vector<Vertex>& verts) {
  Mesh m;
  if (verts.empty()) return m;
  VkDeviceSize size = verts.size() * sizeof(Vertex);
  bool ok = ctx_.createVertexBuffer(verts.data(), size, &m.buffer, &m.memory);
  if (!ok) {
    m.buffer = VK_NULL_HANDLE;
    m.memory = VK_NULL_HANDLE;
    return m;
  }
  m.vertexCount = (uint32_t)verts.size();
  return m;
}

void Renderer::destroyMesh(Mesh& mesh) {
  ctx_.destroyVertexBuffer(mesh.buffer, mesh.memory);
  mesh.buffer = VK_NULL_HANDLE;
  mesh.memory = VK_NULL_HANDLE;
  mesh.vertexCount = 0;
}

void Renderer::setClearColor(Vec4 c) {
  ctx_.setClearColor(c.x, c.y, c.z, c.w);
}

} // namespace nk