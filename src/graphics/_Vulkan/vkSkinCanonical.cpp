// vkSkinCanonical.cpp — P6 蒙皮 canonical 路径：骨调色板迁到 canonical set2 binding0。
//
// 与 vkSkinSsbo.cpp（legacy：set0 binding0=场景 UBO + binding1=骨 SSBO）等价，仅描述符
// 布局改为 canonical 契约（docs/archive/plans/MULTILAYER_RENDER_PIPELINE_PLAN.md §3.4 / gn.skinned.pbr）：
//   * set 0 binding 0 = 场景 UBO（GN_Vk.uniformBuffer3D，首字段 viewProj）；
//   * set 2 binding 0 = SSBO `mat4 joints[]`（eSKIN_SSBO，capacity 4096，索引钳 4095）；
//   * set 1 空（本程序不采样材质）。
// 顶点格式 = GN3d::sSKINNED_VERTEX；蒙皮数学与 legacy 逐行一致 ⇒ 同输入逐像素一致。
// 调色板按 3 环形槽位写入；管线经 GN_Vk.aPipelineCache（renderPass3D、MSAA 与既有 3D 一致）。
#include <GN.h>
#include "GN_Vk.h"
#include "GN_3DSkin.h"
#include "vkInternal.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {

namespace {

const uint32_t SKIN_CANON_SLOTS = 3;
const VkDeviceSize SKIN_CANON_BYTES =
    (VkDeviceSize)GN3d::SKIN_SSBO_MAX_JOINTS * (VkDeviceSize)sizeof(sMAT44);

struct alignas(16) sSKIN_CANON_PUSH {
    float aModel[16];
    float aColor[4];
};

VkDescriptorSetLayout s_sceneSetLayout = VK_NULL_HANDLE; // set 0
VkDescriptorSetLayout s_emptySetLayout = VK_NULL_HANDLE; // set 1（占位）
VkDescriptorSetLayout s_boneSetLayout = VK_NULL_HANDLE;  // set 2
VkPipelineLayout s_canonPipelineLayout = VK_NULL_HANDLE;
VkPipeline s_canonPipeline = VK_NULL_HANDLE;
std::vector<uint32_t> s_canonVertSpv;
std::vector<uint32_t> s_canonFragSpv;

VkBuffer s_boneBuffers[SKIN_CANON_SLOTS] = {};
VkDeviceMemory s_boneMemories[SKIN_CANON_SLOTS] = {};
void *s_boneMapped[SKIN_CANON_SLOTS] = {};
VkDescriptorSet s_sceneSet = VK_NULL_HANDLE;
VkDescriptorSet s_boneSets[SKIN_CANON_SLOTS] = {};
uint32_t s_canonSlotCursor = 0;

GN3d::sPIPELINE_DESC makeSkinCanonicalPipelineDesc() {
    GN3d::sVERTEX_LAYOUT layout;
    layout.Add(0, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aPosition), VK_FORMAT_R32G32B32_SFLOAT);
    layout.Add(1, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aNormal), VK_FORMAT_R32G32B32_SFLOAT);
    layout.Add(2, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aUv), VK_FORMAT_R32G32_SFLOAT);
    layout.Add(3, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aTangent), VK_FORMAT_R32G32B32_SFLOAT);
    layout.Add(4, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aJoints), VK_FORMAT_R16G16B16A16_UINT);
    layout.Add(5, (uint32_t)offsetof(GN3d::sSKINNED_VERTEX, aWeights), VK_FORMAT_R32G32B32A32_SFLOAT);
    layout.aStride = (uint32_t)sizeof(GN3d::sSKINNED_VERTEX);

    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = s_canonVertSpv.data();
    desc.aVertSize = s_canonVertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = s_canonFragSpv.data();
    desc.aFragSize = s_canonFragSpv.size() * sizeof(uint32_t);
    desc.aVertexLayout = layout;
    desc.aRenderPass = GN_Vk.renderPass3D;
    desc.aSubpass = 0;
    desc.aLayout = s_canonPipelineLayout;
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

bool createSkinCanonicalLayouts() {
    // set 0 binding 0：场景 UBO（vertex）。
    VkDescriptorSetLayoutBinding sceneBinding = {};
    sceneBinding.binding = 0;
    sceneBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sceneBinding.descriptorCount = 1;
    sceneBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo sceneInfo{};
    sceneInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sceneInfo.bindingCount = 1;
    sceneInfo.pBindings = &sceneBinding;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &sceneInfo, nullptr, &s_sceneSetLayout) !=
       VK_SUCCESS) {
        s_sceneSetLayout = VK_NULL_HANDLE;
        return false;
    }
    // set 1：空占位（canonical 三集布局，本程序不采样材质）。
    VkDescriptorSetLayoutCreateInfo emptyInfo{};
    emptyInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    emptyInfo.bindingCount = 0;
    emptyInfo.pBindings = nullptr;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &emptyInfo, nullptr, &s_emptySetLayout) !=
       VK_SUCCESS) {
        s_emptySetLayout = VK_NULL_HANDLE;
        return false;
    }
    // set 2 binding 0：骨 SSBO（vertex）。
    VkDescriptorSetLayoutBinding boneBinding = {};
    boneBinding.binding = 0;
    boneBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneBinding.descriptorCount = 1;
    boneBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo boneInfo{};
    boneInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    boneInfo.bindingCount = 1;
    boneInfo.pBindings = &boneBinding;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &boneInfo, nullptr, &s_boneSetLayout) !=
       VK_SUCCESS) {
        s_boneSetLayout = VK_NULL_HANDLE;
        return false;
    }

    VkPushConstantRange pushRange = {};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(sSKIN_CANON_PUSH);
    VkDescriptorSetLayout setLayouts[3] = {s_sceneSetLayout, s_emptySetLayout, s_boneSetLayout};
    VkPipelineLayoutCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineInfo.setLayoutCount = 3;
    pipelineInfo.pSetLayouts = setLayouts;
    pipelineInfo.pushConstantRangeCount = 1;
    pipelineInfo.pPushConstantRanges = &pushRange;
    if(vkCreatePipelineLayout(GN_Vk.device, &pipelineInfo, nullptr, &s_canonPipelineLayout) !=
       VK_SUCCESS) {
        s_canonPipelineLayout = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool createSkinCanonicalSceneSet() {
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = GN_Vk.descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &s_sceneSetLayout;
    if(vkAllocateDescriptorSets(GN_Vk.device, &allocInfo, &s_sceneSet) != VK_SUCCESS) {
        s_sceneSet = VK_NULL_HANDLE;
        return false;
    }
    VkDescriptorBufferInfo sceneInfo = {};
    sceneInfo.buffer = GN_Vk.uniformBuffer3D;
    sceneInfo.offset = 0;
    sceneInfo.range = sizeof(VkSceneUBO);
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = s_sceneSet;
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.descriptorCount = 1;
    write.pBufferInfo = &sceneInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &write, 0, nullptr);
    return true;
}

bool createSkinCanonicalBoneSlot(uint32_t slot) {
    CreateBuf(SKIN_CANON_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_boneBuffers[slot], s_boneMemories[slot]);
    if(s_boneBuffers[slot] == VK_NULL_HANDLE || s_boneMemories[slot] == VK_NULL_HANDLE) return false;
    if(vkMapMemory(GN_Vk.device, s_boneMemories[slot], 0, VK_WHOLE_SIZE, 0, &s_boneMapped[slot]) !=
       VK_SUCCESS) {
        s_boneMapped[slot] = 0;
        return false;
    }
    memset(s_boneMapped[slot], 0, (size_t)SKIN_CANON_BYTES);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = GN_Vk.descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &s_boneSetLayout;
    if(vkAllocateDescriptorSets(GN_Vk.device, &allocInfo, &s_boneSets[slot]) != VK_SUCCESS) {
        s_boneSets[slot] = VK_NULL_HANDLE;
        return false;
    }
    VkDescriptorBufferInfo boneInfo = {};
    boneInfo.buffer = s_boneBuffers[slot];
    boneInfo.offset = 0;
    boneInfo.range = VK_WHOLE_SIZE;
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = s_boneSets[slot];
    write.dstBinding = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.descriptorCount = 1;
    write.pBufferInfo = &boneInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &write, 0, nullptr);
    return true;
}

} // namespace

bool init3DSkinnedCanonical() {
    if(s_canonPipeline != VK_NULL_HANDLE) return true;
    if(!GN_Vk.device || !GN_Vk.renderPass3D || !GN_Vk.descriptorPool) return false;

    s_canonVertSpv = LoadSPIRVFile("assets/shaders/gn3d_skinned_canonical.vert.spv");
    s_canonFragSpv = LoadSPIRVFile("assets/shaders/gn3d_skinned_ssbo.frag.spv");
    if(s_canonVertSpv.empty() || s_canonFragSpv.empty()) {
        fprintf(stderr, "[GN_Vk] canonical 蒙皮着色器加载失败\n");
        return false;
    }
    if(!createSkinCanonicalLayouts()) {
        destroySkinnedCanonical();
        return false;
    }
    if(!createSkinCanonicalSceneSet()) {
        destroySkinnedCanonical();
        return false;
    }
    for(uint32_t slot = 0; slot < SKIN_CANON_SLOTS; ++slot) {
        if(!createSkinCanonicalBoneSlot(slot)) {
            destroySkinnedCanonical();
            return false;
        }
    }
    if(!recreateSkinnedCanonicalPipeline()) {
        destroySkinnedCanonical();
        return false;
    }
    return true;
}

void destroySkinnedCanonical() {
    if(GN_Vk.device) {
        if(s_sceneSet != VK_NULL_HANDLE && GN_Vk.descriptorPool)
            vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_sceneSet);
        s_sceneSet = VK_NULL_HANDLE;
        for(uint32_t slot = 0; slot < SKIN_CANON_SLOTS; ++slot) {
            if(s_boneSets[slot] != VK_NULL_HANDLE && GN_Vk.descriptorPool)
                vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_boneSets[slot]);
            s_boneSets[slot] = VK_NULL_HANDLE;
            if(s_boneBuffers[slot] != VK_NULL_HANDLE)
                vkDestroyBuffer(GN_Vk.device, s_boneBuffers[slot], nullptr);
            if(s_boneMemories[slot] != VK_NULL_HANDLE)
                vkFreeMemory(GN_Vk.device, s_boneMemories[slot], nullptr);
            s_boneBuffers[slot] = VK_NULL_HANDLE;
            s_boneMemories[slot] = VK_NULL_HANDLE;
            s_boneMapped[slot] = 0;
        }
        if(s_canonPipelineLayout != VK_NULL_HANDLE)
            vkDestroyPipelineLayout(GN_Vk.device, s_canonPipelineLayout, nullptr);
        if(s_sceneSetLayout != VK_NULL_HANDLE)
            vkDestroyDescriptorSetLayout(GN_Vk.device, s_sceneSetLayout, nullptr);
        if(s_emptySetLayout != VK_NULL_HANDLE)
            vkDestroyDescriptorSetLayout(GN_Vk.device, s_emptySetLayout, nullptr);
        if(s_boneSetLayout != VK_NULL_HANDLE)
            vkDestroyDescriptorSetLayout(GN_Vk.device, s_boneSetLayout, nullptr);
    }
    s_canonPipelineLayout = VK_NULL_HANDLE;
    s_sceneSetLayout = VK_NULL_HANDLE;
    s_emptySetLayout = VK_NULL_HANDLE;
    s_boneSetLayout = VK_NULL_HANDLE;
    s_canonPipeline = VK_NULL_HANDLE; // 管线归 aPipelineCache 所有
    s_canonVertSpv.clear();
    s_canonFragSpv.clear();
    s_canonSlotCursor = 0;
}

bool recreateSkinnedCanonicalPipeline() {
    if(s_canonPipelineLayout == VK_NULL_HANDLE || GN_Vk.renderPass3D == VK_NULL_HANDLE) return false;
    if(s_canonVertSpv.empty())
        s_canonVertSpv = LoadSPIRVFile("assets/shaders/gn3d_skinned_canonical.vert.spv");
    if(s_canonFragSpv.empty())
        s_canonFragSpv = LoadSPIRVFile("assets/shaders/gn3d_skinned_ssbo.frag.spv");
    if(s_canonVertSpv.empty() || s_canonFragSpv.empty()) return false;
    GN3d::sPIPELINE_DESC desc = makeSkinCanonicalPipelineDesc();
    VkPipeline pipeline = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(pipeline == VK_NULL_HANDLE) {
        fprintf(stderr, "[GN_Vk] canonical 蒙皮管线重建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
        return false;
    }
    s_canonPipeline = pipeline;
    return true;
}

bool GN_VkDraw3DSkinnedCanonical(const void *vertices, uint32_t vertexCount,
                                 const uint32_t *indices, uint32_t indexCount,
                                 const sMAT44 *palette, uint32_t paletteCount,
                                 const sMAT44 *modelMatrix, float r, float g, float b) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(vertices == nullptr || vertexCount == 0 || palette == nullptr || modelMatrix == nullptr)
        return false;
    if(paletteCount == 0 || paletteCount > GN3d::SKIN_SSBO_MAX_JOINTS) return false;
    if(!init3DSkinnedCanonical()) return false;

    const uint32_t slot = (GN_Vk.currentFrame + s_canonSlotCursor++) % SKIN_CANON_SLOTS;
    if(s_boneMapped[slot] == 0 || s_boneSets[slot] == VK_NULL_HANDLE) return false;
    memcpy(s_boneMapped[slot], palette, (size_t)paletteCount * sizeof(sMAT44));

    const uint32_t vtxSize = vertexCount * (uint32_t)sizeof(GN3d::sSKINNED_VERTEX);
    const uint32_t idxSize =
        (indices && indexCount > 0) ? indexCount * (uint32_t)sizeof(uint32_t) : 0;
    Ensure3DBufferCapacity(vtxSize, idxSize);

    VkCommandBuffer commandBuffer = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    void *mapped = nullptr;
    if(vkMapMemory(GN_Vk.device, GN_Vk.vertexMemory3D, GN_Vk.vtxOfs3D, vtxSize, 0, &mapped) !=
           VK_SUCCESS ||
       mapped == nullptr)
        return false;
    memcpy(mapped, vertices, vtxSize);
    vkUnmapMemory(GN_Vk.device, GN_Vk.vertexMemory3D);

    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s_canonPipeline);
    // canonical：set 0 = 场景 UBO，set 2 = 骨 SSBO（set 1 空，不绑）。
    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s_canonPipelineLayout, 0,
                            1, &s_sceneSet, 0, nullptr);
    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, s_canonPipelineLayout, 2,
                            1, &s_boneSets[slot], 0, nullptr);

    sSKIN_CANON_PUSH pushConst;
    memcpy(pushConst.aModel, modelMatrix->m, sizeof(pushConst.aModel));
    pushConst.aColor[0] = r;
    pushConst.aColor[1] = g;
    pushConst.aColor[2] = b;
    pushConst.aColor[3] = 1.0f;
    vkCmdPushConstants(commandBuffer, s_canonPipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                       sizeof(pushConst), &pushConst);

    VkDeviceSize vertexOffset = GN_Vk.vtxOfs3D;
    vkCmdBindVertexBuffers(commandBuffer, 0, 1, &GN_Vk.vertexBuffer3D, &vertexOffset);
    GN_Vk.vtxOfs3D += vtxSize;

    if(idxSize > 0) {
        void *indexMapped = nullptr;
        if(vkMapMemory(GN_Vk.device, GN_Vk.indexMemory3D, GN_Vk.idxOfs3D, idxSize, 0, &indexMapped) !=
               VK_SUCCESS ||
           indexMapped == nullptr)
            return false;
        memcpy(indexMapped, indices, idxSize);
        vkUnmapMemory(GN_Vk.device, GN_Vk.indexMemory3D);
        vkCmdBindIndexBuffer(commandBuffer, GN_Vk.indexBuffer3D, GN_Vk.idxOfs3D, VK_INDEX_TYPE_UINT32);
        GN_Vk.idxOfs3D += idxSize;
        vkCmdDrawIndexed(commandBuffer, indexCount, 1, 0, 0, 0);
    } else {
        vkCmdDraw(commandBuffer, vertexCount, 1, 0, 0);
    }
    return true;
}

} // namespace GNg