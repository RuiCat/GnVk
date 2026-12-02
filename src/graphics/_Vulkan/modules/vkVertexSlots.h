// vkVertexSlots.h — V1 只依赖 vk 层：按帧奇偶×帧内序号轮转的动态顶点缓冲槽环。
// VK_LAYER_SPLIT B3-3：自 vkDecal/vkPrecipitation 两份逐字相同的槽位逻辑抽公共（去重）。
// 4 槽 =（frame % 2）× 2；容量不足按 2× 扩容，旧缓冲在新缓冲创建成功后才释放。
#ifndef GN_VK_VERTEX_SLOTS_H
#define GN_VK_VERTEX_SLOTS_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

struct sVertexSlot {
    VkBuffer aBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aMemory = VK_NULL_HANDLE;
    uint32_t aCapacity = 0; // 顶点个数（非字节）
};

struct sVertexSlots {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    sVertexSlot aSlots[4];
    uint32_t aSlotFrame = 0xFFFFFFFFu;
    uint32_t aCallInFrame = 0;
    uint32_t aCurrent = 0;
    uint32_t aStride = 0;
    uint32_t aInitialCapacity = 512;
};

void vertexSlotsInit(sVertexSlots *st, VkDevice device, VkPhysicalDevice physical,
                     uint32_t stride, uint32_t initialCapacity);
// 释放全部槽位缓冲并复位帧状态（可重复调用）。
void vertexSlotsDestroy(sVertexSlots *st);
// 取本帧槽位 → 确保容量 → 映射 vertexCount*stride 字节；失败返回 nullptr（保留旧缓冲）。
void *vertexSlotsAcquireMapped(sVertexSlots *st, uint32_t frameIndex, uint32_t vertexCount);
// 解映射当前槽位。
void vertexSlotsReleaseMapped(sVertexSlots *st);
VkBuffer vertexSlotsCurrentBuffer(const sVertexSlots *st);

} // namespace GNg

#endif // GN_VK_VERTEX_SLOTS_H
