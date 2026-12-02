// vkUboBuf.h — V0 vk 底层：持久 host-visible UBO 缓冲（创建/映射/写入/销毁）。
// VK_LAYER_SPLIT B1-2：自 vkPostProcess.cpp 的 POST UBO 缓冲管理抽出的通用原语；
// 纯 Vulkan、设备参数化，不认任何引擎 UBO 契约（内容按裸字节写入）。
// 后续 GI/Fog 等持久 UBO 可复用（各自语义留在 V2 绑定层）。
#ifndef GN_VK_UBO_BUF_H
#define GN_VK_UBO_BUF_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

struct sUboBuf {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkBuffer aBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aMemory = VK_NULL_HANDLE;
    void *aMapped = nullptr;
    VkDeviceSize aSize = 0;
};

// 创建 UNIFORM 缓冲（HOST_VISIBLE|HOST_COHERENT）并整段映射；失败回滚并返回 false。
// 重复调用（已创建）直接返回 true。
bool uboBufCreate(sUboBuf *st, VkDevice device, VkPhysicalDevice physical, VkDeviceSize size);
// 把 size 字节写入映射区（size 超过容量或未映射时静默忽略）。
void uboBufWrite(sUboBuf *st, const void *data, VkDeviceSize size);
// 解映射 + 释放缓冲/内存并清零（可重复调用）。
void uboBufDestroy(sUboBuf *st);

} // namespace GNg

#endif // GN_VK_UBO_BUF_H
