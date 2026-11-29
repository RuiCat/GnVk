// vkLayerDraw.cpp — 多层管线 canonical 路径最小绘制闭环（P3）。
//
// 契约：
//   * 只在 3D pass 内可用；未初始化/pass 外/创建失败返回 false。
//   * set0 binding0 = 场景 UBO（mat4 viewProj）；set1 binding0 = 材质 UBO（256 B）。
//     canonical 其余槽位本程序不静态使用，不写描述符（Vulkan 允许未用槽未写）。
//   * push constant：mat4 model(64) + vec4 override(16)，落在 canonical 128 B 范围内。
//   * 材质 UBO 用环形槽（kMaterialSlots 份缓冲/集）：同一命令缓冲里连续多 draw 各写各的
//     槽，避免后一 draw 覆盖前一 draw 仍在读的 UBO（§3.4.3 的双缓冲/帧边界更新原则）。
//   * 管线经 GN_Vk.aPipelineCache（renderPass3D，MSAA 与既有 3D 一致）；双面。
//   * 两个程序 gn.layer（输出 albedo）/ gn.layer.alt（固定品红）共用顶点着色器与布局。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkLayerDraw.h"
#include "vkBindingLayoutGpu.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

struct alignas(16) sLAYER_PUSH {
    float aModel[16];
    float aOverride[4];
};

const uint32_t kMaterialSlots = 8;

GN3d::sVK_BINDING_LAYOUTS s_layouts;
GN3d::sVK_BINDING_PIPELINE_LAYOUTS s_pipeLayouts;
VkPipeline s_layerPipeline = VK_NULL_HANDLE;
VkPipeline s_layerAltPipeline = VK_NULL_HANDLE;
std::vector<uint32_t> s_vertSpv, s_fragSpv, s_altFragSpv;

VkBuffer s_sceneUBO = VK_NULL_HANDLE;
VkDeviceMemory s_sceneMem = VK_NULL_HANDLE;
VkBuffer s_materialUBO[kMaterialSlots] = {};
VkDeviceMemory s_materialMem[kMaterialSlots] = {};
VkBuffer s_vertexBuffer = VK_NULL_HANDLE, s_indexBuffer = VK_NULL_HANDLE;
VkDeviceMemory s_vertexMem = VK_NULL_HANDLE, s_indexMem = VK_NULL_HANDLE;
VkDescriptorSet s_sceneSet = VK_NULL_HANDLE;
VkDescriptorSet s_materialSet[kMaterialSlots] = {};
uint32_t s_materialCursor = 0;
bool s_ready = false;

GN3d::sPIPELINE_DESC makeLayerPipelineDesc(const std::vector<uint32_t> &frag) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = s_vertSpv.data();
    desc.aVertSize = s_vertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = frag.data();
    desc.aFragSize = frag.size() * sizeof(uint32_t);
    desc.aVertexLayout.Clear();
    desc.aVertexLayout.Add(0, 0, VK_FORMAT_R32G32B32_SFLOAT); // location0 = pos vec3
    desc.aVertexLayout.aStride = 12;
    desc.aRenderPass = GN_Vk.renderPass3D;
    desc.aSubpass = 0;
    desc.aLayout = s_pipeLayouts.aStatic;
    desc.aDepthTest = true;
    desc.aDepthWrite = true;
    desc.aDepthCompare = VK_COMPARE_OP_LESS;
    desc.aDepthStencil = true;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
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
    return desc;
}

bool createLayerBuffers() {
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
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    CreateBuf(sizeof(verts), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_vertexBuffer, s_vertexMem);
    CreateBuf(sizeof(indices), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_indexBuffer, s_indexMem);
    if(!s_vertexBuffer || !s_indexBuffer) return false;
    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, s_vertexMem, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS) {
        std::memcpy(mapped, verts, sizeof(verts));
        vkUnmapMemory(GN_Vk.device, s_vertexMem);
    }
    if(vkMapMemory(GN_Vk.device, s_indexMem, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS) {
        std::memcpy(mapped, indices, sizeof(indices));
        vkUnmapMemory(GN_Vk.device, s_indexMem);
    }
    return true;
}

bool createLayerSets() {
    // 1 个场景集 + kMaterialSlots 个材质集（每个指向各自的环形槽缓冲）。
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
    sceneInfo.offset = 0;
    sceneInfo.range = 64;
    VkWriteDescriptorSet sceneWrite{};
    sceneWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sceneWrite.dstSet = s_sceneSet;
    sceneWrite.dstBinding = 0;
    sceneWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sceneWrite.descriptorCount = 1;
    sceneWrite.pBufferInfo = &sceneInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &sceneWrite, 0, nullptr);

    for(uint32_t i = 0; i < kMaterialSlots; ++i) {
        VkDescriptorBufferInfo matInfo{};
        matInfo.buffer = s_materialUBO[i];
        matInfo.offset = 0;
        matInfo.range = 256;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = s_materialSet[i];
        write.dstBinding = 0;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo = &matInfo;
        vkUpdateDescriptorSets(GN_Vk.device, 1, &write, 0, nullptr);
    }
    return true;
}

bool ensureLayerReady() {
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
        std::fprintf(stderr, "[GN_Vk] 多层 canonical 着色器加载失败\n");
        GN_VkLayerDrawShutdown();
        return false;
    }
    s_layerPipeline = GN_Vk.aPipelineCache.GetOrCreate(makeLayerPipelineDesc(s_fragSpv));
    s_layerAltPipeline = GN_Vk.aPipelineCache.GetOrCreate(makeLayerPipelineDesc(s_altFragSpv));
    if(!s_layerPipeline || !s_layerAltPipeline) {
        std::fprintf(stderr, "[GN_Vk] 多层 canonical 管线创建失败: %s\n",
                     GN_Vk.aPipelineCache.GetLastError());
        GN_VkLayerDrawShutdown();
        return false;
    }
    if(!createLayerBuffers() || !createLayerSets()) {
        GN_VkLayerDrawShutdown();
        return false;
    }
    s_ready = true;
    return true;
}

void destroyLayerBuffer(VkBuffer &buf, VkDeviceMemory &mem) {
    if(GN_Vk.device) {
        if(buf != VK_NULL_HANDLE) vkDestroyBuffer(GN_Vk.device, buf, nullptr);
        if(mem != VK_NULL_HANDLE) vkFreeMemory(GN_Vk.device, mem, nullptr);
    }
    buf = VK_NULL_HANDLE;
    mem = VK_NULL_HANDLE;
}

} // namespace

void GN_VkLayerDrawShutdown() {
    if(GN_Vk.device && GN_Vk.descriptorPool) {
        if(s_sceneSet != VK_NULL_HANDLE)
            vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_sceneSet);
        for(uint32_t i = 0; i < kMaterialSlots; ++i) {
            if(s_materialSet[i] != VK_NULL_HANDLE)
                vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_materialSet[i]);
            s_materialSet[i] = VK_NULL_HANDLE;
        }
    }
    s_sceneSet = VK_NULL_HANDLE;
    destroyLayerBuffer(s_sceneUBO, s_sceneMem);
    for(uint32_t i = 0; i < kMaterialSlots; ++i) destroyLayerBuffer(s_materialUBO[i], s_materialMem[i]);
    destroyLayerBuffer(s_vertexBuffer, s_vertexMem);
    destroyLayerBuffer(s_indexBuffer, s_indexMem);
    if(GN_Vk.device) {
        GN3d::DestroyCanonicalPipelineLayouts(GN_Vk.device, s_pipeLayouts);
        GN3d::DestroyCanonicalBindingLayouts(GN_Vk.device, s_layouts);
    }
    s_layerPipeline = VK_NULL_HANDLE; // 归 aPipelineCache
    s_layerAltPipeline = VK_NULL_HANDLE;
    s_vertSpv.clear();
    s_fragSpv.clear();
    s_altFragSpv.clear();
    s_materialCursor = 0;
    s_ready = false;
}

bool GN_VkLayerDrawQuad(const sMAT44 &viewProj, const sMAT44 &model, const float albedo[4],
                        bool altProgram) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(!ensureLayerReady()) return false;

    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, s_sceneMem, 0, 64, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, viewProj.m, 64);
    vkUnmapMemory(GN_Vk.device, s_sceneMem);

    // 取下一个环形槽写 albedo：连续多 draw 互不覆盖。
    const uint32_t slot = s_materialCursor % kMaterialSlots;
    s_materialCursor = (s_materialCursor + 1u) % kMaterialSlots;
    if(vkMapMemory(GN_Vk.device, s_materialMem[slot], 0, 256, 0, &mapped) != VK_SUCCESS)
        return false;
    std::memset(mapped, 0, 256);
    std::memcpy(mapped, albedo, 16);
    vkUnmapMemory(GN_Vk.device, s_materialMem[slot]);

    sLAYER_PUSH push{};
    std::memcpy(push.aModel, model.m, 64);

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    const VkPipeline pipeline = altProgram ? s_layerAltPipeline : s_layerPipeline;
    const VkDescriptorSet sets[2] = {s_sceneSet, s_materialSet[slot]};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayouts.aStatic, 0, 2, sets,
                            0, nullptr);
    vkCmdPushConstants(cb, s_pipeLayouts.aStatic,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push),
                       &push);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexBuffer, &offset);
    vkCmdBindIndexBuffer(cb, s_indexBuffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cb, 6, 1, 0, 0, 0);
    return true;
}

} // namespace GNg