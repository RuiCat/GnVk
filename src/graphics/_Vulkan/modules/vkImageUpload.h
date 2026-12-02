// vkImageUpload.h — V1 只依赖 vk 层：持久图像上传缓存（设备/队列参数化）。
// VK_LAYER_SPLIT B1：自根层 vkImageUpload.cpp 参数化而来；复用一条 host-visible
// staging buffer + 专用 command buffer + fence，避免每次上传都分配驱动对象。
// 同步语义不变（submit+wait）。引擎全局句柄绑定见根层 vkImageUploadBinding.cpp。
#ifndef GN_VK_IMAGE_UPLOAD_H
#define GN_VK_IMAGE_UPLOAD_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

struct sImageUploader {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkQueue aQueue = VK_NULL_HANDLE;
    uint32_t aQueueFamily = 0;
    VkBuffer aStaging = VK_NULL_HANDLE;
    VkDeviceMemory aStagingMem = VK_NULL_HANDLE;
    VkDeviceSize aStagingSize = 0;
    unsigned char *aMapped = nullptr;
    VkCommandPool aPool = VK_NULL_HANDLE;
    VkCommandBuffer aCmd = VK_NULL_HANDLE;
    VkFence aFence = VK_NULL_HANDLE;
};

// 记录句柄（不创建驱动对象；惰性创建在 Begin 里）。重复调用安全（先 Destroy 旧资源）。
void imageUploaderInit(sImageUploader *st, VkDevice device, VkPhysicalDevice physical,
                       VkQueue queue, uint32_t queueFamily);
// 确保持久对象与 >= bytes 的 staging 就绪，返回映射指针；失败返回 nullptr。
unsigned char *imageUploaderBegin(sImageUploader *st, VkDeviceSize bytes);
// 录制 barrier→copy→barrier 并提交等待；成功返回 true。
bool imageUploaderEnd(sImageUploader *st, VkImage image, uint32_t width, uint32_t height,
                      int32_t offsetX, int32_t offsetY, bool fromUndefined);
// 释放全部驱动对象并清零（可重复调用）。
void imageUploaderDestroy(sImageUploader *st);

} // namespace GNg

#endif // GN_VK_IMAGE_UPLOAD_H
