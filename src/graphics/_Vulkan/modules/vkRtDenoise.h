// src/graphics/_Vulkan/vkRtDenoise.h — 引擎通用 à-trous 空域滤波（区域时间平均的空域半）
//
// 从 Cornell 预览抽进引擎的可复用模块：设备参数化（不依赖 GN_Vk 全局），引擎 RT-GI
// 与 Cornell 预览共用同一实现。时域累积由上游（RT/SSGI）完成；本模块只做空域 à-trous
// cross-bilateral（深度+亮度边缘停止、局部方差自适应核宽），末迭代 tonemap 写显示像素。
// 滤波本身不需要 ray-query，只读 color/depth storage buffer，软件渲染（lavapipe）可验。
#ifndef GN_VK_RT_DENOISE_H
#define GN_VK_RT_DENOISE_H

#include <vulkan/vulkan.h>

namespace GNg {

// 最大 à-trous 迭代数（步长 1/2/4/8/16）。
const int RT_DENOISE_MAX_ITERATIONS = 5;

struct sRtDenoise {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    int aWidth = 0;
    int aHeight = 0;
    VkShaderModule aShader = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    VkBuffer aScratch[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory aScratchMem[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSet aSets[RT_DENOISE_MAX_ITERATIONS] = {};
    bool aReady = false;
};

// 创建管线 + 2 个 ping-pong scratch + 每迭代 descriptor set。失败回滚并返回 false。
bool rtDenoiseCreate(VkDevice device, VkPhysicalDevice physical, int width, int height,
                     sRtDenoise *out);
void rtDenoiseDestroy(sRtDenoise *state);

// 主机侧绑定输入/输出缓冲到 5 个 descriptor set（必须在录制命令缓冲前调用，
// 避开 VUID-03047）。inColor=累积线性色(vec4[])，inDepth=视空间深度(float[])，
// outPixels=RGBA8 显示缓冲(uint[])。iter0 读 inColor，iter>0 读上一迭代 scratch。
void rtDenoiseSetInputs(sRtDenoise *state, VkBuffer inColor, VkBuffer inDepth, VkBuffer outPixels);

// 录制 N 次 à-trous dispatch（调用方负责前后屏障：上游写→滤波读、滤波写→下游读）。
// iterations 钳到 1..RT_DENOISE_MAX_ITERATIONS；sigma<=0 用默认。
void rtDenoiseRecord(VkCommandBuffer cb, sRtDenoise *state, int iterations, float sigmaL,
                     float sigmaZ, float varScale);

} // namespace GNg
#endif // GN_VK_RT_DENOISE_H
