#pragma once
#ifndef _GN_VK_BINDING_LAYOUT_GPU_H_
#define _GN_VK_BINDING_LAYOUT_GPU_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — canonical 绑定表的 GPU 侧布局创建（P2b）       ║
// ╚══════════════════════════════════════════════════════════╝
//
// 把 vkBindingLayout 的纯 CPU 绑定表创建成真正的 VkDescriptorSetLayout：
//   set0 场景（13 槽）/ set1 材质（8 槽）/ set2 蒙皮（UBO/SSBO 两变体）/ 阴影例外（仅 binding12）。
// 这是多层管线 GPU 执行的基础设施砖，**增量**：不接入现有绘制路径，由调用方显式
// 创建/销毁；现有前向/PBR/G-Buffer 布局不受影响。契约见
// docs/MULTILAYER_RENDER_PIPELINE_PLAN.md §3.4。
#include <vulkan/vulkan.h>

#include <cstdint>

namespace GN3d {

struct sVK_BINDING_LAYOUTS {
    VkDescriptorSetLayout aScene;    // set0 canonical 13 槽
    VkDescriptorSetLayout aMaterial; // set1 8 槽（0=UBO，1..7=纹理）
    VkDescriptorSetLayout aSkinUbo;  // set2 UBO 变体（8 KB palette）
    VkDescriptorSetLayout aSkinSsbo; // set2 SSBO 变体（storage palette）
    VkDescriptorSetLayout aShadow;   // 阴影例外：set0 仅 binding12（per-cascade lightVP）
};

// 全部创建成功返回 true；任一失败则销毁已建对象并把 out 清零，返回 false。
bool CreateCanonicalBindingLayouts(VkDevice device, sVK_BINDING_LAYOUTS &out);
// 销毁非空句柄并清零（重复调用安全）。
void DestroyCanonicalBindingLayouts(VkDevice device, sVK_BINDING_LAYOUTS &layouts);

} // namespace GN3d
#endif // _GN_VK_BINDING_LAYOUT_GPU_H_