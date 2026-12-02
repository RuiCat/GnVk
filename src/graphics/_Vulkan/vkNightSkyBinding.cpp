// vkNightSkyBinding.cpp — 夜空的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B4-b）。
// 核心在 modules/vkNightSky.cpp（V1，8 个 nightStar*/nightSky* 字段已迁出引擎上下文）；
// 本文件负责星图 CPU 烘焙（starCatalog）、天空盒 binding4/5 + 环境烘焙 6 面描述符接线、
// sNIGHT_SKY_PARAMS 契约。公开 API（GN_VkSetNightSky/GN_VkNightSkyReady）签名不变。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkNightSky.h"
#include "../starCatalog.h"

#include <cstdio>
#include <vector>

namespace GNg {
namespace {

sNightSky gNightSky;
const uint32_t kStarMapSize = 512; // 512²×6×16 B = 24 MB（RGBA32F）；暗星 splat σ=1.1px 防走样

} // namespace

void init3DNightSky() {
    if(!GN_Vk.device || !GN_Vk.skyboxDescriptorSet) return;

    // ── CPU 烘焙星图（引擎 starCatalog）──
    std::vector<float> rgba;
    if(!GN3d::bakeStarCubemap((int)kStarMapSize, rgba)) {
        fprintf(stderr, "[GN_Vk] 警告: 星图烘焙失败（夜空层不可用）\n");
        return;
    }
    sNIGHT_SKY_PARAMS defaults;
    nightSkyInit(&gNightSky, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.graphicsQueue,
                 GN_Vk.commandPool, rgba.data(), kStarMapSize,
                 (uint32_t)sizeof(sNIGHT_SKY_PARAMS), &defaults);
    if(!nightSkyReady(&gNightSky)) return;

    // ── 描述符：天空盒 4/5 + 环境烘焙 6 面 4/5（同一 shader 同一孔径）──
    VkDescriptorImageInfo starInfo = {nightSkyStarSampler(&gNightSky), nightSkyStarView(&gNightSky),
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo uboInfo = {nightSkyUboBuffer(&gNightSky), 0, sizeof(sNIGHT_SKY_PARAMS)};
    VkWriteDescriptorSet w[2]{};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstBinding = 4;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[0].descriptorCount = 1;
    w[0].pImageInfo = &starInfo;
    w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[1].dstBinding = 5;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[1].descriptorCount = 1;
    w[1].pBufferInfo = &uboInfo;
    w[0].dstSet = GN_Vk.skyboxDescriptorSet;
    w[1].dstSet = GN_Vk.skyboxDescriptorSet;
    vkUpdateDescriptorSets(GN_Vk.device, 2, w, 0, 0);
    for(int face = 0; face < 6; ++face) {
        if(GN_Vk.envBakeDescriptorSets[face] == VK_NULL_HANDLE) continue;
        w[0].dstSet = GN_Vk.envBakeDescriptorSets[face];
        w[1].dstSet = GN_Vk.envBakeDescriptorSets[face];
        vkUpdateDescriptorSets(GN_Vk.device, 2, w, 0, 0);
    }
}

void shutdown3DNightSky() {
    nightSkyShutdown(&gNightSky);
}

bool GN_VkNightSkyReady() { return nightSkyReady(&gNightSky); }

void GN_VkSetNightSky(const sNIGHT_SKY_PARAMS &params) {
    nightSkyWrite(&gNightSky, &params, (uint32_t)sizeof(params));
}

} // namespace GNg
