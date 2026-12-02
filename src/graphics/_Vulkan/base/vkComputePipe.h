// vkComputePipe.h — V0 vk 底层：compute 管线创建回调契约（VK_LAYER_SPLIT B3）。
// 核心模块不认引擎 sPIPELINE_DESC/aPipelineCache；绑定层实现本回调，把 SPIR-V + 布局
// 翻译成引擎契约并走管线缓存（创建行为与缓存计数零变化）。
#ifndef GN_VK_COMPUTE_PIPE_H
#define GN_VK_COMPUTE_PIPE_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

// spv/sizeBytes = compute 着色器字节码；layout = 模块自建管线布局；失败返回 VK_NULL_HANDLE。
typedef VkPipeline (*fnComputePipeCreate)(const uint32_t *spv, uint32_t sizeBytes,
                                         VkPipelineLayout layout, void *user);

} // namespace GNg

#endif // GN_VK_COMPUTE_PIPE_H
