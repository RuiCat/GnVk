// vkOnceCmdBinding.cpp — 一次性命令缓冲的引擎绑定层（V2 交叉层）。
// 核心在 base/vkOnceCmd.cpp（V0，设备/队列/池参数化）；本文件把 GN_Vk 全局句柄填进去，
// 保持 vkInternal.h 里既有的无参声明与全部调用方不变。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkOnceCmd.h"

namespace GNg {

VkCommandBuffer beginOnceCommand() {
    return beginOnceCommandEx(GN_Vk.device, GN_Vk.commandPool);
}

bool submitOnceCommand(VkCommandBuffer cb) {
    return submitOnceCommandEx(GN_Vk.device, GN_Vk.graphicsQueue, GN_Vk.commandPool, cb);
}

} // namespace GNg
