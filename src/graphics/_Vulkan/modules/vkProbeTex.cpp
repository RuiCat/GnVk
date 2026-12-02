// vkProbeTex.cpp — V1 探针纹理资源核心（move-only 自根层 vkProbe.cpp 的资源/上传段）。
#include "vkProbeTex.h"
#include "vkMemUtil.h"  // V0：内存类型/缓冲创建
#include "vkOnceCmd.h"  // V0：一次性命令

#include <cstdio>
#include <cstring>

namespace GNg {
namespace {

bool createProbeImages(sProbeTex *st) {
    for(uint32_t k = 0; k < PROBE_TEXTURE_COUNT; ++k) {
        VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ii.imageType = VK_IMAGE_TYPE_3D;
        ii.extent = {PROBE_COUNT_X, PROBE_COUNT_Y, PROBE_COUNT_Z};
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if(vkCreateImage(st->aDevice, &ii, 0, &st->aImages[k]) != VK_SUCCESS) return false;
        VkMemoryRequirements mr;
        vkGetImageMemoryRequirements(st->aDevice, st->aImages[k], &mr);
        VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = vkMemFindType(st->aPhysical, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(vkAllocateMemory(st->aDevice, &mai, 0, &st->aMemories[k]) != VK_SUCCESS) {
            return false;
        }
        vkBindImageMemory(st->aDevice, st->aImages[k], st->aMemories[k], 0);
        VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = st->aImages[k];
        vi.viewType = VK_IMAGE_VIEW_TYPE_3D;
        vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        if(vkCreateImageView(st->aDevice, &vi, 0, &st->aViews[k]) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}

bool createProbeSampler(sProbeTex *st) {
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(st->aDevice, &sci, 0, &st->aSampler) == VK_SUCCESS;
}

} // namespace

bool probeTexInit(sProbeTex *st, VkDevice device, VkPhysicalDevice physical,
                  VkQueue queue, VkCommandPool cmdPool, uint32_t uboSize, const void *defaultUbo) {
    if(!st || device == VK_NULL_HANDLE) return false;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aQueue = queue;
    st->aCmdPool = cmdPool;
    if(!createProbeSampler(st)) return false;
    if(!uboBufCreate(&st->aUbo, device, physical, uboSize)) return false;
    if(defaultUbo) uboBufWrite(&st->aUbo, defaultUbo, uboSize);
    return createProbeImages(st);
}

bool probeTexUploadHalves(sProbeTex *st, const uint16_t *halves, uint32_t halfCount) {
    if(!st || !halves || st->aDevice == VK_NULL_HANDLE) return false;
    if(halfCount != PROBE_TEXTURE_COUNT * PROBE_FLOATS_PER_IMAGE) return false;
    const VkDeviceSize bytes = (VkDeviceSize)halfCount * 2;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    vkMemCreateBuffer(st->aDevice, st->aPhysical, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &staging, &stagingMem);
    if(staging == VK_NULL_HANDLE) return false;
    void *mapped = nullptr;
    vkMapMemory(st->aDevice, stagingMem, 0, bytes, 0, &mapped);
    std::memcpy(mapped, halves, (size_t)bytes);
    vkUnmapMemory(st->aDevice, stagingMem);

    VkCommandBuffer cb = beginOnceCommandEx(st->aDevice, st->aCmdPool);
    for(uint32_t k = 0; k < PROBE_TEXTURE_COUNT; ++k) {
        VkImageMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = st->aImages[k];
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, 0, 0, 0, 1, &b);
        VkBufferImageCopy region = {};
        region.bufferOffset = (VkDeviceSize)k * PROBE_FLOATS_PER_IMAGE * 2u;
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = {PROBE_COUNT_X, PROBE_COUNT_Y, PROBE_COUNT_Z};
        vkCmdCopyBufferToImage(cb, staging, st->aImages[k],
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, 0, 0, 0, 1, &b);
    }
    const bool ok = submitOnceCommandEx(st->aDevice, st->aQueue, st->aCmdPool, cb);
    vkDestroyBuffer(st->aDevice, staging, 0);
    vkFreeMemory(st->aDevice, stagingMem, 0);
    return ok;
}

void probeTexDestroy(sProbeTex *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    for(uint32_t k = 0; k < PROBE_TEXTURE_COUNT; ++k) {
        if(st->aViews[k]) vkDestroyImageView(st->aDevice, st->aViews[k], 0);
        if(st->aImages[k]) vkDestroyImage(st->aDevice, st->aImages[k], 0);
        if(st->aMemories[k]) vkFreeMemory(st->aDevice, st->aMemories[k], 0);
        st->aViews[k] = VK_NULL_HANDLE;
        st->aImages[k] = VK_NULL_HANDLE;
        st->aMemories[k] = VK_NULL_HANDLE;
    }
    if(st->aSampler) vkDestroySampler(st->aDevice, st->aSampler, 0);
    st->aSampler = VK_NULL_HANDLE;
    uboBufDestroy(&st->aUbo);
}

void probeTexUboRead(const sProbeTex *st, uint32_t offset, void *out, uint32_t size) {
    if(!st || !out || !st->aUbo.aMapped || offset + size > st->aUbo.aSize) return;
    std::memcpy(out, (const char *)st->aUbo.aMapped + offset, size);
}

void probeTexUboWrite(sProbeTex *st, uint32_t offset, const void *data, uint32_t size) {
    if(!st || !data || !st->aUbo.aMapped || offset + size > st->aUbo.aSize) return;
    std::memcpy((char *)st->aUbo.aMapped + offset, data, size);
}

VkImageView probeTexView(const sProbeTex *st, uint32_t k) {
    return (st && k < PROBE_TEXTURE_COUNT) ? st->aViews[k] : VK_NULL_HANDLE;
}
VkSampler probeTexSampler(const sProbeTex *st) { return st ? st->aSampler : VK_NULL_HANDLE; }
VkBuffer probeTexUboBuffer(const sProbeTex *st) { return st ? st->aUbo.aBuffer : VK_NULL_HANDLE; }

} // namespace GNg
