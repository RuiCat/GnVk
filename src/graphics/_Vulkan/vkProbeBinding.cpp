// vkProbeBinding.cpp — SH9 探针的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B4-b）。
// 核心在 modules/vkProbeTex.cpp（V1，6 个 probe* 资源字段已迁出引擎上下文）；
// 本文件负责探针网格 CPU 逻辑（cPROBE_GRID/packProbeTextures）、float→half、
// GI UBO SH9 读取、延迟描述符 14..23 接线；probeCursor（算法状态）仍留引擎上下文。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkProbeTex.h"
#include "giParams.h"
#include "GN_3Dprobe.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

sProbeTex gProbe;
GN3d::cPROBE_GRID sProbeGrid; // 256 探针 × 36 float（固定尺寸，不随 resize）

// 读当前环境 SH9（GI UBO 偏移 offsetof(sGI_UBO, sh)=48，36 float）；无 GI UBO 时清零。
void readEnvironmentSh(float sh9[9][4]) {
    std::memset(sh9, 0, sizeof(float) * 36);
    if(GN_Vk.giUBOMemory == VK_NULL_HANDLE) return;
    void *mapped = nullptr;
    vkMapMemory(GN_Vk.device, GN_Vk.giUBOMemory, 0, sizeof(GN3d::sGI_UBO), 0, &mapped);
    if(mapped) {
        std::memcpy(sh9, (const char *)mapped + offsetof(GN3d::sGI_UBO, sh), sizeof(float) * 36);
        vkUnmapMemory(GN_Vk.device, GN_Vk.giUBOMemory);
    }
}

// 打包 + float→half + 交核心上传。
bool uploadProbeTextures() {
    std::vector<float> packed(static_cast<size_t>(PROBE_TEXTURE_COUNT) * PROBE_FLOATS_PER_IMAGE,
                              0.0f);
    if(!GN3d::packProbeTextures(sProbeGrid, packed.data())) return false;
    std::vector<unsigned short> halves(packed.size());
    for(size_t i = 0; i < packed.size(); ++i) halves[i] = GN_ValueFloatToHalf(packed[i]);
    return probeTexUploadHalves(&gProbe, halves.data(), (uint32_t)halves.size());
}

// 延迟描述符：14=probe UBO、15..23=9 张 3D 纹理。
void writeProbeDescriptors() {
    if(GN_Vk.deferredLightDescriptorSet == VK_NULL_HANDLE) return;
    VkDescriptorBufferInfo ubo = {probeTexUboBuffer(&gProbe), 0, sizeof(GN3d::sPROBE_UBO)};
    VkWriteDescriptorSet w{}; w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = GN_Vk.deferredLightDescriptorSet;
    w.dstBinding = 14;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.descriptorCount = 1;
    w.pBufferInfo = &ubo;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &w, 0, 0);
    VkDescriptorImageInfo infos[9];
    VkWriteDescriptorSet writes[9] = {};
    for(int k = 0; k < 9; ++k) {
        infos[k].sampler = probeTexSampler(&gProbe);
        infos[k].imageView = probeTexView(&gProbe, (uint32_t)k);
        infos[k].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[k].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[k].dstSet = GN_Vk.deferredLightDescriptorSet;
        writes[k].dstBinding = (uint32_t)(15 + k);
        writes[k].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[k].descriptorCount = 1;
        writes[k].pImageInfo = &infos[k];
    }
    vkUpdateDescriptorSets(GN_Vk.device, 9, writes, 0, 0);
}

// 读取当前探针权重（0=关；weight@32，偏移由引擎契约给）。
float probeWeight() {
    float weight = 0.0f;
    probeTexUboRead(&gProbe, 32, &weight, sizeof(float));
    return weight;
}

} // namespace

void init3DProbes() {
    if(probeTexView(&gProbe, 0) != VK_NULL_HANDLE) return; // 幂等
    GN3d::sPROBE_GRID_DESC desc;
    desc.aOrigin = {0.0f, 0.0f, 0.0f};
    desc.aSpacing = 2.0f;
    desc.aCountX = PROBE_COUNT_X;
    desc.aCountY = PROBE_COUNT_Y;
    desc.aCountZ = PROBE_COUNT_Z;
    if(!sProbeGrid.Init(desc)) return;
    float sh9[9][4];
    readEnvironmentSh(sh9);
    for(uint32_t i = 0; i < sProbeGrid.GetProbeCount(); ++i) {
        if(!sProbeGrid.SetProbeSh(i, sh9)) return;
    }
    GN3d::sPROBE_UBO ubo = GN3d::makeDefaultProbeUbo();
    ubo.origin[0] = 0.0f;
    ubo.origin[1] = 0.0f;
    ubo.origin[2] = 0.0f;
    ubo.spacingCounts[0] = 2.0f;
    ubo.spacingCounts[1] = (float)PROBE_COUNT_X;
    ubo.spacingCounts[2] = (float)PROBE_COUNT_Y;
    ubo.spacingCounts[3] = (float)PROBE_COUNT_Z;
    ubo.weight[0] = 0.0f; // 默认关
    if(!probeTexInit(&gProbe, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.graphicsQueue,
                     GN_Vk.commandPool, (uint32_t)sizeof(ubo), &ubo)) {
        fprintf(stderr, "[GN_Vk] 警告: 探针资源初始化失败（G5b-2）\n");
        return;
    }
    if(!uploadProbeTextures()) {
        fprintf(stderr, "[GN_Vk] 警告: 探针纹理上传失败（G5b-2）\n");
        return;
    }
    writeProbeDescriptors();
}

void destroy3DProbes() {
    probeTexDestroy(&gProbe);
}

void GN_VkSetProbeWeight(float weight) {
    if(!(weight >= 0.0f)) weight = 0.0f; // NaN/负数 → 关
    if(weight > 1.0f) weight = 1.0f;
    probeTexUboWrite(&gProbe, 32, &weight, sizeof(float));
}

// 每帧最多 2 个探针向当前环境 SH9 混合（alpha=0.15）；weight=0 或无变化时不上传。
void GN_VkUpdateProbes() {
    if(!sProbeGrid.IsValid()) return;
    if(probeWeight() <= 0.0f) return;
    float sh9[9][4];
    readEnvironmentSh(sh9);
    bool changed = false;
    for(int n = 0; n < 2; ++n) {
        const uint32_t index = GN_Vk.probeCursor % sProbeGrid.GetProbeCount();
        ++GN_Vk.probeCursor;
        if(sProbeGrid.BlendProbeSh(index, sh9, 0.15f)) changed = true;
    }
    if(changed) uploadProbeTextures();
}

} // namespace GNg
