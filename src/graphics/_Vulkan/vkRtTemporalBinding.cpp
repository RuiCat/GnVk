// vkRtTemporalBinding.cpp — vkRtTemporal 的引擎绑定层（V2 交叉层）。
// 核心实现设备参数化、在 modules/vkRtTemporal.cpp（V1，只依赖 Vulkan）；
// 本文件只做「GN_Vk 全局设备 → 核心 API」的薄绑定，引擎级 API 声明在 vkApi3d.inc。
#include <GN.h>
#include "GN_Vk.h"
#include "vkRtTemporal.h"

namespace GNg {

// ── 引擎级 API（绑定 GN_Vk 设备）──
namespace {
sRtTemporal gRtTemporal;
}

bool GN_VkRtTemporalCreate(int width, int height) {
    if(GN_Vk.device == VK_NULL_HANDLE) return false;
    if(gRtTemporal.aReady) return true;
    return rtTemporalCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &gRtTemporal);
}
void GN_VkRtTemporalSetInputs(VkBuffer curColor, VkBuffer curWorld, VkBuffer histColor,
                              VkBuffer histDepth, VkBuffer outColor, VkBuffer outDepth) {
    rtTemporalSetInputs(&gRtTemporal, curColor, curWorld, histColor, histDepth, outColor, outDepth);
}
void GN_VkRtTemporalSetParams(const sRtTemporalParams *params) {
    rtTemporalSetParams(&gRtTemporal, params);
}
void GN_VkRtTemporalRecord(VkCommandBuffer cb) {
    rtTemporalRecord(cb, &gRtTemporal);
}
bool GN_VkRtTemporalReady() {
    return gRtTemporal.aReady;
}
void GN_VkRtTemporalDestroy() {
    rtTemporalDestroy(&gRtTemporal);
}

} // namespace GNg
