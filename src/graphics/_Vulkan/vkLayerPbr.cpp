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
#include <cmath>
#include <vector>
#include <algorithm>

namespace GNg {
namespace {

struct alignas(16) sPBR_PUSH {
    float aModel[16];
};

VkDescriptorSetLayout s_sceneSetLayout = VK_NULL_HANDLE; // set0
VkDescriptorSetLayout s_materialSetLayout = VK_NULL_HANDLE; // set1
VkPipelineLayout s_pbrPipelineLayout = VK_NULL_HANDLE;
VkPipeline s_pbrPipeline = VK_NULL_HANDLE;       // OPAQUE/MASK（不混合）
VkPipeline s_pbrPipelineBlend = VK_NULL_HANDLE;  // BLEND（srcAlpha/oneMinusSrcAlpha）
std::vector<uint32_t> s_vertSpv, s_fragSpv;
// NonToon（lilxyzw, zlib）P1：顶点复用 s_vertSpv，仅片元不同。
std::vector<uint32_t> s_nonToonFragSpv;
VkPipeline s_nonToonPipeline = VK_NULL_HANDLE;
VkPipeline s_nonToonPipelineBlend = VK_NULL_HANDLE;
std::vector<uint32_t> s_outlineVertSpv, s_outlineFragSpv;
VkPipeline s_outlinePipeline = VK_NULL_HANDLE; // 描边：CW 正面 + 深度写关
sTEXTURE_GPU s_rampTexture; // NonToon 默认 ramp（64x4，行=材质类别）

// B4/D0：引擎一帧多 mesh，材质 UBO+纹理用环形槽（每 draw 占一槽）。BeginFrame 已等上一帧
// fence（单 inFlightFence），跨帧复用安全；帧首重置 cursor，帧内按需动态扩容（任意 draw 数）。
constexpr uint32_t kInitialMaterialSlots = 8u;
VkBuffer s_sceneUBO = VK_NULL_HANDLE, s_lightUBO = VK_NULL_HANDLE;
std::vector<VkBuffer> s_materialUBO;
VkDeviceMemory s_sceneMem = VK_NULL_HANDLE, s_lightMem = VK_NULL_HANDLE;
std::vector<VkDeviceMemory> s_materialMem;
VkBuffer s_vertexBuffer = VK_NULL_HANDLE, s_indexBuffer = VK_NULL_HANDLE;
VkDeviceMemory s_vertexMem = VK_NULL_HANDLE, s_indexMem = VK_NULL_HANDLE;
VkDescriptorSet s_sceneSet = VK_NULL_HANDLE;
std::vector<VkDescriptorSet> s_materialSet;
uint32_t s_slotCursor = 0u;
// D4：顶点/索引缓冲帧内单调追加偏移（每 draw 独占区段，避免多 draw 覆写 offset 0）；帧首归零。
VkDeviceSize s_vtxOfs = 0, s_idxOfs = 0;
bool s_ready = false;

// DA-1130-01：arena 容量可动态增长（旧固定 4096 顶点/16384 索引会让大场景静默丢几何）。
// 溢出时建更大缓冲、拷贝已上传数据、旧缓冲入退休表（帧首 fence 等待后释放，防 UAF）。
VkDeviceSize s_vertexCapacity = sizeof(VkVertex3D) * 4096u;
VkDeviceSize s_indexCapacity = 4u * 16384u;
std::vector<std::pair<VkBuffer, VkDeviceMemory>> s_retiredArena;

GN3d::sPIPELINE_DESC makePipelineDesc(bool blend, const std::vector<uint32_t> &vertSpv,
                                     const std::vector<uint32_t> &fragSpv) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = vertSpv.data();
    desc.aVertSize = vertSpv.size() * sizeof(uint32_t);
    desc.aFragSpv = fragSpv.data();
    desc.aFragSize = fragSpv.size() * sizeof(uint32_t);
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
    desc.aDepthWrite = !blend;
    desc.aDepthCompare = VK_COMPARE_OP_LESS;
    desc.aDepthStencil = true;
    desc.aCullBack = !blend; // 与 legacy PBR 一致：opaque 剔背面，blend 双面（D4 对齐）
    desc.aFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; // 与 legacy PBR 一致（BA 绕序为 CCW-front）
    desc.aBlend = blend ? GN3d::eBLEND_ALPHA : GN3d::eBLEND_NONE;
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
    VkDescriptorSetLayoutBinding mb[5] = {};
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
    mb[3].binding = 4; // NonToon 共享遮罩（默认白图；P2 先打通绑定）
    mb[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    mb[3].descriptorCount = 1;
    mb[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    mb[4].binding = 3; // NonToon ramp 纹理（64x4；行=皮肤/布料/头发/通用）
    mb[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    mb[4].descriptorCount = 1;
    mb[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo mi{};
    mi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    mi.bindingCount = 5;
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
    for(uint32_t i = 0; i < kInitialMaterialSlots; ++i) {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        CreateBuf(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf, mem);
        s_materialUBO.push_back(buf);
        s_materialMem.push_back(mem);
    }
    CreateBuf(s_vertexCapacity, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_vertexBuffer, s_vertexMem);
    CreateBuf(s_indexCapacity, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              s_indexBuffer, s_indexMem);
    bool ok = s_sceneUBO && s_lightUBO && s_vertexBuffer && s_indexBuffer;
    for(uint32_t i = 0; i < s_materialUBO.size(); ++i) ok = ok && s_materialUBO[i];
    return ok;
}

bool createPbrSets() {
    VkDescriptorSetLayout setLayouts[1 + kInitialMaterialSlots];
    setLayouts[0] = s_sceneSetLayout;
    for(uint32_t i = 0; i < kInitialMaterialSlots; ++i) setLayouts[1 + i] = s_materialSetLayout;
    VkDescriptorSet sets[1 + kInitialMaterialSlots] = {};
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = GN_Vk.descriptorPool;
    alloc.descriptorSetCount = 1 + kInitialMaterialSlots;
    alloc.pSetLayouts = setLayouts;
    if(vkAllocateDescriptorSets(GN_Vk.device, &alloc, sets) != VK_SUCCESS) return false;
    s_sceneSet = sets[0];
    for(uint32_t i = 0; i < kInitialMaterialSlots; ++i) s_materialSet.push_back(sets[1 + i]);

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

    VkDescriptorBufferInfo matInfo[kInitialMaterialSlots] = {};
    VkWriteDescriptorSet mw[kInitialMaterialSlots] = {};
    for(uint32_t i = 0; i < kInitialMaterialSlots; ++i) {
        matInfo[i].buffer = s_materialUBO[i];
        matInfo[i].range = 256;
        mw[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        mw[i].dstSet = s_materialSet[i];
        mw[i].dstBinding = 0;
        mw[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        mw[i].descriptorCount = 1;
        mw[i].pBufferInfo = &matInfo[i];
    }
    vkUpdateDescriptorSets(GN_Vk.device, kInitialMaterialSlots, mw, 0, nullptr);
    return true;
}

// D0：帧内 draw 数超初始槽时动态扩一槽（建 UBO + 分配 set + 写 binding0）。返回新槽下标，失败返回 UINT32_MAX。
uint32_t growMaterialSlot() {
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    CreateBuf(256, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf, mem);
    if(!buf) return UINT32_MAX;
    VkDescriptorSetLayout layout = s_materialSetLayout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorSetAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    alloc.descriptorPool = GN_Vk.descriptorPool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &layout;
    if(vkAllocateDescriptorSets(GN_Vk.device, &alloc, &set) != VK_SUCCESS) {
        vkDestroyBuffer(GN_Vk.device, buf, nullptr);
        vkFreeMemory(GN_Vk.device, mem, nullptr);
        return UINT32_MAX;
    }
    VkDescriptorBufferInfo info{};
    info.buffer = buf;
    info.range = 256;
    VkWriteDescriptorSet w{};
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.dstBinding = 0;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.descriptorCount = 1;
    w.pBufferInfo = &info;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &w, 0, nullptr);
    s_materialUBO.push_back(buf);
    s_materialMem.push_back(mem);
    s_materialSet.push_back(set);
    return (uint32_t)(s_materialSet.size() - 1);
}

bool ensurePbrReady() {
    if(s_ready) return true;
    if(!GN_Vk.initialized || !GN_Vk.renderPass3D || !GN_Vk.descriptorPool) return false;
    // split-sum IBL 需预滤波 cubemap + BRDF LUT；未烘焙时先 rebake（与引擎 GI 路径一致）。
    if(GN_Vk.envPrefilteredView == VK_NULL_HANDLE || GN_Vk.brdfLutView == VK_NULL_HANDLE)
        GN_VkRebakeEnvironment();
    if(!createPbrLayouts()) { GN_VkLayerPbrShutdown(); return false; }
    // NonToon 默认 ramp 纹理：64x4（行=皮肤/布料/头发/通用）；线性色→sRGB 编码写入。
    if(s_rampTexture.aImage == VK_NULL_HANDLE) {
        // 行=皮肤/布料/头发/通用。皮肤/头发用暖调阴影：冷紫 ramp 乘浅色 albedo 会发灰发紫，
        // 暖调深影给出脸颊/下颌的明暗过渡（皮肤塑料感修正之一）。
        static const float kRows[4][3][3] = {
            {{0.74f, 0.55f, 0.50f}, {0.92f, 0.80f, 0.74f}, {1.0f, 1.0f, 1.0f}},
            {{0.60f, 0.58f, 0.64f}, {0.80f, 0.78f, 0.84f}, {1.0f, 1.0f, 1.0f}},
            {{0.60f, 0.55f, 0.52f}, {0.82f, 0.78f, 0.74f}, {1.0f, 1.0f, 1.0f}},
            {{0.64f, 0.62f, 0.68f}, {0.84f, 0.84f, 0.88f}, {1.0f, 1.0f, 1.0f}},
        };
        unsigned char px[64u * 4u * 4u];
        for(int row = 0; row < 4; ++row) {
            for(int x = 0; x < 64; ++x) {
                const float t = (float)x / 63.0f;
                float c[3];
                for(int ch = 0; ch < 3; ++ch) {
                    const float a = kRows[row][0][ch], b = kRows[row][1][ch], d = kRows[row][2][ch];
                    c[ch] = t < 0.5f ? a + (b - a) * t * 2.0f : b + (d - b) * (t - 0.5f) * 2.0f;
                }
                unsigned char *p = px + ((size_t)row * 64u + (size_t)x) * 4u;
                for(int ch = 0; ch < 3; ++ch) {
                    float v = c[ch] < 0.0f ? 0.0f : (c[ch] > 1.0f ? 1.0f : c[ch]);
                    p[ch] = (unsigned char)(std::pow(v, 1.0f / 2.2f) * 255.0f + 0.5f);
                }
                p[3] = 255;
            }
        }
        GN3d::sTEXTURE_SAMPLER samp;
        // ramp 必须 CLAMP_TO_EDGE：默认 REPEAT 会让 shade=0/1 两端都绕回对端 texel，
        // 最亮处采到 (lit+deep)/2、最暗处同样——高光与阴影看起来反了。
        samp.aWrapS = 33071; // GL_CLAMP_TO_EDGE
        samp.aWrapT = 33071;
        if(!GN_VkCreateTextureRGBA8(px, 64, 4, samp, s_rampTexture))
            std::fprintf(stderr, "[GN_VkLayerPbr] 警告: NonToon ramp 纹理创建失败，回退 UBO 梯度\n");
    }
    s_vertSpv = LoadSPIRVFile("assets/shaders/gn3d_pbr_canonical.vert.spv");
    s_fragSpv = LoadSPIRVFile("assets/shaders/gn3d_pbr_canonical.frag.spv");
    if(s_vertSpv.empty() || s_fragSpv.empty()) { GN_VkLayerPbrShutdown(); return false; }
    s_pbrPipeline = GN_Vk.aPipelineCache.GetOrCreate(makePipelineDesc(false, s_vertSpv, s_fragSpv));
    s_pbrPipelineBlend = GN_Vk.aPipelineCache.GetOrCreate(makePipelineDesc(true, s_vertSpv, s_fragSpv));
    if(!s_pbrPipeline || !s_pbrPipelineBlend) { GN_VkLayerPbrShutdown(); return false; }
    // NonToon P1（lilxyzw, zlib）：同一 set0/set1 契约，仅片元着色器不同；缺失时退回 PBR。
    s_nonToonFragSpv = LoadSPIRVFile("assets/shaders/gn3d_nontoon.frag.spv");
    if(!s_nonToonFragSpv.empty()) {
        s_nonToonPipeline = GN_Vk.aPipelineCache.GetOrCreate(
            makePipelineDesc(false, s_vertSpv, s_nonToonFragSpv));
        s_nonToonPipelineBlend = GN_Vk.aPipelineCache.GetOrCreate(
            makePipelineDesc(true, s_vertSpv, s_nonToonFragSpv));
    }
    // NonToon 描边：屏幕空间像素宽度外扩 + CW 正面（等效剔正面）+ 深度写关，全部主体画完后统一画。
    s_outlineVertSpv = LoadSPIRVFile("assets/shaders/gn3d_nontoon_outline.vert.spv");
    s_outlineFragSpv = LoadSPIRVFile("assets/shaders/gn3d_nontoon_outline.frag.spv");
    if(!s_outlineVertSpv.empty() && !s_outlineFragSpv.empty()) {
        GN3d::sPIPELINE_DESC od = makePipelineDesc(false, s_outlineVertSpv, s_outlineFragSpv);
        od.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
        od.aDepthWrite = false;
        // 深度偏移：壳与本体在凹处相交时让本体深度胜出，避免 z 冲突成块。
        od.aDepthBiasEnable = true;
        od.aDepthBiasConstant = 1.25f;
        od.aDepthBiasSlope = 1.75f;
        s_outlinePipeline = GN_Vk.aPipelineCache.GetOrCreate(od);
    }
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

// DA-1130-01：arena 动态增长。建 ≥need 且 ≥2× 旧容量的新缓冲，拷贝已上传区段（已录制命令
// 仍引用旧缓冲数据），旧缓冲入退休表（帧首 fence 等待后释放，防 UAF）。失败返回 false。
bool growArena(VkDeviceSize needVtx, VkDeviceSize needIdx) {
    const VkDeviceSize newVtxCap = std::max(needVtx, s_vertexCapacity * 2);
    const VkDeviceSize newIdxCap = std::max(needIdx, s_indexCapacity * 2);
    VkBuffer newVtxBuf = VK_NULL_HANDLE, newIdxBuf = VK_NULL_HANDLE;
    VkDeviceMemory newVtxMem = VK_NULL_HANDLE, newIdxMem = VK_NULL_HANDLE;
    CreateBuf(newVtxCap, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              newVtxBuf, newVtxMem);
    CreateBuf(newIdxCap, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              newIdxBuf, newIdxMem);
    if(!newVtxBuf || !newIdxBuf) {
        destroyPbrBuffer(newVtxBuf, newVtxMem);
        destroyPbrBuffer(newIdxBuf, newIdxMem);
        return false;
    }
    void *src = nullptr;
    void *dst = nullptr;
    if(s_vtxOfs > 0 &&
       vkMapMemory(GN_Vk.device, s_vertexMem, 0, s_vtxOfs, 0, &src) == VK_SUCCESS &&
       vkMapMemory(GN_Vk.device, newVtxMem, 0, s_vtxOfs, 0, &dst) == VK_SUCCESS) {
        std::memcpy(dst, src, (size_t)s_vtxOfs);
        vkUnmapMemory(GN_Vk.device, newVtxMem);
        vkUnmapMemory(GN_Vk.device, s_vertexMem);
    }
    if(s_idxOfs > 0 &&
       vkMapMemory(GN_Vk.device, s_indexMem, 0, s_idxOfs, 0, &src) == VK_SUCCESS &&
       vkMapMemory(GN_Vk.device, newIdxMem, 0, s_idxOfs, 0, &dst) == VK_SUCCESS) {
        std::memcpy(dst, src, (size_t)s_idxOfs);
        vkUnmapMemory(GN_Vk.device, newIdxMem);
        vkUnmapMemory(GN_Vk.device, s_indexMem);
    }
    s_retiredArena.emplace_back(s_vertexBuffer, s_vertexMem);
    s_retiredArena.emplace_back(s_indexBuffer, s_indexMem);
    s_vertexBuffer = newVtxBuf;
    s_vertexMem = newVtxMem;
    s_indexBuffer = newIdxBuf;
    s_indexMem = newIdxMem;
    s_vertexCapacity = newVtxCap;
    s_indexCapacity = newIdxCap;
    return true;
}

} // namespace

void GN_VkLayerPbrShutdown() {
    if(GN_Vk.device && GN_Vk.descriptorPool) {
        if(s_sceneSet) vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_sceneSet);
        for(uint32_t i = 0; i < s_materialSet.size(); ++i)
            if(s_materialSet[i])
                vkFreeDescriptorSets(GN_Vk.device, GN_Vk.descriptorPool, 1, &s_materialSet[i]);
    }
    s_sceneSet = VK_NULL_HANDLE;
    s_materialSet.clear();
    destroyPbrBuffer(s_sceneUBO, s_sceneMem);
    destroyPbrBuffer(s_lightUBO, s_lightMem);
    for(uint32_t i = 0; i < s_materialUBO.size(); ++i)
        destroyPbrBuffer(s_materialUBO[i], s_materialMem[i]);
    s_materialUBO.clear();
    s_materialMem.clear();
    destroyPbrBuffer(s_vertexBuffer, s_vertexMem);
    destroyPbrBuffer(s_indexBuffer, s_indexMem);
    for(size_t i = 0; i < s_retiredArena.size(); ++i)
        destroyPbrBuffer(s_retiredArena[i].first, s_retiredArena[i].second);
    s_retiredArena.clear();
    if(GN_Vk.device) {
        if(s_pbrPipelineLayout) vkDestroyPipelineLayout(GN_Vk.device, s_pbrPipelineLayout, nullptr);
        if(s_sceneSetLayout) vkDestroyDescriptorSetLayout(GN_Vk.device, s_sceneSetLayout, nullptr);
        if(s_materialSetLayout) vkDestroyDescriptorSetLayout(GN_Vk.device, s_materialSetLayout, nullptr);
    }
    s_pbrPipelineLayout = VK_NULL_HANDLE;
    s_sceneSetLayout = VK_NULL_HANDLE;
    s_materialSetLayout = VK_NULL_HANDLE;
    s_pbrPipeline = VK_NULL_HANDLE;
    s_pbrPipelineBlend = VK_NULL_HANDLE;
    s_slotCursor = 0u;
    s_vertSpv.clear();
    s_fragSpv.clear();
    if(s_rampTexture.aImage != VK_NULL_HANDLE) GN_VkDestroyTexture(s_rampTexture);
    s_ready = false;
}

// resize：canonical PBR 管线创建时把 viewport/scissor 固定成当时的 swapchainExtent
// （makePbrPipelineDesc 里 aDynamicViewport=false）。窗口尺寸变了必须按新 extent 重新
// GetOrCreate；否则 3D 场景只画在旧尺寸的左上角、其余留给天空（旧管线留缓存，按新键换）。
bool recreateLayerPbrPipeline() {
    if(!s_ready) return true; // 尚未惰性创建：首次绘制会按新 extent 建管线
    s_pbrPipeline = GN_Vk.aPipelineCache.GetOrCreate(makePipelineDesc(false, s_vertSpv, s_fragSpv));
    s_pbrPipelineBlend = GN_Vk.aPipelineCache.GetOrCreate(makePipelineDesc(true, s_vertSpv, s_fragSpv));
    if(!s_nonToonFragSpv.empty()) {
        s_nonToonPipeline = GN_Vk.aPipelineCache.GetOrCreate(
            makePipelineDesc(false, s_vertSpv, s_nonToonFragSpv));
        s_nonToonPipelineBlend = GN_Vk.aPipelineCache.GetOrCreate(
            makePipelineDesc(true, s_vertSpv, s_nonToonFragSpv));
    }
    if(!s_outlineVertSpv.empty() && !s_outlineFragSpv.empty()) {
        GN3d::sPIPELINE_DESC od = makePipelineDesc(false, s_outlineVertSpv, s_outlineFragSpv);
        od.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
        od.aDepthWrite = false;
        // 深度偏移：壳与本体在凹处相交时让本体深度胜出，避免 z 冲突成块。
        od.aDepthBiasEnable = true;
        od.aDepthBiasConstant = 1.25f;
        od.aDepthBiasSlope = 1.75f;
        s_outlinePipeline = GN_Vk.aPipelineCache.GetOrCreate(od);
    }
    return s_pbrPipeline != VK_NULL_HANDLE && s_pbrPipelineBlend != VK_NULL_HANDLE;
}

// 核心绘制：纹理以 view+sampler 传入（兼容 sTEXTURE_GPU 与引擎 sIMAGE）；blend 选管线。
// B4：材质 UBO+纹理用环形槽（每 draw 占一槽）。注意：槽数须≥单帧 draw 数，否则回收会
// 覆写尚未执行的 draw 数据；引擎大规模场景需帧同步分配（Phase B 后续）。
static bool drawPbrCore(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                        const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                        const GN3d::sMATERIAL_UBO &material, VkImageView albedoView,
                        VkSampler albedoSamp, VkImageView normalView, VkSampler normalSamp,
                        const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                        uint32_t indexCount, bool blend, int passKind) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(!vertices || vertexCount == 0 || !lightUBO) return false;
    if(lightUBOSize < sizeof(GN3d::sLIGHT_UBO)) return false;
    if(!albedoView || !albedoSamp || !normalView || !normalSamp) return false;
    const VkDeviceSize vtxSize = (VkDeviceSize)vertexCount * sizeof(VkVertex3D);
    const VkDeviceSize idxSize = (indices && indexCount > 0) ? (VkDeviceSize)indexCount * 4u : 0u;
    if(s_vtxOfs + vtxSize > s_vertexCapacity || s_idxOfs + idxSize > s_indexCapacity) {
        // DA-1130-01：动态扩容（不再静默丢几何）；扩容失败才丢 draw 并一次性告警。
        if(!growArena(s_vtxOfs + vtxSize, s_idxOfs + idxSize)) {
            static bool s_warned = false;
            if(!s_warned) {
                std::fprintf(stderr,
                             "[GN_VkLayerPbr] arena 扩容失败，丢弃 draw（vtx=%u idx=%u）\n",
                             vertexCount, indexCount);
                s_warned = true;
            }
            return false;
        }
    }
    if(!ensurePbrReady()) return false;
    const VkDeviceSize vtxOfs = s_vtxOfs;
    const VkDeviceSize idxOfs = s_idxOfs;
    s_vtxOfs += vtxSize;
    s_idxOfs += idxSize;
    GN_VkSetLast3DIndexCount((indices && indexCount > 0) ? indexCount : 0); // D4：LOD 诊断

    uint32_t slot = s_slotCursor++;
    if(slot >= s_materialSet.size()) {
        const uint32_t grown = growMaterialSlot();
        if(grown == UINT32_MAX) return false;
        slot = grown;
    }

    void *mapped = nullptr;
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
    if(vkMapMemory(GN_Vk.device, s_lightMem, 0, sizeof(GN3d::sLIGHT_UBO), 0, &mapped) != VK_SUCCESS)
        return false;
    std::memcpy(mapped, lightUBO, sizeof(GN3d::sLIGHT_UBO));
    vkUnmapMemory(GN_Vk.device, s_lightMem);
    GN3d::sMATERIAL_UBO matUpload = material;
    matUpload.aCustom[9][0] = (s_rampTexture.aImage != VK_NULL_HANDLE) ? 1.0f : 0.0f; // ramp 纹理可用标志
    // 描边屏幕空间宽度需要视口像素尺寸（gn3d_nontoon_outline.vert 的 aCustom[10].xy）。
    matUpload.aCustom[10][0] = (float)GN_Vk.swapchainExtent.width;
    matUpload.aCustom[10][1] = (float)GN_Vk.swapchainExtent.height;
    if(vkMapMemory(GN_Vk.device, s_materialMem[slot], 0, 256, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, &matUpload, sizeof(matUpload));
    vkUnmapMemory(GN_Vk.device, s_materialMem[slot]);
    if(vkMapMemory(GN_Vk.device, s_vertexMem, vtxOfs, vtxSize, 0, &mapped) != VK_SUCCESS) return false;
    std::memcpy(mapped, vertices, (size_t)vtxSize);
    vkUnmapMemory(GN_Vk.device, s_vertexMem);
    if(idxSize > 0) {
        if(vkMapMemory(GN_Vk.device, s_indexMem, idxOfs, idxSize, 0, &mapped) != VK_SUCCESS)
            return false;
        std::memcpy(mapped, indices, (size_t)idxSize);
        vkUnmapMemory(GN_Vk.device, s_indexMem);
    }
    VkDescriptorImageInfo albInfo{};
    albInfo.sampler = albedoSamp;
    albInfo.imageView = albedoView;
    albInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo nrmInfo{};
    nrmInfo.sampler = normalSamp;
    nrmInfo.imageView = normalView;
    nrmInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo maskInfo{};
    maskInfo.sampler = GN_Vk.defaultSampler;
    maskInfo.imageView = GN_Vk.defaultImageView;
    maskInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo rampInfo{};
    rampInfo.sampler = s_rampTexture.aSampler ? s_rampTexture.aSampler : GN_Vk.defaultSampler;
    rampInfo.imageView = s_rampTexture.aView ? s_rampTexture.aView : GN_Vk.defaultImageView;
    rampInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet tw[4] = {};
    tw[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[0].dstSet = s_materialSet[slot];
    tw[0].dstBinding = 1;
    tw[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[0].descriptorCount = 1;
    tw[0].pImageInfo = &albInfo;
    tw[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[1].dstSet = s_materialSet[slot];
    tw[1].dstBinding = 2;
    tw[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[1].descriptorCount = 1;
    tw[1].pImageInfo = &nrmInfo;
    tw[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[2].dstSet = s_materialSet[slot];
    tw[2].dstBinding = 4;
    tw[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[2].descriptorCount = 1;
    tw[2].pImageInfo = &maskInfo;
    tw[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    tw[3].dstSet = s_materialSet[slot];
    tw[3].dstBinding = 3;
    tw[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tw[3].descriptorCount = 1;
    tw[3].pImageInfo = &rampInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 4, tw, 0, nullptr);

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    sPBR_PUSH push{};
    std::memcpy(push.aModel, model.m, 64);
    const VkDescriptorSet sets[2] = {s_sceneSet, s_materialSet[slot]};
    VkPipeline pipeline;
    if(passKind == 2) pipeline = s_outlinePipeline;
    else if(passKind == 1) pipeline = blend ? s_nonToonPipelineBlend : s_nonToonPipeline;
    else pipeline = blend ? s_pbrPipelineBlend : s_pbrPipeline;
    if(!pipeline) pipeline = blend ? s_pbrPipelineBlend : s_pbrPipeline; // NonToon 资源缺失时退回
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pbrPipelineLayout, 0, 2, sets, 0,
                            nullptr);
    vkCmdPushConstants(cb, s_pbrPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    VkDeviceSize offset = vtxOfs;
    vkCmdBindVertexBuffers(cb, 0, 1, &s_vertexBuffer, &offset);
    if(idxSize > 0) {
        vkCmdBindIndexBuffer(cb, s_indexBuffer, idxOfs, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cb, indexCount, 1, 0, 0, 0);
    } else {
        vkCmdDraw(cb, vertexCount, 1, 0, 0);
    }
    return true;
}

// D0：帧首重置材质槽游标。BeginFrame 已等上一帧 fence，复用槽安全；帧内 draw 独占槽。
void GN_VkLayerPbrFrameReset() {
    s_slotCursor = 0u;
    s_vtxOfs = 0;
    s_idxOfs = 0;
    // DA-1130-01：BeginFrame 已等上一帧 fence，退休的旧 arena 缓冲不再被引用，安全释放。
    for(size_t i = 0; i < s_retiredArena.size(); ++i)
        destroyPbrBuffer(s_retiredArena[i].first, s_retiredArena[i].second);
    s_retiredArena.clear();
}

// D5 修复：IBL 重烘会重建 envPrefilteredView，canonical s_sceneSet 的静态绑定须刷新，
// 否则采样已销毁的旧 view（高分辨率下崩溃）。重烘后由 updateEnvironmentDescriptors 调用。
void GN_VkLayerPbrRefreshEnv() {
    if(!s_ready || !s_sceneSet || !GN_Vk.device) return;
    VkDescriptorImageInfo envInfo{};
    envInfo.sampler = GN_Vk.envPrefilteredSampler;
    envInfo.imageView = GN_Vk.envPrefilteredView;
    envInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo skyInfo{};
    skyInfo.sampler = GN_Vk.skyboxSampler;
    skyInfo.imageView = GN_Vk.skyboxView;
    skyInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo brdfInfo{};
    brdfInfo.sampler = GN_Vk.brdfLutSampler;
    brdfInfo.imageView = GN_Vk.brdfLutView;
    brdfInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet w[3] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = s_sceneSet;
    w[0].dstBinding = 8;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].descriptorCount = 1;
    w[0].pImageInfo = &envInfo;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstSet = s_sceneSet;
    w[1].dstBinding = 5;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].descriptorCount = 1;
    w[1].pImageInfo = &skyInfo;
    w[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[2].dstSet = s_sceneSet;
    w[2].dstBinding = 9;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[2].descriptorCount = 1;
    w[2].pImageInfo = &brdfInfo;
    vkUpdateDescriptorSets(GN_Vk.device, 3, w, 0, nullptr);
}

bool GN_VkLayerDrawPBR(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                       const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                       const GN3d::sMATERIAL_UBO &material, const sTEXTURE_GPU *albedoTex,
                       const sTEXTURE_GPU *normalTex, const void *vertices, uint32_t vertexCount,
                       const uint32_t *indices, uint32_t indexCount) {
    if(!albedoTex || !normalTex) return false;
    return drawPbrCore(viewProj, model, cameraPos, ambient, lightUBO, lightUBOSize, material,
                       albedoTex->aView, albedoTex->aSampler, normalTex->aView, normalTex->aSampler,
                       vertices, vertexCount, indices, indexCount, false, 0);
}

// 引擎入口（B3）：收 sIMAGE（vkImageView/vkSampler），空纹理退引擎默认白图；blend 选混合管线。
bool GN_VkLayerDrawPBRImg(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                          const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                          const GN3d::sMATERIAL_UBO &material, const sIMAGE *albedoTex,
                          const sIMAGE *normalTex, bool blend, const void *vertices,
                          uint32_t vertexCount, const uint32_t *indices, uint32_t indexCount) {
    VkImageView av = (albedoTex && albedoTex->vkImageView) ? albedoTex->vkImageView
                                                           : GN_Vk.defaultImageView;
    VkSampler as = (albedoTex && albedoTex->vkSampler) ? albedoTex->vkSampler : GN_Vk.defaultSampler;
    VkImageView nv = (normalTex && normalTex->vkImageView) ? normalTex->vkImageView
                                                           : GN_Vk.defaultImageView;
    VkSampler ns = (normalTex && normalTex->vkSampler) ? normalTex->vkSampler : GN_Vk.defaultSampler;
    return drawPbrCore(viewProj, model, cameraPos, ambient, lightUBO, lightUBOSize, material, av, as,
                       nv, ns, vertices, vertexCount, indices, indexCount, blend, 0);
}

// 引擎叶绘制入口（B2/B6）：复用当前 PBR pass 已写好的 scene/light UBO（uniformBuffer3D/
// lightBuffer3D，host-visible），无需上层再传 viewProj/cameraPos/lightUBO。
static bool drawLayerPassCore(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                              const sIMAGE *albedoTex, const sIMAGE *normalTex, bool blend,
                              const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                              uint32_t indexCount, int passKind) {
    if(!GN_Vk.initialized || !GN_Vk.in3DPass) return false;
    if(!GN_Vk.uniformBuffer3D || !GN_Vk.lightBuffer3D) return false;
    VkSceneUBO scene{};
    GN3d::sLIGHT_UBO light{};
    void *m = nullptr;
    if(vkMapMemory(GN_Vk.device, GN_Vk.uniformMemory3D, 0, sizeof(VkSceneUBO), 0, &m) != VK_SUCCESS)
        return false;
    std::memcpy(&scene, m, sizeof(VkSceneUBO));
    vkUnmapMemory(GN_Vk.device, GN_Vk.uniformMemory3D);
    if(vkMapMemory(GN_Vk.device, GN_Vk.lightMemory3D, 0, sizeof(GN3d::sLIGHT_UBO), 0, &m) != VK_SUCCESS)
        return false;
    std::memcpy(&light, m, sizeof(GN3d::sLIGHT_UBO));
    vkUnmapMemory(GN_Vk.device, GN_Vk.lightMemory3D);
    sMAT44 vp;
    std::memcpy(vp.m, scene.viewProj, 64);
    const sVEC3 eye = {scene.cameraPos[0], scene.cameraPos[1], scene.cameraPos[2]};
    VkImageView av = (albedoTex && albedoTex->vkImageView) ? albedoTex->vkImageView
                                                           : GN_Vk.defaultImageView;
    VkSampler as = (albedoTex && albedoTex->vkSampler) ? albedoTex->vkSampler : GN_Vk.defaultSampler;
    VkImageView nv = (normalTex && normalTex->vkImageView) ? normalTex->vkImageView
                                                           : GN_Vk.defaultImageView;
    VkSampler ns = (normalTex && normalTex->vkSampler) ? normalTex->vkSampler : GN_Vk.defaultSampler;
    return drawPbrCore(vp, model, eye, scene.ambientLight, &light, sizeof(light), material, av, as,
                       nv, ns, vertices, vertexCount, indices, indexCount, blend, passKind);
}

// 两个入口共用同一份 set0/set1 绑定与材质槽；仅片元管线不同。
bool GN_VkLayerDrawPBRPass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                           const sIMAGE *albedoTex, const sIMAGE *normalTex, bool blend,
                           const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                           uint32_t indexCount) {
    return drawLayerPassCore(model, material, albedoTex, normalTex, blend, vertices, vertexCount,
                             indices, indexCount, 0);
}

// NonToon P1（lilxyzw, zlib）：片元着色器 gn3d_nontoon.frag，其余契约与 PBR 相同。
bool GN_VkLayerDrawNonToonPass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                               const sIMAGE *albedoTex, const sIMAGE *normalTex, bool blend,
                               const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                               uint32_t indexCount) {
    return drawLayerPassCore(model, material, albedoTex, normalTex, blend, vertices, vertexCount,
                             indices, indexCount, 1);
}

// NonToon 描边 pass（P2）：只画外扩背面，颜色/宽度走 aCustom[4]；albedo 供 MASK alpha test。
bool GN_VkLayerDrawOutlinePass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                               const sIMAGE *albedoTex, const void *vertices, uint32_t vertexCount,
                               const uint32_t *indices, uint32_t indexCount) {
    return drawLayerPassCore(model, material, albedoTex, nullptr, false, vertices, vertexCount,
                             indices, indexCount, 2);
}

} // namespace GNg