// src/graphics/_Vulkan/vkRtTemporal.h — 引擎通用时域累积（区域时间平均的时域半）
//
// 从 Cornell RT 预览抽进引擎的设备参数化模块：相机/物体运动重投影 + 深度校验 +
// 历史邻域钳制 + running-mean/EMA。输出 vec4(rgb+count)+float depth，与 vkRtDenoise
// 输入对齐，可串接成完整时空管线。时域+空域两模块即引擎 RT-GI 的去噪后端。
#ifndef GN_VK_RT_TEMPORAL_H
#define GN_VK_RT_TEMPORAL_H

#include <vulkan/vulkan.h>

namespace GNg {

// 与 gn_rt_temporal.comp 的 TemporalParams（std140，12×vec4=192 B）逐字段一致。
struct sRtTemporalParams {
    float eye[4];
    float fwd[4];
    float right[4];
    float up[4];
    float prevEye[4];
    float prevFwd[4];
    float prevRight[4];
    float prevUp[4];
    float cam[4];   // x=tanHalfFov, y=aspect, z=width, w=height
    float flags[4]; // x=historyValid, y=moving(EMA), z=clampEnable, w=保留
    float dynSphere[4];     // xyz 当前球心, w 半径
    float dynSpherePrev[4]; // xyz 上一帧球心, w 启用
};

struct sRtTemporal {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    int aWidth = 0;
    int aHeight = 0;
    VkShaderModule aShader = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    VkDescriptorSet aSet = VK_NULL_HANDLE;
    VkBuffer aUbo = VK_NULL_HANDLE;
    VkDeviceMemory aUboMem = VK_NULL_HANDLE;
    void *aUboMapped = nullptr;
    bool aReady = false;
};

bool rtTemporalCreate(VkDevice device, VkPhysicalDevice physical, int width, int height,
                      sRtTemporal *out);
void rtTemporalDestroy(sRtTemporal *state);
// 主机侧绑定 6 个缓冲（录制前调用，避 VUID-03047）。
void rtTemporalSetInputs(sRtTemporal *state, VkBuffer curColor, VkBuffer curWorld,
                         VkBuffer histColor, VkBuffer histDepth, VkBuffer outColor,
                         VkBuffer outDepth);
// 上传相机/标志参数到 UBO（持久映射）。
void rtTemporalSetParams(sRtTemporal *state, const sRtTemporalParams *params);
// 录制单次 dispatch（调用方负责前后屏障）。
void rtTemporalRecord(VkCommandBuffer cb, sRtTemporal *state);

} // namespace GNg
#endif // GN_VK_RT_TEMPORAL_H
