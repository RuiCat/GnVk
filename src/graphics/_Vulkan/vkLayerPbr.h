#ifndef _VK_LAYER_PBR_H_
#define _VK_LAYER_PBR_H_
// vkLayerPbr.h — canonical 纹理 PBR 绘制闭环（Phase A1）。
#include <GN.h>
#include "GN_Vk.h"
namespace GNg {
// S2（ENGINE_BUSINESS_SPLIT_PLAN）：5 个绘制入口声明已移入公共面 vkApi3d.inc
//（经 GN_VkApi.h/GN_Vk.h 可见）；本头只留引擎内部生命周期函数。
void GN_VkLayerPbrShutdown();
// D0：帧首调用，重置材质槽游标（BeginFrame 已等上一帧 fence，复用安全）。
void GN_VkLayerPbrFrameReset();
// D5：IBL 重烘后刷新 canonical 环境绑定（envPrefilteredView 重建）。
void GN_VkLayerPbrRefreshEnv();
} // namespace GNg
#endif