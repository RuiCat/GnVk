// vkRtDenoiseBinding.cpp — vkRtDenoise 的引擎绑定层（V2 交叉层）。
// 核心实现设备参数化、在 modules/vkRtDenoise.cpp（V1，只依赖 Vulkan）；
// 本文件只做「GN_Vk 全局设备 → 核心 API」的薄绑定，引擎级 API 声明在 vkApi3d.inc。
#include <GN.h>
#include "GN_Vk.h"
#include "vkRtDenoise.h"

namespace GNg {

// ── 引擎级 API（绑定 GN_Vk 设备）：供引擎通用 RT-GI  post-trace 去噪调用 ──
// 与设备参数化核心共用同一实现；Cornell 预览用核心 API（独立设备），引擎用这组全局 API。
namespace {
sRtDenoise gRtDenoise;
}

bool GN_VkRtDenoiseCreate(int width, int height) {
    if(GN_Vk.device == VK_NULL_HANDLE) return false;
    if(gRtDenoise.aReady) return true;
    return rtDenoiseCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &gRtDenoise);
}

void GN_VkRtDenoiseSetInputs(VkBuffer inColor, VkBuffer inDepth, VkBuffer outPixels) {
    rtDenoiseSetInputs(&gRtDenoise, inColor, inDepth, outPixels);
}

void GN_VkRtDenoiseRecord(VkCommandBuffer cb, int iterations, float sigmaL, float sigmaZ,
                          float varScale) {
    rtDenoiseRecord(cb, &gRtDenoise, iterations, sigmaL, sigmaZ, varScale);
}

bool GN_VkRtDenoiseReady() {
    return gRtDenoise.aReady;
}

void GN_VkRtDenoiseDestroy() {
    rtDenoiseDestroy(&gRtDenoise);
}

} // namespace GNg
