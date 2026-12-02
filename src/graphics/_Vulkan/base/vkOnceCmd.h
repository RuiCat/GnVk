// vkOnceCmd.h — 一次性命令缓冲（V0 vk 底层：只依赖 Vulkan，设备/队列/池全部参数化）。
// 用途：初始化期 buffer→image 上传等帧外一次性提交。调用方保证在帧外使用。
// 引擎侧无参便捷封装见根层 vkOnceCmdBinding.cpp（声明仍在 vkInternal.h）。
#ifndef GN_VK_ONCE_CMD_H
#define GN_VK_ONCE_CMD_H

#include <vulkan/vulkan.h>

namespace GNg {

// 分配并开始一个 ONE_TIME_SUBMIT 主命令缓冲；失败返回 VK_NULL_HANDLE。
VkCommandBuffer beginOnceCommandEx(VkDevice device, VkCommandPool pool);
// 结束/提交/等待/释放；任一步失败打印诊断并返回 false（资源仍会释放）。
bool submitOnceCommandEx(VkDevice device, VkQueue queue, VkCommandPool pool, VkCommandBuffer cb);

} // namespace GNg

#endif // GN_VK_ONCE_CMD_H
