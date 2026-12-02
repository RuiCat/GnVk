// vkNightSky.h — V1 只依赖 vk 层：夜空星图 cubemap + NightSky UBO 资源核心。
// VK_LAYER_SPLIT B4-b：自根层 vkNightSky.cpp 参数化，8 个 nightStar*/nightSky* 字段迁出引擎上下文。
// 星图 CPU 烘焙（starCatalog）、天空盒/环境烘焙描述符接线、sNIGHT_SKY_PARAMS 契约留绑定层。
#ifndef GN_VK_NIGHT_SKY_H
#define GN_VK_NIGHT_SKY_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkUboBuf.h"

namespace GNg {

struct sNightSky {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkImage aStarImage = VK_NULL_HANDLE;
    VkDeviceMemory aStarMemory = VK_NULL_HANDLE;
    VkImageView aStarView = VK_NULL_HANDLE;
    VkSampler aStarSampler = VK_NULL_HANDLE;
    sUboBuf aUbo; // V0 原语：持久映射 NightSky UBO
    bool aReady = false;
};

// 由预烘焙 RGBA32F 数据（6 面，faceSize²×6×4 float）建 cubemap + staging 上传 + UBO。
// 失败只告警并回滚（aReady=false），不影响既有渲染。
void nightSkyInit(sNightSky *st, VkDevice device, VkPhysicalDevice physical,
                  VkQueue queue, VkCommandPool cmdPool,
                  const float *rgba, uint32_t faceSize, uint32_t uboSize, const void *defaults);
void nightSkyShutdown(sNightSky *st);
void nightSkyWrite(sNightSky *st, const void *params, uint32_t size);
bool nightSkyReady(const sNightSky *st);
VkImageView nightSkyStarView(const sNightSky *st);
VkSampler nightSkyStarSampler(const sNightSky *st);
VkBuffer nightSkyUboBuffer(const sNightSky *st);

} // namespace GNg

#endif // GN_VK_NIGHT_SKY_H
