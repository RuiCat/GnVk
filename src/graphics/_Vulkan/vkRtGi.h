// src/graphics/_Vulkan/vkRtGi.h — 引擎通用 RT-GI 链路组装（trace + 时域 + 空域）。
//
// 把三个引擎模块串成完整区域时间平均光追 GI：
//   gn_rt_trace.comp（ray query 引擎 TLAS）→ GN_VkRtTemporal（时域累积）
//   → GN_VkRtDenoise（空域 à-trous）→ RGBA8 输出。
// trace 需 VK_KHR_ray_query（真机）；lavapipe 无此能力时 Create 返回 false（优雅降级）。
// 时域/空域两半已在 lavapipe 独立验证（gpuCheck rt.temporal / Cornell 85x）。
#ifndef GN_VK_RT_GI_H
#define GN_VK_RT_GI_H

#include <vulkan/vulkan.h>

namespace GNg {

// 与 gn_rt_trace.comp 的 TraceParams（std140，7×vec4=112 B）逐字段一致。
struct sRtGiParams {
    float eye[4];
    float fwd[4];
    float right[4];
    float up[4];
    float cam[4];    // x=tanHalfFov, y=aspect, z=width, w=height
    float sunDir[4]; // xyz 指向太阳, w 强度
    float misc[4];   // x=sampleCount, y=frameSeed, z=bounces, w=skyIntensity
};

// 创建整条链路（trace 管线 + curColor/curWorld + history ping-pong + 输出 + 时域/空域模块）。
// rayQuerySupported=false 或场景未就绪时返回 false。
bool GN_VkRtGiCreate(int width, int height);
bool GN_VkRtGiReady();
// 绑定当前引擎 TLAS + 命中着色缓冲到 trace 描述符（场景重建后调用）。
void GN_VkRtGiSetScene();
// 录制整条链路到 cb：trace → 时域 → 空域。params 给相机/光照；内部维护上一帧相机
// 与 history 相位。temporalIterations/denoiseIterations 控制两半强度。
void GN_VkRtGiRender(VkCommandBuffer cb, const sRtGiParams *params, int denoiseIterations,
                     float sigmaL, float sigmaZ, float varScale);
// RGBA8 输出缓冲（uint[]，小端 R,G,B,A），供回读/上传显示。
VkBuffer GN_VkRtGiOutput();
void GN_VkRtGiDestroy();

} // namespace GNg
#endif // GN_VK_RT_GI_H
