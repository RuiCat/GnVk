// vkProbeTex.h — V1 只依赖 vk 层：SH9 探针 9 张 3D 纹理 + probe UBO 资源核心。
// VK_LAYER_SPLIT B4-b：自根层 vkProbe.cpp 参数化，6 个 probe* 资源字段迁出引擎上下文
// （probeCursor 属算法状态，留引擎侧）。探针网格 CPU 逻辑（cPROBE_GRID/packProbeTextures）、
// float→half、GI SH9 读取、延迟描述符 14..23 接线留绑定层。
#ifndef GN_VK_PROBE_TEX_H
#define GN_VK_PROBE_TEX_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkUboBuf.h"

namespace GNg {

const uint32_t PROBE_TEXTURE_COUNT = 9;
const uint32_t PROBE_COUNT_X = 8;
const uint32_t PROBE_COUNT_Y = 4;
const uint32_t PROBE_COUNT_Z = 8;
const uint32_t PROBE_TEXELS = PROBE_COUNT_X * PROBE_COUNT_Y * PROBE_COUNT_Z; // 256
const uint32_t PROBE_FLOATS_PER_IMAGE = PROBE_TEXELS * 4u;                   // 1024

struct sProbeTex {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkQueue aQueue = VK_NULL_HANDLE;
    VkCommandPool aCmdPool = VK_NULL_HANDLE;
    VkImage aImages[PROBE_TEXTURE_COUNT] = {};
    VkDeviceMemory aMemories[PROBE_TEXTURE_COUNT] = {};
    VkImageView aViews[PROBE_TEXTURE_COUNT] = {};
    VkSampler aSampler = VK_NULL_HANDLE;
    sUboBuf aUbo; // V0 原语：probe UBO（持久映射，weight@32 由绑定层按偏移读写）
};

// 创建采样器 + UBO（写入默认字节）+ 9 张 3D 纹理（RGBA16F 8×4×8）。
bool probeTexInit(sProbeTex *st, VkDevice device, VkPhysicalDevice physical,
                  VkQueue queue, VkCommandPool cmdPool, uint32_t uboSize, const void *defaultUbo);
// 整网格上传：halves = 9×1024 个 half（布局来自绑定层 packProbeTextures）。
bool probeTexUploadHalves(sProbeTex *st, const uint16_t *halves, uint32_t halfCount);
void probeTexDestroy(sProbeTex *st);
// UBO 字段级读写（偏移由绑定层按引擎契约给）。
void probeTexUboRead(const sProbeTex *st, uint32_t offset, void *out, uint32_t size);
void probeTexUboWrite(sProbeTex *st, uint32_t offset, const void *data, uint32_t size);
VkImageView probeTexView(const sProbeTex *st, uint32_t k);
VkSampler probeTexSampler(const sProbeTex *st);
VkBuffer probeTexUboBuffer(const sProbeTex *st);

} // namespace GNg

#endif // GN_VK_PROBE_TEX_H
