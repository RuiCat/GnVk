// vkNightSky.cpp — V1 夜空资源核心（move-only 自根层 vkNightSky.cpp 的资源/上传段）。
// 星图 512²×6 RGBA32F、无 mip（星点锐利）；staging 上传走 V0 一次性命令原语。
#include "vkNightSky.h"
#include "vkMemUtil.h"   // V0：内存类型/缓冲创建
#include "vkOnceCmd.h"   // V0：一次性命令

#include <cstdio>
#include <cstring>

namespace GNg {

void nightSkyInit(sNightSky *st, VkDevice device, VkPhysicalDevice physical,
                  VkQueue queue, VkCommandPool cmdPool,
                  const float *rgba, uint32_t faceSize, uint32_t uboSize, const void *defaults) {
    if(!st || device == VK_NULL_HANDLE || !rgba || faceSize == 0) return;
    st->aDevice = device;
    const VkDeviceSize totalSize = (VkDeviceSize)faceSize * faceSize * 6 * 4 * sizeof(float);

    // ── cubemap image（RGBA32F，6 层 1 mip）──
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {faceSize, faceSize, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 6;
    ii.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    if(vkCreateImage(device, &ii, 0, &st->aStarImage) != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 警告: 星图 image 创建失败（RGBA32F cubemap 不支持？）\n");
        return;
    }
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(device, st->aStarImage, &mr);
    VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = vkMemFindType(physical, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(vkAllocateMemory(device, &mai, 0, &st->aStarMemory) != VK_SUCCESS ||
       vkBindImageMemory(device, st->aStarImage, st->aStarMemory, 0) != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 警告: 星图显存分配失败\n");
        nightSkyShutdown(st);
        return;
    }
    VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = st->aStarImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_CUBE;
    vi.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 6;
    vkCreateImageView(device, &vi, 0, &st->aStarView);
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = 0.0f;
    vkCreateSampler(device, &sci, 0, &st->aStarSampler);

    // ── staging 上传 ──
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    vkMemCreateBuffer(device, physical, totalSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &staging, &stagingMem);
    if(staging == VK_NULL_HANDLE) { nightSkyShutdown(st); return; }
    void *d = nullptr;
    vkMapMemory(device, stagingMem, 0, totalSize, 0, &d);
    memcpy(d, rgba, (size_t)totalSize);
    vkUnmapMemory(device, stagingMem);

    VkCommandBuffer cb = beginOnceCommandEx(device, cmdPool);
    VkImageMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = st->aStarImage;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 6;
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, 0, 0, 0, 1, &b);
    VkBufferImageCopy regions[6] = {};
    const VkDeviceSize faceBytes = (VkDeviceSize)faceSize * faceSize * 16;
    for(int f = 0; f < 6; ++f) {
        regions[f].bufferOffset = (VkDeviceSize)f * faceBytes;
        regions[f].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[f].imageSubresource.mipLevel = 0;
        regions[f].imageSubresource.baseArrayLayer = (uint32_t)f;
        regions[f].imageSubresource.layerCount = 1;
        regions[f].imageExtent = {faceSize, faceSize, 1};
    }
    vkCmdCopyBufferToImage(cb, staging, st->aStarImage,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 6, regions);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, 0, 0, 0, 1, &b);
    submitOnceCommandEx(device, queue, cmdPool, cb);
    vkDestroyBuffer(device, staging, 0);
    vkFreeMemory(device, stagingMem, 0);

    // ── NightSky UBO（持久映射，V0 uboBuf）──
    if(!uboBufCreate(&st->aUbo, device, physical, uboSize)) { nightSkyShutdown(st); return; }
    if(defaults) uboBufWrite(&st->aUbo, defaults, uboSize);
    st->aReady = true;
}

void nightSkyShutdown(sNightSky *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    uboBufDestroy(&st->aUbo);
    if(st->aStarSampler) vkDestroySampler(st->aDevice, st->aStarSampler, 0);
    if(st->aStarView) vkDestroyImageView(st->aDevice, st->aStarView, 0);
    if(st->aStarImage) vkDestroyImage(st->aDevice, st->aStarImage, 0);
    if(st->aStarMemory) vkFreeMemory(st->aDevice, st->aStarMemory, 0);
    st->aStarSampler = VK_NULL_HANDLE;
    st->aStarView = VK_NULL_HANDLE;
    st->aStarImage = VK_NULL_HANDLE;
    st->aStarMemory = VK_NULL_HANDLE;
    st->aReady = false;
}

void nightSkyWrite(sNightSky *st, const void *params, uint32_t size) {
    if(!st || !st->aReady) return;
    uboBufWrite(&st->aUbo, params, size);
}

bool nightSkyReady(const sNightSky *st) { return st && st->aReady; }
VkImageView nightSkyStarView(const sNightSky *st) { return st ? st->aStarView : VK_NULL_HANDLE; }
VkSampler nightSkyStarSampler(const sNightSky *st) { return st ? st->aStarSampler : VK_NULL_HANDLE; }
VkBuffer nightSkyUboBuffer(const sNightSky *st) { return st ? st->aUbo.aBuffer : VK_NULL_HANDLE; }

} // namespace GNg
