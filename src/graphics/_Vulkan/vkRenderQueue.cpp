// vkRenderQueue.cpp — 多层管线 GPU 层队列执行器（P4 地基）。
//
// 把 CPU 层队列接到 GPU：collectRenderLayer 做层掩码解析 + 层内排序，本执行器逐项
// 按解析出的程序（item.aLayerProgram[layer] → material.aProgram）走 canonical 路径绘制。
// 程序对象的 aRuntime 持有 VkPipeline；aDesc.aEntries 指向真实 .spv（供 CPU 校验/解析）。
//
// v1 边界（登记，后续砖扩展）：
//   * 支持 vec3 位置几何（aVertexStride 0/12）与完整 VkVertex3D（stride 44）；前向 canonical
//     管线统一 stride 44（vec3 上传展开补法线/切线），阴影/混排走 vec3；gn.layer / gn.layer.alt 内置程序；
//   * 每程序一条管线（前向不透明/透明共用，透明层的混合状态变体留后续）；
//   * 几何用帧内 bump 上传（每 flush 重置偏移），材质 UBO 用环形槽避免连续 draw 覆盖。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkRenderQueue.h"
#include "vkBindingLayoutGpu.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

struct alignas(16) sQUEUE_PUSH {
    float aModel[16];
    float aOverride[4];
};

const uint32_t kMaterialSlots = 8;
const VkDeviceSize kVertexArenaBytes = 64 * 1024;
const VkDeviceSize kIndexArenaBytes = 16 * 1024;

GN3d::sVK_BINDING_LAYOUTS s_layouts;
GN3d::sVK_BINDING_PIPELINE_LAYOUTS s_pipeLayouts;
// 每程序两条管线变体（sLAYER_RUNTIME 见 vkRenderQueue.h）：opaque + overlay。
sLAYER_RUNTIME s_rtLayer = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
sLAYER_RUNTIME s_rtLayerAlt = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
std::vector<uint32_t> s_vertSpv, s_fragSpv, s_altFragSpv;
std::vector<uint32_t> s_shadowVertSpv;
VkPipeline s_shadowPipeline = VK_NULL_HANDLE;
VkDescriptorSet s_shadowSet[4] = {};
// P6 混排：mixedRenderPass（LOAD hdr 颜色 + LOAD gDepth 深度）+ 单采样前向管线。
VkRenderPass s_mixedRenderPass = VK_NULL_HANDLE;
VkFramebuffer s_mixedFramebuffer = VK_NULL_HANDLE;
sLAYER_RUNTIME s_rtLayerMixed = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
bool s_mixedReady = false;
// 混排 MSAA 预载：把单采样延迟背景（hdr 色 + gDepth 深度）采样写入复用的主 MSAA 目标。
VkRenderPass s_preloadRenderPass = VK_NULL_HANDLE;
VkFramebuffer s_preloadFramebuffer = VK_NULL_HANDLE;
VkPipeline s_preloadPipeline = VK_NULL_HANDLE;
VkPipelineLayout s_preloadPipelineLayout = VK_NULL_HANDLE;
VkDescriptorSetLayout s_preloadSetLayout = VK_NULL_HANDLE;
VkDescriptorSet s_preloadSet = VK_NULL_HANDLE;
std::vector<uint32_t> s_preloadVertSpv;
std::vector<uint32_t> s_preloadFragSpv;

GN3d::sSHADER_PROGRAM s_progLayer;
GN3d::sSHADER_PROGRAM s_progLayerAlt;
GN3d::sSHADER_PROGRAM s_progShadow;
GN3d::sSHADER_PROGRAM s_progGBuffer;
std::vector<uint32_t> s_gbufferVertSpv, s_gbufferFragSpv;

VkBuffer s_sceneUBO = VK_NULL_HANDLE;
VkDeviceMemory s_sceneMem = VK_NULL_HANDLE;
VkBuffer s_materialUBO[kMaterialSlots] = {};
VkDeviceMemory s_materialMem[kMaterialSlots] = {};
VkBuffer s_vertexArena = VK_NULL_HANDLE, s_indexArena = VK_NULL_HANDLE;
VkDeviceMemory s_vertexMem = VK_NULL_HANDLE, s_indexMem = VK_NULL_HANDLE;
VkDescriptorSet s_sceneSet = VK_NULL_HANDLE;
VkDescriptorSet s_materialSet[kMaterialSlots] = {};
uint32_t s_materialCursor = 0;
bool s_ready = false;

GN3d::sPIPELINE_DESC makeQueuePipelineDesc(const std::vector<uint32_t> &frag, bool depthWrite,
                                           VkCompareOp compare, GN3d::ePIPELINE_BLEND blend,
                                           uint32_t stride = 12) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = s_vertSpv.data();
    desc.aVertSize = s_vertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = frag.data();
    desc.aFragSize = frag.size() * sizeof(uint32_t);
    desc.aVertexLayout.Clear();
    desc.aVertexLayout.Add(0, 0, VK_FORMAT_R32G32B32_SFLOAT);
    desc.aVertexLayout.aStride = stride;
    desc.aRenderPass = GN_Vk.renderPass3D;
    desc.aSubpass = 0;
    desc.aLayout = s_pipeLayouts.aStatic;
    desc.aDepthTest = true;
    desc.aDepthWrite = depthWrite;
    desc.aDepthCompare = compare;
    desc.aDepthStencil = true;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
    desc.aBlend = blend;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = GN_Vk.msaaSamples;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    desc.aViewport = VkViewport{0.0f, 0.0f, (float)GN_Vk.swapchainExtent.width,
                                (float)GN_Vk.swapchainExtent.height, 0.0f, 1.0f};
    desc.aScissor = VkRect2D{{0, 0}, GN_Vk.swapchainExtent};
    desc.aCustomBlend = false;
    return desc;
}

// 用真实 SPIR-V 填一个支持 FORWARD_OPAQUE|FORWARD_ALPHA 的程序描述。
void fillProgramDesc(GN3d::sSHADER_PROGRAM &prog, const char *name, uint32_t id,
                     const std::vector<uint32_t> &frag, sLAYER_RUNTIME *runtime) {
    std::memset(&prog, 0, sizeof(prog));
    prog.aId = id;
    prog.aRuntime = runtime;
    GN3d::sSHADER_PROGRAM_DESC &d = prog.aDesc;
    d.aName = name;
    d.aLayerMask = (1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE) |
                   (1u << (uint32_t)GN3d::eLAYER_FORWARD_ALPHA);
    d.aFlags = 0;
    d.aVertexFormat = GN3d::eVF_STATIC;
    d.aSkinData = GN3d::eSKIN_NONE;
    d.aLayoutVersion = GN3d::kBindingLayoutVersion;
    for(uint32_t layer = 0; layer < (uint32_t)GN3d::eLAYER_COUNT; ++layer) {
        GN3d::sSHADER_ENTRY &e = d.aEntries[layer];
        e.aBlend = e.aDepthTest = e.aDepthWrite = e.aCullBack = e.aTopology = -1;
        if(layer == (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE ||
           layer == (uint32_t)GN3d::eLAYER_FORWARD_ALPHA) {
            e.aVertSpv = s_vertSpv.data();
            e.aVertSize = (uint32_t)(s_vertSpv.size() * sizeof(uint32_t));
            e.aFragSpv = frag.data();
            e.aFragSize = (uint32_t)(frag.size() * sizeof(uint32_t));
            e.aPushConstantSize = 80; // mat4 + vec4
        }
    }
}

// canonical 阴影管线：深度专用（0 颜色附件、无片元）、shadowRenderPass、aShadow 布局、
// vec3 顶点、深度偏移与 legacy 阴影一致（1.25/1.75）。
GN3d::sPIPELINE_DESC makeShadowPipelineDesc() {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = s_shadowVertSpv.data();
    desc.aVertSize = s_shadowVertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = nullptr;
    desc.aFragSize = 0;
    desc.aVertexLayout.Clear();
    desc.aVertexLayout.Add(0, 0, VK_FORMAT_R32G32B32_SFLOAT);
    desc.aVertexLayout.aStride = 12;
    desc.aRenderPass = GN_Vk.shadowRenderPass;
    desc.aSubpass = 0;
    desc.aLayout = s_pipeLayouts.aShadow;
    desc.aDepthTest = true;
    desc.aDepthWrite = true;
    desc.aDepthCompare = VK_COMPARE_OP_LESS;
    desc.aDepthStencil = true;
    desc.aDepthBiasEnable = true;
    desc.aDepthBiasConstant = 1.25f;
    desc.aDepthBiasSlope = 1.75f;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
    desc.aBlend = GN3d::eBLEND_NONE;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = VK_SAMPLE_COUNT_1_BIT;
    desc.aColorAttachmentCount = 0;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    const float sm = (float)GN_Vk.shadowMapSize;
    desc.aViewport = VkViewport{0.0f, 0.0f, sm, sm, 0.0f, 1.0f};
    desc.aScissor = VkRect2D{{0, 0}, {GN_Vk.shadowMapSize, GN_Vk.shadowMapSize}};
    desc.aCustomBlend = false;
    return desc;
}

// 4 个 canonical 阴影描述符集：set0 binding12 指向 shadowUBOBuffer 各级槽（槽距 256）。
bool createShadowSets() {
    if(GN_Vk.shadowUBOBuffer == VK_NULL_HANDLE) return false;
    VkDescriptorSetLayout layouts[4] = {s_layouts.aShadow, s_layouts.aShadow, s_layouts.aShadow,
                                        s_layouts.aShadow};
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = GN_Vk.descriptorPool;
    alloc.descriptorSetCount = 4;
    alloc.pSetLayouts = layouts;
    if(vkAllocateDescriptorSets(GN_Vk.device, &alloc, s_shadowSet) != VK_SUCCESS) return false;
    for(uint32_t i = 0; i < 4; ++i) {
        VkDescriptorBufferInfo info{};
        info.buffer = GN_Vk.shadowUBOBuffer;
        info.offset = (VkDeviceSize)i * 256;
        info.range = 64;
        VkWriteDescriptorSet w{};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = s_shadowSet[i];
        w.dstBinding = 12;
        w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w.descriptorCount = 1;
        w.pBufferInfo = &info;
        vkUpdateDescriptorSets(GN_Vk.device, 1, &w, 0, nullptr);
    }
    return true;
}

bool createQueueBuffers() {
    CreateBuf(64, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_sceneUBO, s_sceneMem);
    if(!s_sceneUBO) return false;
    for(uint32_t i = 0; i < kMaterialSlots; ++i) {
        CreateBuf(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                  s_materialUBO[i], s_materialMem[i]);
        if(!s_materialUBO[i]) return false;
    }
    CreateBuf(kVertexArenaBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_vertexArena, s_vertexMem);
    CreateBuf(kIndexArenaBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_indexArena, s_indexMem);
    return s_vertexArena && s_indexArena;
}

bool createQueueSets() {
    const uint32_t setCount = 1u + kMaterialSlots;
    VkDescriptorSetLayout setLayouts[1 + kMaterialSlots];
    setLayouts[0] = s_layouts.aScene;
    for(uint32_t i = 0; i < kMaterialSlots; ++i) setLayouts[1 + i] = s_layouts.aMaterial;
    VkDescriptorSet sets[1 + kMaterialSlots] = {};
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = GN_Vk.descriptorPool;
    alloc.descriptorSetCount = setCount;
    alloc.pSetLayouts = setLayouts;
    if(vkAllocateDescriptorSets(GN_Vk.device, &alloc, sets) != VK_SUCCESS) return false;
    s_sceneSet = sets[0];
    for(uint32_t i = 0; i < kMaterialSlots; ++i) s_materialSet[i] = sets[1 + i];

    VkDescriptorBufferInfo sceneInfo{};
    sceneInfo.buffer = s_sceneUBO;
    sceneInfo.range = 64;
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = s_sceneSet;
    w.dstBinding = 0;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.descriptorCount = 1;
    w.pBufferInfo = &sceneInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &w, 0, nullptr);
    for(uint32_t i = 0; i < kMaterialSlots; ++i) {
        VkDescriptorBufferInfo mi{};
        mi.buffer = s_materialUBO[i];
        mi.range = 256;
        VkWriteDescriptorSet mw{};
        mw.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        mw.dstSet = s_materialSet[i];
        mw.dstBinding = 0;
        mw.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        mw.descriptorCount = 1;
        mw.pBufferInfo = &mi;
        vkUpdateDescriptorSets(GN_Vk.device, 1, &mw, 0, nullptr);
    }
    return true;
}

bool ensureQueueReady() {
    if(s_ready) return true;
    if(!GN_Vk.initialized) return false;
    if(!GN3d::CreateCanonicalBindingLayouts(GN_Vk.device, s_layouts)) return false;
    if(!GN3d::CreateCanonicalPipelineLayouts(GN_Vk.device, s_layouts, s_pipeLayouts)) {
        GN3d::DestroyCanonicalBindingLayouts(GN_Vk.device, s_layouts);
        return false;
    }
    s_vertSpv = LoadSPIRVFile("assets/shaders/gn3d_layer.vert.spv");
    s_fragSpv = LoadSPIRVFile("assets/shaders/gn3d_layer.frag.spv");
    s_altFragSpv = LoadSPIRVFile("assets/shaders/gn3d_layer_alt.frag.spv");
    if(s_vertSpv.empty() || s_fragSpv.empty() || s_altFragSpv.empty()) {
        GN_VkRenderQueueShutdown();
        return false;
    }
    s_rtLayer.aOpaque = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_fragSpv, true, VK_COMPARE_OP_LESS, GN3d::eBLEND_NONE, 44));
    s_rtLayer.aOverlay = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_fragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_NONE, 44));
    s_rtLayer.aBlend = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_fragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_ALPHA, 44));
    s_rtLayerAlt.aOpaque = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_altFragSpv, true, VK_COMPARE_OP_LESS, GN3d::eBLEND_NONE, 44));
    s_rtLayerAlt.aOverlay = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_altFragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_NONE, 44));
    s_rtLayerAlt.aBlend = GN_Vk.aPipelineCache.GetOrCreate(
        makeQueuePipelineDesc(s_altFragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_ALPHA, 44));
    if(!s_rtLayer.aOpaque || !s_rtLayer.aOverlay || !s_rtLayer.aBlend || !s_rtLayerAlt.aOpaque ||
       !s_rtLayerAlt.aOverlay || !s_rtLayerAlt.aBlend) {
        std::fprintf(stderr, "[GN_Vk] 层队列管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
        GN_VkRenderQueueShutdown();
        return false;
    }
    fillProgramDesc(s_progLayer, "gn.layer", 0, s_fragSpv, &s_rtLayer);
    fillProgramDesc(s_progLayerAlt, "gn.layer.alt", 1, s_altFragSpv, &s_rtLayerAlt);
    // canonical 阴影管线 + 4 级描述符集（binding12 → 各级 lightVP 槽）。
    s_shadowVertSpv = LoadSPIRVFile("assets/shaders/gn3d_shadow_layer.vert.spv");
    if(!s_shadowVertSpv.empty()) {
        s_shadowPipeline = GN_Vk.aPipelineCache.GetOrCreate(makeShadowPipelineDesc());
        if(!s_shadowPipeline || !createShadowSets()) {
            std::fprintf(stderr, "[GN_Vk] canonical 阴影管线/集创建失败\n");
            GN_VkRenderQueueShutdown();
            return false;
        }
        // 内置阴影程序：SHADOW 入口（深度专用，无片元），供渲染项层掩码解析收集。
        std::memset(&s_progShadow, 0, sizeof(s_progShadow));
        s_progShadow.aId = 2;
        s_progShadow.aDesc.aName = "gn.depth";
        s_progShadow.aDesc.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_SHADOW;
        s_progShadow.aDesc.aLayoutVersion = GN3d::kBindingLayoutVersion;
        s_progShadow.aDesc.aVertexFormat = GN3d::eVF_STATIC;
        s_progShadow.aDesc.aSkinData = GN3d::eSKIN_NONE;
        GN3d::sSHADER_ENTRY &se = s_progShadow.aDesc.aEntries[GN3d::eLAYER_SHADOW];
        se.aBlend = se.aDepthTest = se.aDepthWrite = se.aCullBack = se.aTopology = -1;
        se.aVertSpv = s_shadowVertSpv.data();
        se.aVertSize = (uint32_t)(s_shadowVertSpv.size() * sizeof(uint32_t));
        se.aPushConstantSize = 64;
    }
    // 内置 G-Buffer 程序：GBUFFER 入口（gn3d_gbuffer vert/frag），供层掩码解析收集。
    s_gbufferVertSpv = LoadSPIRVFile("assets/shaders/gn3d_gbuffer.vert.spv");
    s_gbufferFragSpv = LoadSPIRVFile("assets/shaders/gn3d_gbuffer.frag.spv");
    if(!s_gbufferVertSpv.empty() && !s_gbufferFragSpv.empty()) {
        std::memset(&s_progGBuffer, 0, sizeof(s_progGBuffer));
        s_progGBuffer.aId = 3;
        s_progGBuffer.aDesc.aName = "gn.gbuffer";
        s_progGBuffer.aDesc.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_GBUFFER;
        s_progGBuffer.aDesc.aLayoutVersion = GN3d::kBindingLayoutVersion;
        s_progGBuffer.aDesc.aVertexFormat = GN3d::eVF_STATIC;
        s_progGBuffer.aDesc.aSkinData = GN3d::eSKIN_NONE;
        GN3d::sSHADER_ENTRY &ge = s_progGBuffer.aDesc.aEntries[GN3d::eLAYER_GBUFFER];
        ge.aBlend = ge.aDepthTest = ge.aDepthWrite = ge.aCullBack = ge.aTopology = -1;
        ge.aVertSpv = s_gbufferVertSpv.data();
        ge.aVertSize = (uint32_t)(s_gbufferVertSpv.size() * sizeof(uint32_t));
        ge.aFragSpv = s_gbufferFragSpv.data();
        ge.aFragSize = (uint32_t)(s_gbufferFragSpv.size() * sizeof(uint32_t));
        ge.aPushConstantSize = 96;
    }
    if(!createQueueBuffers() || !createQueueSets()) {
        GN_VkRenderQueueShutdown();
        return false;
    }
    s_ready = true;
    return true;
}

void destroyQueueBuffer(VkBuffer &buf, VkDeviceMemory &mem) {
    if(GN_Vk.device) {
        if(buf != VK_NULL_HANDLE) vkDestroyBuffer(GN_Vk.device, buf, nullptr);
        if(mem != VK_NULL_HANDLE) vkFreeMemory(GN_Vk.device, mem, nullptr);
    }
    buf = VK_NULL_HANDLE;
    mem = VK_NULL_HANDLE;
}

// 把一项几何 bump 上传到 arena，返回顶点/索引偏移；容量不足返回 false。
// fullVertex=true → 目标 VkVertex3D（stride 44，前向 canonical 管线）；false → vec3（stride 12，
// 阴影/混排管线）。源格式由 item.aVertexStride 决定（0/12=vec3，44=VkVertex3D），按需展开/提取。
bool uploadItem(const GN3d::sRENDER_ITEM &item, VkDeviceSize &vertOffset, VkDeviceSize &idxOffset,
                VkDeviceSize &vertCursor, VkDeviceSize &idxCursor, bool fullVertex) {
    const uint32_t srcStride = (item.aVertexStride == 44u) ? 44u : 12u;
    const uint32_t dstStride = fullVertex ? 44u : 12u;
    const VkDeviceSize vertBytes = (VkDeviceSize)item.aVertexCount * dstStride;
    const VkDeviceSize idxBytes = (VkDeviceSize)item.aIndexCount * 4u;
    if(vertCursor + vertBytes > kVertexArenaBytes || idxCursor + idxBytes > kIndexArenaBytes)
        return false;
    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, s_vertexMem, vertCursor, vertBytes, 0, &mapped) != VK_SUCCESS)
        return false;
    if(srcStride == dstStride) {
        std::memcpy(mapped, item.aVertices, (size_t)vertBytes);
    } else {
        const uint8_t *src = (const uint8_t *)item.aVertices;
        uint8_t *dst = (uint8_t *)mapped;
        for(uint32_t v = 0; v < item.aVertexCount; ++v) {
            const float *s = (const float *)(src + (size_t)v * srcStride);
            float *d = (float *)(dst + (size_t)v * dstStride);
            if(dstStride == 44u) {
                // vec3 → VkVertex3D：补法线 +Z / 切线 +X（与 G-Buffer flush 一致）。
                GNg::VkVertex3D vert;
                std::memset(&vert, 0, sizeof(vert));
                vert.px = s[0];
                vert.py = s[1];
                vert.pz = s[2];
                vert.nz = 1.0f;
                vert.tx = 1.0f;
                std::memcpy(d, &vert, sizeof(vert));
            } else {
                // VkVertex3D → vec3：取位置三分量。
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
            }
        }
    }
    vkUnmapMemory(GN_Vk.device, s_vertexMem);
    vertOffset = vertCursor;
    vertCursor += vertBytes;
    if(idxBytes > 0) {
        if(vkMapMemory(GN_Vk.device, s_indexMem, idxCursor, idxBytes, 0, &mapped) != VK_SUCCESS)
            return false;
        std::memcpy(mapped, item.aIndices, (size_t)idxBytes);
        vkUnmapMemory(GN_Vk.device, s_indexMem);
        idxOffset = idxCursor;
        idxCursor += idxBytes;
    }
    return true;
}

} // namespace

bool GN_VkRenderQueueInit() { return ensureQueueReady(); }
const GN3d::sSHADER_PROGRAM *GN_VkLayerProgram() { return &s_progLayer; }
const GN3d::sSHADER_PROGRAM *GN_VkLayerAltProgram() { return &s_progLayerAlt; }
const GN3d::sSHADER_PROGRAM *GN_VkShadowProgram() { return &s_progShadow; }
const GN3d::sSHADER_PROGRAM *GN_VkGBufferProgram() { return &s_progGBuffer; }

void GN_VkRenderQueueShutdown() {
    if(GN_Vk.device && GN_Vk.descriptorPool) {
        if(s_sceneSet != VK_NULL_HANDLE)
            vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_sceneSet);
        for(uint32_t i = 0; i < kMaterialSlots; ++i) {
            if(s_materialSet[i] != VK_NULL_HANDLE)
                vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_materialSet[i]);
            s_materialSet[i] = VK_NULL_HANDLE;
        }
        for(uint32_t i = 0; i < 4; ++i) {
            if(s_shadowSet[i] != VK_NULL_HANDLE)
                vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_shadowSet[i]);
            s_shadowSet[i] = VK_NULL_HANDLE;
        }
    }
    s_sceneSet = VK_NULL_HANDLE;
    destroyQueueBuffer(s_sceneUBO, s_sceneMem);
    for(uint32_t i = 0; i < kMaterialSlots; ++i) destroyQueueBuffer(s_materialUBO[i], s_materialMem[i]);
    destroyQueueBuffer(s_vertexArena, s_vertexMem);
    destroyQueueBuffer(s_indexArena, s_indexMem);
    if(GN_Vk.device) {
        GN3d::DestroyCanonicalPipelineLayouts(GN_Vk.device, s_pipeLayouts);
        GN3d::DestroyCanonicalBindingLayouts(GN_Vk.device, s_layouts);
        if(s_mixedFramebuffer != VK_NULL_HANDLE)
            vkDestroyFramebuffer(GN_Vk.device, s_mixedFramebuffer, nullptr);
        if(s_mixedRenderPass != VK_NULL_HANDLE)
            vkDestroyRenderPass(GN_Vk.device, s_mixedRenderPass, nullptr);
        if(s_preloadSet != VK_NULL_HANDLE && GN_Vk.descriptorPool)
            vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_preloadSet);
        if(s_preloadFramebuffer != VK_NULL_HANDLE)
            vkDestroyFramebuffer(GN_Vk.device, s_preloadFramebuffer, nullptr);
        if(s_preloadRenderPass != VK_NULL_HANDLE)
            vkDestroyRenderPass(GN_Vk.device, s_preloadRenderPass, nullptr);
        if(s_preloadPipelineLayout != VK_NULL_HANDLE)
            vkDestroyPipelineLayout(GN_Vk.device, s_preloadPipelineLayout, nullptr);
        if(s_preloadSetLayout != VK_NULL_HANDLE)
            vkDestroyDescriptorSetLayout(GN_Vk.device, s_preloadSetLayout, nullptr);
    }
    s_mixedFramebuffer = VK_NULL_HANDLE;
    s_mixedRenderPass = VK_NULL_HANDLE;
    s_rtLayerMixed = sLAYER_RUNTIME{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    s_mixedReady = false;
    s_preloadSet = VK_NULL_HANDLE;
    s_preloadFramebuffer = VK_NULL_HANDLE;
    s_preloadRenderPass = VK_NULL_HANDLE;
    s_preloadPipelineLayout = VK_NULL_HANDLE;
    s_preloadSetLayout = VK_NULL_HANDLE;
    s_preloadPipeline = VK_NULL_HANDLE; // 管线归 aPipelineCache 所有
    s_preloadVertSpv.clear();
    s_preloadFragSpv.clear();
    s_rtLayer = sLAYER_RUNTIME{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    s_rtLayerAlt = sLAYER_RUNTIME{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    s_progLayer.aRuntime = nullptr;
    s_progLayerAlt.aRuntime = nullptr;
    s_vertSpv.clear();
    s_fragSpv.clear();
    s_altFragSpv.clear();
    s_shadowVertSpv.clear();
    s_shadowPipeline = VK_NULL_HANDLE;
    s_gbufferVertSpv.clear();
    s_gbufferFragSpv.clear();
    s_materialCursor = 0;
    s_ready = false;
}

uint32_t GN_VkFlushLayer(const GN3d::sRENDER_QUEUE &queue, GN3d::eRENDER_LAYER layer,
                         const sMAT44 &viewProj) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return 0;
    if(!ensureQueueReady()) return 0;

    GN3d::sRENDER_ITEM items[GN3d::kMaxRenderItems];
    uint32_t count = 0;
    char reason[128];
    if(!GN3d::collectRenderLayer(&queue, layer, viewProj, items, GN3d::kMaxRenderItems, &count,
                                 reason, sizeof(reason)))
        return 0;
    if(count == 0) return 0;

    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, s_sceneMem, 0, 64, 0, &mapped) != VK_SUCCESS) return 0;
    std::memcpy(mapped, viewProj.m, 64);
    vkUnmapMemory(GN_Vk.device, s_sceneMem);

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    VkDeviceSize vertCursor = 0, idxCursor = 0;
    uint32_t drawn = 0;
    for(uint32_t i = 0; i < count; ++i) {
        const GN3d::sRENDER_ITEM &item = items[i];
        const GN3d::sSHADER_PROGRAM *prog =
            item.aLayerProgram[layer] ? item.aLayerProgram[layer] : item.aMaterial->aProgram;
        const sLAYER_RUNTIME *runtime = (const sLAYER_RUNTIME *)prog->aRuntime;
        if(!runtime) continue;
        // 不透明层（阴影/G-Buffer/前向不透明）用深度写开变体；前向透明层用 alpha 混合
        // 变体；其余（描边/效果）用深度写关 + LEQUAL 无混合变体（§3.2 层状态表）。
        VkPipeline pipeline;
        if(layer == GN3d::eLAYER_SHADOW || layer == GN3d::eLAYER_GBUFFER ||
           layer == GN3d::eLAYER_FORWARD_OPAQUE)
            pipeline = runtime->aOpaque;
        else if(layer == GN3d::eLAYER_FORWARD_ALPHA)
            pipeline = runtime->aBlend;
        else
            pipeline = runtime->aOverlay;
        if(pipeline == VK_NULL_HANDLE) continue;

        VkDeviceSize vertOffset = 0, idxOffset = 0;
        if(!uploadItem(item, vertOffset, idxOffset, vertCursor, idxCursor, true)) continue;

        const uint32_t slot = s_materialCursor % kMaterialSlots;
        s_materialCursor = (s_materialCursor + 1u) % kMaterialSlots;
        if(vkMapMemory(GN_Vk.device, s_materialMem[slot], 0, 256, 0, &mapped) != VK_SUCCESS)
            continue;
        std::memcpy(mapped, &item.aMaterial->aUbo, 256);
        vkUnmapMemory(GN_Vk.device, s_materialMem[slot]);

        sQUEUE_PUSH push{};
        std::memcpy(push.aModel, item.aModelMatrix.m, 64);
        // override0.x = 描边外扩系数（材质 aCustom[0].x）；其余程序忽略。<=0 时 shader 回退 1.4。
        push.aOverride[0] = item.aMaterial->aUbo.aCustom[0][0];
        const VkDescriptorSet sets[2] = {s_sceneSet, s_materialSet[slot]};
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayouts.aStatic, 0, 2,
                                sets, 0, nullptr);
        vkCmdPushConstants(cb, s_pipeLayouts.aStatic,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), &push);
        vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexArena, &vertOffset);
        if(item.aIndexCount > 0) {
            vkCmdBindIndexBuffer(cb, s_indexArena, idxOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cb, item.aIndexCount, 1, 0, 0, 0);
        } else {
            vkCmdDraw(cb, item.aVertexCount, 1, 0, 0);
        }
        ++drawn;
    }
    return drawn;
}

// 在指定 cascade 的阴影 pass 内执行 SHADOW 层。用 canonical 深度管线（binding12 lightVP）
// 覆盖 ShadowPassBegin 默认绑定的 legacy 管线；几何 bump 上传，push 仅模型 64 B。
uint32_t GN_VkFlushShadowLayer(const GN3d::sRENDER_QUEUE &queue, const sMAT44 &lightViewProj,
                               uint32_t cascadeIndex) {
    if(!GN_Vk.initialized || cascadeIndex >= 4) return 0;
    if(!ensureQueueReady() || s_shadowPipeline == VK_NULL_HANDLE) return 0;
    if(GN_Vk.in3DPass || GN_Vk.inShadowPass) return 0;

    GN3d::sRENDER_ITEM items[GN3d::kMaxRenderItems];
    uint32_t count = 0;
    char reason[128];
    if(!GN3d::collectRenderLayer(&queue, GN3d::eLAYER_SHADOW, lightViewProj, items,
                                 GN3d::kMaxRenderItems, &count, reason, sizeof(reason)))
        return 0;
    if(count == 0) return 0;

    GNg::GN_VkShadowPassBegin(&lightViewProj, cascadeIndex);
    if(!GN_Vk.inShadowPass) return 0;

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_shadowPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayouts.aShadow, 0, 1,
                            &s_shadowSet[cascadeIndex], 0, nullptr);
    VkDeviceSize vertCursor = 0, idxCursor = 0;
    uint32_t drawn = 0;
    for(uint32_t i = 0; i < count; ++i) {
        const GN3d::sRENDER_ITEM &item = items[i];
        VkDeviceSize vertOffset = 0, idxOffset = 0;
        if(!uploadItem(item, vertOffset, idxOffset, vertCursor, idxCursor, false)) continue;
        float model[16];
        std::memcpy(model, item.aModelMatrix.m, 64);
        vkCmdPushConstants(cb, s_pipeLayouts.aShadow, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, model);
        vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexArena, &vertOffset);
        if(item.aIndexCount > 0) {
            vkCmdBindIndexBuffer(cb, s_indexArena, idxOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cb, item.aIndexCount, 1, 0, 0, 0);
        } else {
            vkCmdDraw(cb, item.aVertexCount, 1, 0, 0);
        }
        ++drawn;
    }
    GNg::GN_VkShadowPassEnd();
    return drawn;
}

// 在 G-Buffer pass 内执行 GBUFFER 层：Begin3DPassDeferred → 收集 → 直绑 gBufferPipeline
// 绘制（vec3 位置补法线+Z/切线+X 成 VkVertex3D）→ DeferredLighting 收尾。flush 不消费队列。
// 渲染项索引须为 G-Buffer 正面绕序（CCW，BA）；albedo/rough/metal/ao 取自材质 UBO。
uint32_t GN_VkFlushGBufferLayer(const GN3d::sRENDER_QUEUE &queue, const sMAT44 &viewProj,
                                const sVEC3 &cameraPos, const void *lightUBO,
                                uint32_t lightUBOSize) {
    if(!GN_Vk.initialized || !GN_Vk.gBufferPipeline) return 0;
    if(!ensureQueueReady()) return 0;
    if(GN_Vk.in3DPass || GN_Vk.inShadowPass) return 0;

    GN3d::sRENDER_ITEM items[GN3d::kMaxRenderItems];
    uint32_t count = 0;
    char reason[128];
    if(!GN3d::collectRenderLayer(&queue, GN3d::eLAYER_GBUFFER, viewProj, items,
                                 GN3d::kMaxRenderItems, &count, reason, sizeof(reason)))
        return 0;
    if(count == 0) return 0;

    GNg::GN_VkBegin3DPassDeferred(&viewProj, &cameraPos, lightUBO, lightUBOSize);
    if(!GN_Vk.in3DPass) return 0;

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.gBufferPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.gBufferPipelineLayout, 0, 1,
                            &GN_Vk.gBufferDescriptorSet, 0, nullptr);
    uint32_t drawn = 0;
    for(uint32_t i = 0; i < count; ++i) {
        const GN3d::sRENDER_ITEM &item = items[i];
        const float *src = (const float *)item.aVertices;
        std::vector<GNg::VkVertex3D> v3(item.aVertexCount);
        if(item.aVertexStride == 44u) {
            // 完整 VkVertex3D：直接拷贝（保留真实法线/切线/UV）。
            std::memcpy(v3.data(), item.aVertices, (size_t)item.aVertexCount * sizeof(GNg::VkVertex3D));
        } else {
            for(uint32_t v = 0; v < item.aVertexCount; ++v) {
                std::memset(&v3[v], 0, sizeof(GNg::VkVertex3D));
                v3[v].px = src[v * 3];
                v3[v].py = src[v * 3 + 1];
                v3[v].pz = src[v * 3 + 2];
                v3[v].nz = 1.0f; // 法线 +Z
                v3[v].tx = 1.0f; // 切线 +X（避免零切线 normalize NaN）
            }
        }
        const uint32_t vtxSize = item.aVertexCount * (uint32_t)sizeof(GNg::VkVertex3D);
        const uint32_t idxSize = item.aIndexCount * 4u;
        Ensure3DBufferCapacity(vtxSize, idxSize);
        void *d = nullptr;
        vkMapMemory(GN_Vk.device, GN_Vk.vertexMemory3D, GN_Vk.vtxOfs3D, vtxSize, 0, &d);
        std::memcpy(d, v3.data(), vtxSize);
        vkUnmapMemory(GN_Vk.device, GN_Vk.vertexMemory3D);

        GNg::VkModelPushConstPBR pc;
        std::memset(&pc, 0, sizeof(pc));
        std::memcpy(pc.model, item.aModelMatrix.m, 64);
        pc.albedo[0] = item.aMaterial->aUbo.aAlbedo[0];
        pc.albedo[1] = item.aMaterial->aUbo.aAlbedo[1];
        pc.albedo[2] = item.aMaterial->aUbo.aAlbedo[2];
        pc.albedo[3] = 1.0f;
        pc.pbrParams[0] = item.aMaterial->aUbo.aPbr[0];
        pc.pbrParams[1] = item.aMaterial->aUbo.aPbr[1];
        pc.pbrParams[2] = item.aMaterial->aUbo.aPbr[2];
        vkCmdPushConstants(cb, GN_Vk.gBufferPipelineLayout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(pc), &pc);
        VkDeviceSize offs[] = {GN_Vk.vtxOfs3D};
        vkCmdBindVertexBuffers(cb, 0, 1, &GN_Vk.vertexBuffer3D, offs);
        GN_Vk.vtxOfs3D += vtxSize;
        if(item.aIndexCount > 0) {
            void *id = nullptr;
            vkMapMemory(GN_Vk.device, GN_Vk.indexMemory3D, GN_Vk.idxOfs3D, idxSize, 0, &id);
            std::memcpy(id, item.aIndices, idxSize);
            vkUnmapMemory(GN_Vk.device, GN_Vk.indexMemory3D);
            vkCmdBindIndexBuffer(cb, GN_Vk.indexBuffer3D, GN_Vk.idxOfs3D, VK_INDEX_TYPE_UINT32);
            GN_Vk.idxOfs3D += idxSize;
            vkCmdDrawIndexed(cb, item.aIndexCount, 1, 0, 0, 0);
        } else {
            vkCmdDraw(cb, item.aVertexCount, 1, 0, 0);
        }
        ++drawn;
    }
    GNg::GN_VkDeferredLighting(&viewProj, &cameraPos, lightUBO, lightUBOSize);
    return drawn;
}

// ── P6 延迟/前向混排 ──────────────────────────────────────────
// mixedRenderPass：color=hdrImage（LOAD 延迟色）、depth=gDepthImage（LOAD 延迟深度），
// 单采样。前向物体以 LESS 深度测试叠在延迟结果上（更近覆盖、更远被遮）。
GN3d::sPIPELINE_DESC makeMixedPipelineDesc(const std::vector<uint32_t> &frag, bool depthWrite,
                                           VkCompareOp compare, GN3d::ePIPELINE_BLEND blend) {
    GN3d::sPIPELINE_DESC desc = makeQueuePipelineDesc(frag, depthWrite, compare, blend);
    desc.aRenderPass = s_mixedRenderPass;
    desc.aSamples = GN_Vk.msaaSamples; // 混排 MSAA（预载背景 + resolve 到 hdrImage）
    return desc;
}

bool ensureMixedReady() {
    if(s_mixedReady) return true;
    if(!ensureQueueReady()) return false;
    if(GN_Vk.hdrView == VK_NULL_HANDLE || GN_Vk.gDepthView == VK_NULL_HANDLE ||
       GN_Vk.msaaColorView == VK_NULL_HANDLE || GN_Vk.depthView == VK_NULL_HANDLE)
        return false;

    // ── 预载 pass：全屏三角形采样 hdr 色 + gDepth 深度，写入复用的主 MSAA 目标 ──
    s_preloadVertSpv = LoadSPIRVFile("assets/shaders/gn3d_mixed_preload.vert.spv");
    s_preloadFragSpv = LoadSPIRVFile("assets/shaders/gn3d_mixed_preload.frag.spv");
    if(s_preloadVertSpv.empty() || s_preloadFragSpv.empty()) return false;
    {
        VkDescriptorSetLayoutBinding bindings[2] = {};
        bindings[0].binding = 0;
        bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[0].descriptorCount = 1;
        bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        bindings[1].binding = 1;
        bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[1].descriptorCount = 1;
        bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo li{};
        li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        li.bindingCount = 2;
        li.pBindings = bindings;
        if(vkCreateDescriptorSetLayout(GN_Vk.device, &li, nullptr, &s_preloadSetLayout) != VK_SUCCESS)
            return false;
        VkPipelineLayoutCreateInfo pli{};
        pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &s_preloadSetLayout;
        if(vkCreatePipelineLayout(GN_Vk.device, &pli, nullptr, &s_preloadPipelineLayout) != VK_SUCCESS)
            return false;
    }
    {
        VkAttachmentDescription ads[2] = {};
        ads[0].format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ads[0].samples = GN_Vk.msaaSamples;
        ads[0].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ads[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ads[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ads[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ads[1].format = GN_Vk.depthFormat;
        ads[1].samples = GN_Vk.msaaSamples;
        ads[1].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ads[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ads[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ads[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference cr = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference dr = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp = {};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &cr;
        sp.pDepthStencilAttachment = &dr;
        VkSubpassDependency dep = {};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                           VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dep.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 2;
        rpi.pAttachments = ads;
        rpi.subpassCount = 1;
        rpi.pSubpasses = &sp;
        rpi.dependencyCount = 1;
        rpi.pDependencies = &dep;
        if(vkCreateRenderPass(GN_Vk.device, &rpi, nullptr, &s_preloadRenderPass) != VK_SUCCESS)
            return false;
        const VkImageView views[2] = {GN_Vk.msaaColorView, GN_Vk.depthView};
        VkFramebufferCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = s_preloadRenderPass;
        fci.attachmentCount = 2;
        fci.pAttachments = views;
        fci.width = GN_Vk.swapchainExtent.width;
        fci.height = GN_Vk.swapchainExtent.height;
        fci.layers = 1;
        if(vkCreateFramebuffer(GN_Vk.device, &fci, nullptr, &s_preloadFramebuffer) != VK_SUCCESS)
            return false;
    }
    {
        GN3d::sPIPELINE_DESC desc;
        desc.aKind = GN3d::ePIPE_GRAPHICS;
        desc.aVertSpv = s_preloadVertSpv.data();
        desc.aVertSize = s_preloadVertSpv.size() * sizeof(uint32_t);
        desc.aFragSpv = s_preloadFragSpv.data();
        desc.aFragSize = s_preloadFragSpv.size() * sizeof(uint32_t);
        desc.aVertexLayout.Clear();
        desc.aVertexLayout.aStride = 0;
        desc.aRenderPass = s_preloadRenderPass;
        desc.aSubpass = 0;
        desc.aLayout = s_preloadPipelineLayout;
        desc.aDepthTest = true;
        desc.aDepthWrite = true;
        desc.aDepthCompare = VK_COMPARE_OP_ALWAYS; // 预载覆盖写入采样深度
        desc.aDepthStencil = true;
        desc.aCullBack = false;
        desc.aFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        desc.aBlend = GN3d::eBLEND_NONE;
        desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        desc.aSamples = GN_Vk.msaaSamples;
        desc.aColorAttachmentCount = 1;
        desc.aDynamicViewport = false;
        desc.aDynamicScissor = false;
        desc.aViewport = VkViewport{0.0f, 0.0f, (float)GN_Vk.swapchainExtent.width,
                                    (float)GN_Vk.swapchainExtent.height, 0.0f, 1.0f};
        desc.aScissor = VkRect2D{{0, 0}, GN_Vk.swapchainExtent};
        desc.aCustomBlend = false;
        s_preloadPipeline = GN_Vk.aPipelineCache.GetOrCreate(desc);
        if(s_preloadPipeline == VK_NULL_HANDLE) return false;
    }
    {
        VkDescriptorSetAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = GN_Vk.descriptorPool;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &s_preloadSetLayout;
        if(vkAllocateDescriptorSets(GN_Vk.device, &ai, &s_preloadSet) != VK_SUCCESS) return false;
        VkDescriptorImageInfo hdrInfo = {};
        hdrInfo.sampler = GN_Vk.hdrSampler;
        hdrInfo.imageView = GN_Vk.hdrView;
        hdrInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo depthInfo = {};
        depthInfo.sampler = ssgiNearestSamplerForGi();
        depthInfo.imageView = GN_Vk.gDepthView;
        depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet writes[2] = {};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = s_preloadSet;
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].descriptorCount = 1;
        writes[0].pImageInfo = &hdrInfo;
        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = s_preloadSet;
        writes[1].dstBinding = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[1].descriptorCount = 1;
        writes[1].pImageInfo = &depthInfo;
        vkUpdateDescriptorSets(GN_Vk.device, 2, writes, 0, nullptr);
    }

    // ── 混排 pass：MSAA color/depth LOAD（预载背景）+ resolve 到 hdrImage ──
    VkAttachmentDescription ads[3] = {};
    ads[0].format = VK_FORMAT_R16G16B16A16_SFLOAT;
    ads[0].samples = GN_Vk.msaaSamples;
    ads[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ads[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ads[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ads[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ads[1].format = GN_Vk.depthFormat;
    ads[1].samples = GN_Vk.msaaSamples;
    ads[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ads[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    ads[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    ads[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    ads[2].format = VK_FORMAT_R16G16B16A16_SFLOAT;
    ads[2].samples = VK_SAMPLE_COUNT_1_BIT;
    ads[2].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ads[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ads[2].initialLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    ads[2].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference cr = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference dr = {1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference rr = {2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &cr;
    sp.pResolveAttachments = &rr;
    sp.pDepthStencilAttachment = &dr;
    VkSubpassDependency dep = {};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                       VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                       VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkRenderPassCreateInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 3;
    rpi.pAttachments = ads;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    rpi.dependencyCount = 1;
    rpi.pDependencies = &dep;
    if(vkCreateRenderPass(GN_Vk.device, &rpi, nullptr, &s_mixedRenderPass) != VK_SUCCESS)
        return false;

    const VkImageView views[3] = {GN_Vk.msaaColorView, GN_Vk.depthView, GN_Vk.hdrView};
    VkFramebufferCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = s_mixedRenderPass;
    fci.attachmentCount = 3;
    fci.pAttachments = views;
    fci.width = GN_Vk.swapchainExtent.width;
    fci.height = GN_Vk.swapchainExtent.height;
    fci.layers = 1;
    if(vkCreateFramebuffer(GN_Vk.device, &fci, nullptr, &s_mixedFramebuffer) != VK_SUCCESS)
        return false;

    s_rtLayerMixed.aOpaque = GN_Vk.aPipelineCache.GetOrCreate(
        makeMixedPipelineDesc(s_fragSpv, true, VK_COMPARE_OP_LESS, GN3d::eBLEND_NONE));
    s_rtLayerMixed.aOverlay = GN_Vk.aPipelineCache.GetOrCreate(
        makeMixedPipelineDesc(s_fragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_NONE));
    s_rtLayerMixed.aBlend = GN_Vk.aPipelineCache.GetOrCreate(
        makeMixedPipelineDesc(s_fragSpv, false, VK_COMPARE_OP_LESS_OR_EQUAL, GN3d::eBLEND_ALPHA));
    if(!s_rtLayerMixed.aOpaque || !s_rtLayerMixed.aOverlay || !s_rtLayerMixed.aBlend)
        return false;
    s_mixedReady = true;
    return true;
}

// 前置：G-Buffer + DeferredLighting 已完成（hdr 有延迟色、gDepth 有延迟深度）。
// 在 mixedRenderPass 内执行某前向层，深度测试 against gDepth。flush 不消费队列。
uint32_t GN_VkFlushMixedLayer(const GN3d::sRENDER_QUEUE &queue, GN3d::eRENDER_LAYER layer,
                              const sMAT44 &viewProj) {
    if(!GN_Vk.initialized) return 0;
    if(!ensureMixedReady()) return 0;
    if(GN_Vk.in3DPass || GN_Vk.inShadowPass || GN_Vk.inRenderPass) return 0;

    GN3d::sRENDER_ITEM items[GN3d::kMaxRenderItems];
    uint32_t count = 0;
    char reason[128];
    if(!GN3d::collectRenderLayer(&queue, layer, viewProj, items, GN3d::kMaxRenderItems, &count,
                                 reason, sizeof(reason)))
        return 0;
    if(count == 0) return 0;

    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, s_sceneMem, 0, 64, 0, &mapped) != VK_SUCCESS) return 0;
    std::memcpy(mapped, viewProj.m, 64);
    vkUnmapMemory(GN_Vk.device, s_sceneMem);

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];

    // 预载趟：把单采样延迟背景（hdr 色 + gDepth 深度）采样写入复用的主 MSAA 目标。
    // 1x→4x 不能 blit/copy，故用全屏三角形采样重建 MSAA 背景（含 gl_FragDepth）。
    {
        VkRenderPassBeginInfo pri{};
        pri.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        pri.renderPass = s_preloadRenderPass;
        pri.framebuffer = s_preloadFramebuffer;
        pri.renderArea = {{0, 0}, GN_Vk.swapchainExtent};
        pri.clearValueCount = 0;
        vkCmdBeginRenderPass(cb, &pri, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_preloadPipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_preloadPipelineLayout, 0, 1,
                                &s_preloadSet, 0, nullptr);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
    }

    VkRenderPassBeginInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = s_mixedRenderPass;
    rpi.framebuffer = s_mixedFramebuffer;
    rpi.renderArea = {{0, 0}, GN_Vk.swapchainExtent};
    rpi.clearValueCount = 0; // LOAD，无清除
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);

    VkDeviceSize vertCursor = 0, idxCursor = 0;
    uint32_t drawn = 0;
    for(uint32_t i = 0; i < count; ++i) {
        const GN3d::sRENDER_ITEM &item = items[i];
        const GN3d::sSHADER_PROGRAM *prog =
            item.aLayerProgram[layer] ? item.aLayerProgram[layer] : item.aMaterial->aProgram;
        (void)prog;
        VkPipeline pipeline = (layer == GN3d::eLAYER_FORWARD_ALPHA) ? s_rtLayerMixed.aBlend
                              : (layer == GN3d::eLAYER_FORWARD_OPAQUE) ? s_rtLayerMixed.aOpaque
                                                                       : s_rtLayerMixed.aOverlay;
        VkDeviceSize vertOffset = 0, idxOffset = 0;
        if(!uploadItem(item, vertOffset, idxOffset, vertCursor, idxCursor, false)) continue;
        const uint32_t slot = s_materialCursor % kMaterialSlots;
        s_materialCursor = (s_materialCursor + 1u) % kMaterialSlots;
        if(vkMapMemory(GN_Vk.device, s_materialMem[slot], 0, 256, 0, &mapped) != VK_SUCCESS)
            continue;
        std::memcpy(mapped, &item.aMaterial->aUbo, 256);
        vkUnmapMemory(GN_Vk.device, s_materialMem[slot]);
        sQUEUE_PUSH push{};
        std::memcpy(push.aModel, item.aModelMatrix.m, 64);
        const VkDescriptorSet sets[2] = {s_sceneSet, s_materialSet[slot]};
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayouts.aStatic, 0, 2,
                                sets, 0, nullptr);
        vkCmdPushConstants(cb, s_pipeLayouts.aStatic,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(push), &push);
        vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexArena, &vertOffset);
        if(item.aIndexCount > 0) {
            vkCmdBindIndexBuffer(cb, s_indexArena, idxOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cb, item.aIndexCount, 1, 0, 0, 0);
        } else {
            vkCmdDraw(cb, item.aVertexCount, 1, 0, 0);
        }
        ++drawn;
    }
    vkCmdEndRenderPass(cb);
    return drawn;
}

} // namespace GNg