#ifndef _GN_VK_H_
#define _GN_VK_H_
// GN_Vk.h — Vulkan 后端**内部头**（ENGINE_BUSINESS_SPLIT_PLAN S2）。
//
// 是什么：公共 API（GN_VkApi.h）+ GN_VkContext 全局状态 + 测试钩子。
// 给谁用：仅引擎内部（src/）与引擎验证（tests/ 白盒验收）。
// 边界：业务层（examples/）不得 include 本头——只要公共 API 请用 GN_VkApi.h（或 GN.h）。
// 2026-11-30 S2：公共声明移入 GN_VkApi.h；本头只剩内部状态与钩子。
#include "GN_VkApi.h"

namespace GNg {
// 内部全局状态（依赖 vkImageTypes.inc 的类型，已由 GN_VkApi.h 提供）。
#include "vkContext.inc"
} // namespace GNg
// 测试钩子（自带 namespace；依赖 api3d 的 sFRAME_3D_SCOPE）。
#include "vkTestHooks.inc"
#endif // _GN_VK_H_
