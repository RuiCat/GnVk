#ifndef _GN_VK_API_H_
#define _GN_VK_API_H_
// GN_VkApi.h — Vulkan 后端**公共 API 面**（ENGINE_BUSINESS_SPLIT_PLAN S2）。
//
// 是什么：引擎级渲染 API 的声明 + 签名所需类型（sIMAGE/VkSkyParams/顶点与 UBO 契约）。
// 给谁用：业务层（examples/ 与未来游戏）经 GN.h 或直接 include 本头；
//         引擎内部另加 GN_Vk.h 取 GN_VkContext 全局状态与测试钩子。
// 边界：**不含** GN_VkContext（内部状态）、不含测试钩子；业务不得 include GN_Vk.h。
// 2026-11-30 自 GN_Vk.h 拆出（move-only：声明与类型零改动，仅新增 GN_VkGetSwapchainSize）。

// ═══════════════════════════════════════════════════════════
//  多光源 cube shadow（B2 扩展）
// ═══════════════════════════════════════════════════════════
// 一张 cube map 只能服务一盏灯（后渲染的会覆盖前面的），所以这里做成
// **cube array**：每盏灯占 6 层（CUBE_ARRAY 的每一"层"是一个完整立方图）。
// 采样用 `texture(samplerCubeArray, vec4(dir, lightIndex), 0.0)`。
//
// 上限取 4：每盏灯 6 × 1024² × 4 B ≈ 25 MB，4 盏 = 100 MB，已经不小。
// 超过 4 盏灯需要阴影时，超出的按"无阴影"处理（而不是静默复用别人的层 ——
// 那会让阴影出现在错误的灯上，比没有阴影更糟）。
#define GN_MAX_CUBE_SHADOW_LIGHTS 4
// 总层数 = 灯数 × 6
#define GN_CUBE_SHADOW_TOTAL_LAYERS (GN_MAX_CUBE_SHADOW_LIGHTS * 6)
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — Vulkan 后端 (替代 OpenGL/_Graphics)          ║
// ╚══════════════════════════════════════════════════════════╝
#include <vulkan/vulkan.h>
#include <GLFW/glfw3.h>
#include <cstring>
#include <cstdlib>
#include "GN_Pipeline.h" // P1b：管线缓存以值成员持有，需完整类型
#include "GN_Material.h" // P1c：材质实例（CPU 描述 + GPU 句柄槽）
#include "GN_3Dtexture.h" // P1c：纹理解码结果与 glTF sampler 参数
#include "GN_3DparticleGPU.h" // P9：GPU 粒子 SSBO 布局与绘制参数
#include "GN_3DclothGPU.h" // P9：GPU 布料 SSBO 布局与 CPU 回退
#include "GN_3Dparticle.h" // P11-S5：降水绘制直接消费 CPU 粒子池（GN3d::sPARTICLE）
#include "GN_3Ddecal.h" // P11-S6b：贴花渲染条目（GN3d::sDECAL_RENDER_ITEM）
#include "giParams.h" // G1a：sGI_UBO 契约（GN_VkSetGI 参数类型）
#include "GN_Environment.h" // G1b：环境光照预设（eENV_LIGHTING）
#include "postParams.h" // L1：sPOST_UBO 契约（GN_VkSetPost 参数类型）
#include "atmosphereParams.h" // L4：sATMOSPHERE_PARAMS 契约（GN_VkSetAtmosphere 参数类型）
#include "GN_RenderPipeline.h" // S2：sMATERIAL_UBO（canonical PBR 公共入口签名）
#include "GN_3DSkin.h" // B7-2：eSKIN_PALETTE_PATH（GN_VkContext.lastSkinnedPath 成员需要完整枚举；L3→L2 向下依赖）
#include "GN_ImageTypes.h" // B0a ③：sIMAGE 完整定义（必须在全局作用域包含——自带 namespace 与 vulkan.h，不能进下方 GNg 块）
#include "GN_2Ddraw.h"     // B0a ③扩展：2D 绘制 API 声明（同上，全局作用域包含）

// GN3d 前向声明（放在 GNg 外层，否则会变成 GNg::GN3d）
namespace GN3d {
class cMODEL;
class cCLOTH; // P1.9：CPU 布料→GPU 绘制桥接
struct sSHADOW_CASCADE_RESULT;
} // namespace GN3d

namespace GNg {
// 类型与 2D API（vkApi2d.inc 末尾闭合本 namespace，沿用 B4 拆分时的片段契约）。
#include "vkImageTypes.inc"
#include "vkApi2d.inc"
// 3D API（片段自带 namespace 与 GN_USING_3D 守卫）。
#include "vkApi3d.inc"
#endif // _GN_VK_API_H_
