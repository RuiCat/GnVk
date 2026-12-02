// vkImageUpload.cpp — V1 持久上传缓存核心（设备参数化，move-only 自根层同名文件）。
// 引擎绑定（GN_Vk 全局句柄 + initialized 守卫）在根层 vkImageUploadBinding.cpp。
#include "vkImageUpload.h"
#include "vkMemUtil.h" // V0：缓冲创建

namespace GNg {
namespace {

bool ensurePersistentObjects(sImageUploader *st) {
    if (st->aPool == VK_NULL_HANDLE) {
        VkCommandPoolCreateInfo cpci{}; cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci.queueFamilyIndex = st->aQueueFamily;
        if (vkCreateCommandPool(st->aDevice, &cpci, nullptr, &st->aPool) != VK_SUCCESS) {
            st->aPool = VK_NULL_HANDLE;
            return false;
        }
    }
    if (st->aCmd == VK_NULL_HANDLE) {
        VkCommandBufferAllocateInfo ai{}; ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = st->aPool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(st->aDevice, &ai, &st->aCmd) != VK_SUCCESS) {
            st->aCmd = VK_NULL_HANDLE;
            return false;
        }
    }
    if (st->aFence == VK_NULL_HANDLE) {
        VkFenceCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        if (vkCreateFence(st->aDevice, &fci, nullptr, &st->aFence) != VK_SUCCESS) {
            st->aFence = VK_NULL_HANDLE;
            return false;
        }
    }
    return true;
}

bool ensureStaging(sImageUploader *st, VkDeviceSize bytes) {
    if (st->aStaging != VK_NULL_HANDLE && st->aStagingSize >= bytes) return true;
    if (st->aMapped) {
        vkUnmapMemory(st->aDevice, st->aStagingMem);
        st->aMapped = nullptr;
    }
    if (st->aStaging != VK_NULL_HANDLE) {
        vkDestroyBuffer(st->aDevice, st->aStaging, nullptr);
        st->aStaging = VK_NULL_HANDLE;
    }
    if (st->aStagingMem != VK_NULL_HANDLE) {
        vkFreeMemory(st->aDevice, st->aStagingMem, nullptr);
        st->aStagingMem = VK_NULL_HANDLE;
    }
    st->aStagingSize = 0;
    vkMemCreateBuffer(st->aDevice, st->aPhysical, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &st->aStaging, &st->aStagingMem);
    if (st->aStaging == VK_NULL_HANDLE || st->aStagingMem == VK_NULL_HANDLE) return false;
    void *mapped = nullptr;
    if (vkMapMemory(st->aDevice, st->aStagingMem, 0, bytes, 0, &mapped) != VK_SUCCESS) {
        return false;
    }
    st->aMapped = static_cast<unsigned char *>(mapped);
    st->aStagingSize = bytes;
    return true;
}

} // namespace

void imageUploaderInit(sImageUploader *st, VkDevice device, VkPhysicalDevice physical,
                       VkQueue queue, uint32_t queueFamily) {
    if (!st) return;
    imageUploaderDestroy(st);
    st->aDevice = device;
    st->aPhysical = physical;
    st->aQueue = queue;
    st->aQueueFamily = queueFamily;
}

unsigned char *imageUploaderBegin(sImageUploader *st, VkDeviceSize bytes) {
    if (!st || st->aDevice == VK_NULL_HANDLE || bytes == 0) return nullptr;
    if (!ensurePersistentObjects(st) || !ensureStaging(st, bytes)) return nullptr;
    return st->aMapped;
}

bool imageUploaderEnd(sImageUploader *st, VkImage image, uint32_t width, uint32_t height,
                      int32_t offsetX, int32_t offsetY, bool fromUndefined) {
    if (!st || image == VK_NULL_HANDLE || st->aCmd == VK_NULL_HANDLE ||
        st->aFence == VK_NULL_HANDLE || st->aStaging == VK_NULL_HANDLE) {
        return false;
    }
    if (vkResetCommandBuffer(st->aCmd, 0) != VK_SUCCESS) return false;
    VkCommandBufferBeginInfo bi{}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(st->aCmd, &bi) != VK_SUCCESS) return false;

    VkImageMemoryBarrier toDst{}; toDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toDst.oldLayout = fromUndefined ? VK_IMAGE_LAYOUT_UNDEFINED
                                    : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = image;
    toDst.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toDst.subresourceRange.levelCount = 1;
    toDst.subresourceRange.layerCount = 1;
    toDst.srcAccessMask = fromUndefined ? 0 : VK_ACCESS_SHADER_READ_BIT;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(st->aCmd,
                         fromUndefined ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT
                                       : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

    VkBufferImageCopy region = {};
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = {offsetX, offsetY, 0};
    region.imageExtent = {width, height, 1};
    vkCmdCopyBufferToImage(st->aCmd, st->aStaging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                           &region);

    VkImageMemoryBarrier toShader{}; toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toShader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.image = image;
    toShader.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toShader.subresourceRange.levelCount = 1;
    toShader.subresourceRange.layerCount = 1;
    toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &toShader);
    if (vkEndCommandBuffer(st->aCmd) != VK_SUCCESS) return false;

    VkSubmitInfo si{}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &st->aCmd;
    if (vkResetFences(st->aDevice, 1, &st->aFence) != VK_SUCCESS) return false;
    if (vkQueueSubmit(st->aQueue, 1, &si, st->aFence) != VK_SUCCESS) return false;
    return vkWaitForFences(st->aDevice, 1, &st->aFence, VK_TRUE, UINT64_MAX) == VK_SUCCESS;
}

void imageUploaderDestroy(sImageUploader *st) {
    if (!st || st->aDevice == VK_NULL_HANDLE) return;
    if (st->aMapped) {
        vkUnmapMemory(st->aDevice, st->aStagingMem);
        st->aMapped = nullptr;
    }
    if (st->aFence != VK_NULL_HANDLE) {
        vkDestroyFence(st->aDevice, st->aFence, nullptr);
        st->aFence = VK_NULL_HANDLE;
    }
    if (st->aPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(st->aDevice, st->aPool, nullptr);
        st->aPool = VK_NULL_HANDLE;
        st->aCmd = VK_NULL_HANDLE;
    }
    if (st->aStaging != VK_NULL_HANDLE) {
        vkDestroyBuffer(st->aDevice, st->aStaging, nullptr);
        st->aStaging = VK_NULL_HANDLE;
    }
    if (st->aStagingMem != VK_NULL_HANDLE) {
        vkFreeMemory(st->aDevice, st->aStagingMem, nullptr);
        st->aStagingMem = VK_NULL_HANDLE;
    }
    st->aStagingSize = 0;
}

} // namespace GNg
