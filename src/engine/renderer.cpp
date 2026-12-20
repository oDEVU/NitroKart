// renderer.cpp — pipeline creation + draw call implementation.
#include "renderer.hpp"
#include "font.hpp"
#include <SDL3/SDL.h>
#include <cstring>
#include <cstdio>

// Generated SPIR-V headers (from build dir)
#include "scene_vert.h"
#include "scene_frag.h"
#include "sky_vert.h"
#include "sky_frag.h"
#include "hud_vert.h"
#include "hud_frag.h"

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
                      bool depthTest, bool depthWrite, VkPipeline* out) -> bool {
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
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &dyn;
    gi.layout = layout;
    gi.renderPass = ctx_.renderPass();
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
                sceneLayout_, &sceneVI, true, true, true, &scenePipe_)) {
    *err = "scene pipeline failed";
    return false;
  }
  if (!makePipe(sky_vert_spv, sky_vert_spv_len, sky_frag_spv, sky_frag_spv_len,
                sceneLayout_, &emptyVI, false, false, false, &skyPipe_)) {
    *err = "sky pipeline failed";
    return false;
  }
  if (!makePipe(hud_vert_spv, hud_vert_spv_len, hud_frag_spv, hud_frag_spv_len,
                hudLayout_, &hudVI, false, false, false, &hudPipe_)) {
    *err = "hud pipeline failed";
    return false;
  }
  return true;
}

void Renderer::destroyPipelines() {
  if (scenePipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), scenePipe_, nullptr);
  if (skyPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), skyPipe_, nullptr);
  if (hudPipe_ != VK_NULL_HANDLE) vkDestroyPipeline(ctx_.device(), hudPipe_, nullptr);
  scenePipe_ = skyPipe_ = hudPipe_ = VK_NULL_HANDLE;
  if (sceneLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), sceneLayout_, nullptr);
  if (hudLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(ctx_.device(), hudLayout_, nullptr);
  sceneLayout_ = hudLayout_ = VK_NULL_HANDLE;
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
  return ctx_.beginFrame(imageIndexOut);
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

void Renderer::drawHud(const std::vector<HudVertex>& verts) {
  if (verts.empty()) return;
  if (verts.size() > kHudCapacity) return; // drop oversized HUD (shouldn't happen)
  std::memcpy(hudPtrs_[frame_], verts.data(), verts.size() * sizeof(HudVertex));
  VkCommandBuffer cb = ctx_.commandBuffer(frame_);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudPipe_);
  VkDescriptorSet hudSet = ctx_.hudDescriptorSet();
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, hudLayout_, 0, 1,
                          &hudSet, 0, nullptr);
  VkBuffer buf = hudBuffers_[frame_];
  VkDeviceSize offset = 0;
  vkCmdBindVertexBuffers(cb, 0, 1, &buf, &offset);
  vkCmdDraw(cb, (uint32_t)verts.size(), 1, 0, 0);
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