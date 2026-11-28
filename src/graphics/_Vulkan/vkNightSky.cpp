// vkNightSky.cpp — 夜空层（SKY_PIPELINE_PLAN P2–P4）：星图 cubemap + NightSky UBO。
//
// 契约（GN_Vk.h sNIGHT_SKY_PARAMS / assets/shaders/skyNight.glsl）：
//   * 星图在 init3DNightSky 由 CPU 烘焙（starCatalog::bakeStarCubemap，512²×6 RGBA32F，
//     赤道系：X=春分点 Y=RA6h Z=北天极），staging 上传，无 mip（星点要锐利）。
//   * 天空盒描述符 binding 4 = 星图 samplerCube、binding 5 = NightSky UBO（160 B）；
//     环境烘焙复用同一天空 shader ⇒ 6 个 envBake 描述符集同步补写 4/5。
//   * GN_VkSetNightSky 写持久映射 UBO；默认 nightVis=0/enable=0 ⇒ 零贡献（回归守卫）。
//   * 资源失败只告警（GN_VkNightSkyReady()=false），不影响既有渲染。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "../starCatalog.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {

namespace {
const int kStarMapSize = 512; // 512²×6×16 B = 24 MB（RGBA32F）；暗星 splat σ=1.1px 防走样
} // namespace

void init3DNightSky() {
    if(!GN_Vk.device || !GN_Vk.skyboxDescriptorSet) return;

    // ── CPU 烘焙星图 ──
    std::vector<float> rgba;
    if(!GN3d::bakeStarCubemap(kStarMapSize, rgba)) {
        fprintf(stderr, "[GN_Vk] 警告: 星图烘焙失败（夜空层不可用）\n");
        return;
    }
    const VkDeviceSize totalSize = (VkDeviceSize)rgba.size() * sizeof(float);

    // ── cubemap image（RGBA32F，6 层 1 mip）──
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {(uint32_t)kStarMapSize, (uint32_t)kStarMapSize, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 6;
    ii.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    if(vkCreateImage(GN_Vk.device, &ii, 0, &GN_Vk.nightStarImage) != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 警告: 星图 image 创建失败（RGBA32F cubemap 不支持？）\n");
        return;
    }
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(GN_Vk.device, GN_Vk.nightStarImage, &mr);
    VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(vkAllocateMemory(GN_Vk.device, &mai, 0, &GN_Vk.nightStarMemory) != VK_SUCCESS ||
       vkBindImageMemory(GN_Vk.device, GN_Vk.nightStarImage, GN_Vk.nightStarMemory, 0) != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 警告: 星图显存分配失败\n");
        shutdown3DNightSky();
        return;
    }
    VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = GN_Vk.nightStarImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    vi.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 6;
    vkCreateImageView(GN_Vk.device, &vi, 0, &GN_Vk.nightStarView);
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.0f;
    vkCreateSampler(GN_Vk.device, &sci, 0, &GN_Vk.nightStarSampler);

    // ── staging 上传 ──
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    CreateBuf(totalSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              staging, stagingMem);
    if(staging == VK_NULL_HANDLE) { shutdown3DNightSky(); return; }
    void *d = nullptr;
    vkMapMemory(GN_Vk.device, stagingMem, 0, totalSize, 0, &d);
    memcpy(d, rgba.data(), (size_t)totalSize);
    vkUnmapMemory(GN_Vk.device, stagingMem);

    VkCommandBuffer cb = beginOnceCommand();
    VkImageMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = GN_Vk.nightStarImage;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 6;
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, 0, 0, 0, 1, &b);
    VkBufferImageCopy regions[6] = {};
    const VkDeviceSize faceSize = (VkDeviceSize)kStarMapSize * kStarMapSize * 16;
    for(int f = 0; f < 6; ++f) {
        regions[f].bufferOffset = (VkDeviceSize)f * faceSize;
        regions[f].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[f].imageSubresource.mipLevel = 0;
        regions[f].imageSubresource.baseArrayLayer = (uint32_t)f;
        regions[f].imageSubresource.layerCount = 1;
        regions[f].imageExtent = {(uint32_t)kStarMapSize, (uint32_t)kStarMapSize, 1};
    }
    vkCmdCopyBufferToImage(cb, staging, GN_Vk.nightStarImage,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 6, regions);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, 0, 0, 0, 1, &b);
    submitOnceCommand(cb);
    vkDestroyBuffer(GN_Vk.device, staging, 0);
    vkFreeMemory(GN_Vk.device, stagingMem, 0);

    // ── NightSky UBO（160 B，持久映射）──
    CreateBuf(sizeof(sNIGHT_SKY_PARAMS), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              GN_Vk.nightSkyUBOBuffer, GN_Vk.nightSkyUBOMemory);
    if(GN_Vk.nightSkyUBOBuffer == VK_NULL_HANDLE) { shutdown3DNightSky(); return; }
    vkMapMemory(GN_Vk.device, GN_Vk.nightSkyUBOMemory, 0, sizeof(sNIGHT_SKY_PARAMS), 0,
                &GN_Vk.nightSkyUBOMapped);
    sNIGHT_SKY_PARAMS defaults;
    memcpy(GN_Vk.nightSkyUBOMapped, &defaults, sizeof(defaults));

    // ── 描述符：天空盒 4/5 + 环境烘焙 6 面 4/5（同一 shader 同一孔径）──
    VkDescriptorImageInfo starInfo = {GN_Vk.nightStarSampler, GN_Vk.nightStarView,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo uboInfo = {GN_Vk.nightSkyUBOBuffer, 0, sizeof(sNIGHT_SKY_PARAMS)};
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
    GN_Vk.nightSkyReady = true;
}

void shutdown3DNightSky() {
    if(!GN_Vk.device) return;
    if(GN_Vk.nightSkyUBOMapped) {
        vkUnmapMemory(GN_Vk.device, GN_Vk.nightSkyUBOMemory);
        GN_Vk.nightSkyUBOMapped = nullptr;
    }
    if(GN_Vk.nightSkyUBOBuffer) {
        vkDestroyBuffer(GN_Vk.device, GN_Vk.nightSkyUBOBuffer, 0);
        GN_Vk.nightSkyUBOBuffer = VK_NULL_HANDLE;
    }
    if(GN_Vk.nightSkyUBOMemory) {
        vkFreeMemory(GN_Vk.device, GN_Vk.nightSkyUBOMemory, 0);
        GN_Vk.nightSkyUBOMemory = VK_NULL_HANDLE;
    }
    if(GN_Vk.nightStarSampler) {
        vkDestroySampler(GN_Vk.device, GN_Vk.nightStarSampler, 0);
        GN_Vk.nightStarSampler = VK_NULL_HANDLE;
    }
    if(GN_Vk.nightStarView) {
        vkDestroyImageView(GN_Vk.device, GN_Vk.nightStarView, 0);
        GN_Vk.nightStarView = VK_NULL_HANDLE;
    }
    if(GN_Vk.nightStarImage) {
        vkDestroyImage(GN_Vk.device, GN_Vk.nightStarImage, 0);
        GN_Vk.nightStarImage = VK_NULL_HANDLE;
    }
    if(GN_Vk.nightStarMemory) {
        vkFreeMemory(GN_Vk.device, GN_Vk.nightStarMemory, 0);
        GN_Vk.nightStarMemory = VK_NULL_HANDLE;
    }
    GN_Vk.nightSkyReady = false;
}

bool GN_VkNightSkyReady() { return GN_Vk.nightSkyReady; }

void GN_VkSetNightSky(const sNIGHT_SKY_PARAMS &params) {
    if(!GN_Vk.nightSkyReady || !GN_Vk.nightSkyUBOMapped) return;
    memcpy(GN_Vk.nightSkyUBOMapped, &params, sizeof(params));
}

} // namespace GNg
