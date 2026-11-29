// vkLayerPbr.cpp — canonical 纹理 PBR 绘制闭环（Phase A1：直光 + albedo/normal 纹理）。
//
// 契约：
//   * 只在 3D pass 内可用；未初始化/pass 外/参数非法/创建失败返回 false。
//   * set0 binding0 = SceneUBO（VkSceneUBO：viewProj+cameraPos+ambientLight，96 B）；
//     set0 binding2 = LightUBO（sLIGHT_UBO，1104 B）。
//   * set1 binding0 = MaterialUBO（256 B）；binding1 = albedo 纹理；binding2 = normal 纹理。
//   * push constant mat4 model(64)。顶点 = VkVertex3D（stride 44）。
//   * 管线经 GN_Vk.aPipelineCache（renderPass3D，MSAA 与既有 3D 一致）；双面。
//   * v1 单材质槽（每帧单 draw 验收）；多 draw 同帧的环形槽留 Phase B 接引擎时补。
#include <GN.h>
#include "GN_Vk.h"
#include "GN_3Dlight.h"
#include "giParams.h"
#include "vkInternal.h"
#include "vkLayerPbr.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

struct alignas(16) sPBR_PUSH {
    float aModel[16];
};

VkDescriptorSetLayout s_sceneSetLayout = VK_NULL_HANDLE; // set0
VkDescriptorSetLayout s_materialSetLayout = VK_NULL_HANDLE; // set1
VkPipelineLayout s_pbrPipelineLayout = VK_NULL_HANDLE;
VkPipeline s_pbrPipeline = VK_NULL_HANDLE;
std::vector<uint32_t> s_vertSpv, s_fragSpv;

VkBuffer s_sceneUBO = VK_NULL_HANDLE, s_lightUBO = VK_NULL_HANDLE, s_materialUBO = VK_NULL_HANDLE;
VkDeviceMemory s_sceneMem = VK_NULL_HANDLE, s_lightMem = VK_NULL_HANDLE, s_materialMem = VK_NULL_HANDLE;
VkBuffer s_vertexBuffer = VK_NULL_HANDLE, s_indexBuffer = VK_NULL_HANDLE;
VkDeviceMemory s_vertexMem = VK_NULL_HANDLE, s_indexMem = VK_NULL_HANDLE;
VkDescriptorSet s_sceneSet = VK_NULL_HANDLE, s_materialSet = VK_NULL_HANDLE;
bool s_ready = false;

const VkDeviceSize kVertexBytes = sizeof(VkVertex3D) * 4096u;
const VkDeviceSize kIndexBytes = 4u * 16384u;

GN3d::sPIPELINE_DESC makePbrPipelineDesc() {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = s_vertSpv.data();
    desc.aVertSize = s_vertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = s_fragSpv.data();
    desc.aFragSize = s_fragSpv.size() * sizeof(uint32_t);
    desc.aVertexLayout.Clear();
    desc.aVertexLayout.Add(0, 0, VK_FORMAT_R32G32B32_SFLOAT);  // pos
    desc.aVertexLayout.Add(1, 12, VK_FORMAT_R32G32B32_SFLOAT); // normal
    desc.aVertexLayout.Add(2, 24, VK_FORMAT_R32G32B32_SFLOAT); // tangent
    desc.aVertexLayout.Add(3, 36, VK_FORMAT_R32G32_SFLOAT);    // uv
    desc.aVertexLayout.aStride = 44;
    desc.aRenderPass = GN_Vk.renderPass3D;
    desc.aSubpass = 0;
    desc.aLayout = s_pbrPipelineLayout;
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

bool createPbrLayouts() {
    // set0：binding0 SceneUBO + binding2 LightUBO + binding5 skybox + binding7 GIUBO
    //       + binding8 预滤波 cubemap + binding9 BRDF LUT。
    VkDescriptorSetLayoutBinding sb[11] = {};
    sb[0].binding = 0;
    sb[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sb[0].descriptorCount = 1;
    sb[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[1].binding = 2;
    sb[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sb[1].descriptorCount = 1;
    sb[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[2].binding = 5;
    sb[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[2].descriptorCount = 1;
    sb[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[3].binding = 7;
    sb[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sb[3].descriptorCount = 1;
    sb[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[4].binding = 8;
    sb[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[4].descriptorCount = 1;
    sb[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[5].binding = 9;
    sb[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[5].descriptorCount = 1;
    sb[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[6].binding = 4; // CSM 阴影 2D 数组
    sb[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[6].descriptorCount = 1;
    sb[6].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[7].binding = 6; // 天气雾 UBO
    sb[7].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sb[7].descriptorCount = 1;
    sb[7].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[8].binding = 12; // cube 阴影数组
    sb[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[8].descriptorCount = 1;
    sb[8].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[9].binding = 10; // 透射率 LUT
    sb[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[9].descriptorCount = 1;
    sb[9].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    sb[10].binding = 11; // sky-view LUT（预留）
    sb[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sb[10].descriptorCount = 1;
    sb[10].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo si{};
    si.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    si.bindingCount = 11;
    si.pBindings = sb;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &si, nullptr, &s_sceneSetLayout) != VK_SUCCESS)
        return false;
    // set1：binding0 MaterialUBO + binding1 albedo + binding2 normal（fragment）。
    VkDescriptorSetLayoutBinding mb[3] = {};
    mb[0].binding = 0;
    mb[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    mb[0].descriptorCount = 1;
    mb[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    mb[1].binding = 1;
    mb[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    mb[1].descriptorCount = 1;
    mb[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    mb[2].binding = 2;
    mb[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    mb[2].descriptorCount = 1;
    mb[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo mi{};
    mi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    mi.bindingCount = 3;
    mi.pBindings = mb;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &mi, nullptr, &s_materialSetLayout) != VK_SUCCESS)
        return false;

    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    push.offset = 0;
    push.size = sizeof(sPBR_PUSH);
    VkDescriptorSetLayout setLayouts[2] = {s_sceneSetLayout, s_materialSetLayout};
    VkPipelineLayoutCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pi.setLayoutCount = 2;
    pi.pSetLayouts = setLayouts;
    pi.pushConstantRangeCount = 1;
    pi.pPushConstantRanges = &push;
    if(vkCreatePipelineLayout(GN_Vk.device, &pi, nullptr, &s_pbrPipelineLayout) != VK_SUCCESS)
        return false;
    return true;
}

bool createPbrBuffers() {
    CreateBuf(sizeof(VkSceneUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_sceneUBO, s_sceneMem);
    CreateBuf(sizeof(GN3d::sLIGHT_UBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_lightUBO, s_lightMem);
    CreateBuf(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_materialUBO, s_materialMem);
    CreateBuf(kVertexBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_vertexBuffer, s_vertexMem);
    CreateBuf(kIndexBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_indexBuffer, s_indexMem);
    return s_sceneUBO && s_lightUBO && s_materialUBO && s_vertexBuffer && s_indexBuffer;
}

bool createPbrSets() {
    VkDescriptorSetLayout setLayouts[2] = {s_sceneSetLayout, s_materialSetLayout};
    VkDescriptorSet sets[2] = {};
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = GN_Vk.descriptorPool;
    alloc.descriptorSetCount = 2;
    alloc.pSetLayouts = setLayouts;
    if(vkAllocateDescriptorSets(GN_Vk.device, &alloc, sets) != VK_SUCCESS) return false;
    s_sceneSet = sets[0];
    s_materialSet = sets[1];

    VkDescriptorBufferInfo sceneInfo{};
    sceneInfo.buffer = s_sceneUBO;
    sceneInfo.range = sizeof(VkSceneUBO);
    VkDescriptorBufferInfo lightInfo{};
    lightInfo.buffer = s_lightUBO;
    lightInfo.range = sizeof(GN3d::sLIGHT_UBO);
    VkDescriptorImageInfo skyInfo{};
    skyInfo.sampler = GN_Vk.skyboxSampler;
    skyInfo.imageView = GN_Vk.skyboxView;
    skyInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorBufferInfo giInfo{};
    giInfo.buffer = GN_Vk.giUBOBuffer;
    giInfo.range = sizeof(GN3d::sGI_UBO);
    VkDescriptorImageInfo envInfo{};
    envInfo.sampler = GN_Vk.envPrefilteredSampler;
    envInfo.imageView = GN_Vk.envPrefilteredView;
    envInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo brdfInfo{};
    brdfInfo.sampler = GN_Vk.brdfLutSampler;
    brdfInfo.imageView = GN_Vk.brdfLutView;
    brdfInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo shadowInfo{};
    shadowInfo.sampler = GN_Vk.shadowSampler;
    shadowInfo.imageView = GN_Vk.shadowView;
    shadowInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkDescriptorBufferInfo fogInfo{};
    fogInfo.buffer = atmosphereFogBuffer();
    fogInfo.range = atmosphereFogRange();
    VkDescriptorImageInfo cubeShadowInfo{};
    cubeShadowInfo.sampler = GN_Vk.cubeShadowSampler;
    cubeShadowInfo.imageView = GN_Vk.cubeShadowView;
    cubeShadowInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkImageView transView = VK_NULL_HANDLE, skyView = VK_NULL_HANDLE;
    VkSampler transSampler = VK_NULL_HANDLE, skySampler = VK_NULL_HANDLE;
    GN_VkGetAtmosphereLutViews(&transView, &skyView, &transSampler, &skySampler);
    VkDescriptorImageInfo transInfo{};
    transInfo.sampler = transSampler;
    transInfo.imageView = transView;
    transInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo skyViewInfo{};
    skyViewInfo.sampler = skySampler;
    skyViewInfo.imageView = skyView;
    skyViewInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet sw[11] = {};
    sw[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[0].dstSet = s_sceneSet;
    sw[0].dstBinding = 0;
    sw[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sw[0].descriptorCount = 1;
    sw[0].pBufferInfo = &sceneInfo;
    sw[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[1].dstSet = s_sceneSet;
    sw[1].dstBinding = 2;
    sw[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sw[1].descriptorCount = 1;
    sw[1].pBufferInfo = &lightInfo;
    sw[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[2].dstSet = s_sceneSet;
    sw[2].dstBinding = 5;
    sw[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[2].descriptorCount = 1;
    sw[2].pImageInfo = &skyInfo;
    sw[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[3].dstSet = s_sceneSet;
    sw[3].dstBinding = 7;
    sw[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sw[3].descriptorCount = 1;
    sw[3].pBufferInfo = &giInfo;
    sw[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[4].dstSet = s_sceneSet;
    sw[4].dstBinding = 8;
    sw[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[4].descriptorCount = 1;
    sw[4].pImageInfo = &envInfo;
    sw[5].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[5].dstSet = s_sceneSet;
    sw[5].dstBinding = 9;
    sw[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[5].descriptorCount = 1;
    sw[5].pImageInfo = &brdfInfo;
    sw[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[6].dstSet = s_sceneSet;
    sw[6].dstBinding = 4;
    sw[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[6].descriptorCount = 1;
    sw[6].pImageInfo = &shadowInfo;
    sw[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[7].dstSet = s_sceneSet;
    sw[7].dstBinding = 6;
    sw[7].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sw[7].descriptorCount = 1;
    sw[7].pBufferInfo = &fogInfo;
    sw[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[8].dstSet = s_sceneSet;
    sw[8].dstBinding = 12;
    sw[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[8].descriptorCount = 1;
    sw[8].pImageInfo = &cubeShadowInfo;
    sw[9].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[9].dstSet = s_sceneSet;
    sw[9].dstBinding = 10;
    sw[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[9].descriptorCount = 1;
    sw[9].pImageInfo = &transInfo;
    sw[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    sw[10].dstSet = s_sceneSet;
    sw[10].dstBinding = 11;
    sw[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sw[10].descriptorCount = 1;
    sw[10].pImageInfo = &skyViewInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 11, sw, 0, nullptr);

    VkDescriptorBufferInfo matInfo{};
    matInfo.buffer = s_materialUBO;
    matInfo.range = 256;
    VkWriteDescriptorSet mw{};
    mw.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    mw.dstSet = s_materialSet;
    mw.dstBinding = 0;
    mw.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    mw.descriptorCount = 1;
    mw.pBufferInfo = &matInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &mw, 0, nullptr);
    return true;
}

bool ensurePbrReady() {
    if(s_ready) return true;
    if(!GN_Vk.initialized || !GN_Vk.renderPass3D || !GN_Vk.descriptorPool) return false;
    // split-sum IBL 需预滤波 cubemap + BRDF LUT；未烘焙时先 rebake（与引擎 GI 路径一致）。
    if(GN_Vk.envPrefilteredView == VK_NULL_HANDLE || GN_Vk.brdfLutView == VK_NULL_HANDLE)
        GN_VkRebakeEnvironment();
    if(!createPbrLayouts()) { GN_VkLayerPbrShutdown(); return false; }
    s_vertSpv = LoadSPIRVFile("assets/shaders/gn3d_pbr_canonical.vert.spv");
    s_fragSpv = LoadSPIRVFile("assets/shaders/gn3d_pbr_canonical.frag.spv");
    if(s_vertSpv.empty() || s_fragSpv.empty()) { GN_VkLayerPbrShutdown(); return false; }
    s_pbrPipeline = GN_Vk.aPipelineCache.GetOrCreate(makePbrPipelineDesc());
    if(!s_pbrPipeline) { GN_VkLayerPbrShutdown(); return false; }
    if(!createPbrBuffers() || !createPbrSets()) { GN_VkLayerPbrShutdown(); return false; }
    s_ready = true;
    return true;
}

void destroyPbrBuffer(VkBuffer &buf, VkDeviceMemory &mem) {
    if(GN_Vk.device) {
        if(buf) vkDestroyBuffer(GN_Vk.device, buf, nullptr);
        if(mem) vkFreeMemory(GN_Vk.device, mem, nullptr);
    }
    buf = VK_NULL_HANDLE;
    mem = VK_NULL_HANDLE;
}

} // namespace

void GN_VkLayerPbrShutdown() {
    if(GN_Vk.device && GN_Vk.descriptorPool) {
        if(s_sceneSet) vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_sceneSet);
        if(s_materialSet) vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_materialSet);
    }
    s_sceneSet = VK_NULL_HANDLE;
    s_materialSet = VK_NULL_HANDLE;
    destroyPbrBuffer(s_sceneUBO, s_sceneMem);
    destroyPbrBuffer(s_lightUBO, s_lightMem);
    destroyPbrBuffer(s_materialUBO, s_materialMem);
    destroyPbrBuffer(s_vertexBuffer, s_vertexMem);
    destroyPbrBuffer(s_indexBuffer, s_indexMem);
    if(GN_Vk.device) {
        if(s_pbrPipelineLayout) vkDestroyPipelineLayout(GN_Vk.device, s_pbrPipelineLayout, nullptr);
        if(s_sceneSetLayout) vkDestroyDescriptorSetLayout(GN_Vk.device, s_sceneSetLayout, nullptr);
        if(s_materialSetLayout) vkDestroyDescriptorSetLayout(GN_Vk.device, s_materialSetLayout, nullptr);
    }
    s_pbrPipelineLayout = VK_NULL_HANDLE;
    s_sceneSetLayout = VK_NULL_HANDLE;
    s_materialSetLayout = VK_NULL_HANDLE;
    s_pbrPipeline = VK_NULL_HANDLE;
    s_vertSpv.clear();
    s_fragSpv.clear();
    s_ready = false;
}

bool GN_VkLayerDrawPBR(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                       const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                       const GN3d::sMATERIAL_UBO &material, const sTEXTURE_GPU *albedoTex,
                       const sTEXTURE_GPU *normalTex, const void *vertices, uint32_t vertexCount,
                       const uint32_t *indices, uint32_t indexCount) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(!vertices || vertexCount == 0 || !lightUBO || !albedoTex || !normalTex) return false;
    if(lightUBOSize < sizeof(GN3d::sLIGHT_UBO)) return false;
    if(!albedoTex->aView || !albedoTex->aSampler || !normalTex->aView || !normalTex->aSampler)
        return false;
    const VkDeviceSize vtxSize = (VkDeviceSize)vertexCount * sizeof(VkVertex3D);
    const VkDeviceSize idxSize = (indices && indexCount > 0) ? (VkDeviceSize)indexCount * 4u : 0u;
    if(vtxSize > kVertexBytes || idxSize > kIndexBytes) return false;
    if(!ensurePbrReady()) return false;

    void *mapped = nullptr;
    // SceneUBO
    VkSceneUBO scene{};
    std::memcpy(scene.viewProj, viewProj.m, 64);
    scene.cameraPos[0] = cameraPos.x;
    scene.cameraPos[1] = cameraPos.y;
    scene.cameraPos[2] = cameraPos.z;
    scene.cameraPos[3] = 0.0f;
    if(ambient) std::memcpy(scene.ambientLight, ambient, 16);
    if(vkMapMemory(GN_Vk.device, s_sceneMem, 0, sizeof(scene), 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, &scene, sizeof(scene));
    vkUnmapMemory(GN_Vk.device, s_sceneMem);
    // LightUBO
    if(vkMapMemory(GN_Vk.device, s_lightMem, 0, sizeof(GN3d::sLIGHT_UBO), 0, &mapped) != VK_SUCCESS)
        return false;
    std::memcpy(mapped, lightUBO, sizeof(GN3d::sLIGHT_UBO));
    vkUnmapMemory(GN_Vk.device, s_lightMem);
    // MaterialUBO
    if(vkMapMemory(GN_Vk.device, s_materialMem, 0, 256, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, &material, sizeof(material));
    vkUnmapMemory(GN_Vk.device, s_materialMem);
    // 顶点/索引
    if(vkMapMemory(GN_Vk.device, s_vertexMem, 0, vtxSize, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, vertices, (size_t)vtxSize);
    vkUnmapMemory(GN_Vk.device, s_vertexMem);
    if(idxSize > 0) {
        if(vkMapMemory(GN_Vk.device, s_indexMem, 0, idxSize, 0, &mapped) != VK_SUCCESS) return false;
        std::memcpy(mapped, indices, (size_t)idxSize);
        vkUnmapMemory(GN_Vk.device, s_indexMem);
    }
    // 纹理描述符（每 draw 写 set1 binding1/2）。
    VkDescriptorImageInfo albInfo{};
    albInfo.sampler = albedoTex->aSampler;
    albInfo.imageView = albedoTex->aView;
    albInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo nrmInfo{};
    nrmInfo.sampler = normalTex->aSampler;
    nrmInfo.imageView = normalTex->aView;
    nrmInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet tw[2] = {};
    tw[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[0].dstSet = s_materialSet;
    tw[0].dstBinding = 1;
    tw[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[0].descriptorCount = 1;
    tw[0].pImageInfo = &albInfo;
    tw[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[1].dstSet = s_materialSet;
    tw[1].dstBinding = 2;
    tw[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[1].descriptorCount = 1;
    tw[1].pImageInfo = &nrmInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 2, tw, 0, nullptr);

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    sPBR_PUSH push{};
    std::memcpy(push.aModel, model.m, 64);
    const VkDescriptorSet sets[2] = {s_sceneSet, s_materialSet};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pbrPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pbrPipelineLayout, 0, 2, sets, 0,
                            nullptr);
    vkCmdPushConstants(cb, s_pbrPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexBuffer, &offset);
    if(idxSize > 0) {
        vkCmdBindIndexBuffer(cb, s_indexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cb, indexCount, 1, 0, 0, 0);
    } else {
        vkCmdDraw(cb, vertexCount, 1, 0, 0);
    }
    return true;
}

} // namespace GNg