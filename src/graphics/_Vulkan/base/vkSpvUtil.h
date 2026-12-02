// vkSpvUtil.h — V0 vk 底层：SPIR-V 文件读取（fopen 直读 .spv，4 字节对齐校验）。
// VK_LAYER_SPLIT B3：自 vkRtDenoise/vkRtTemporal 的两份同名匿名 loadSpv 抽公共（去重）。
// 不依赖引擎 GN_Spirv 缓存——模块级着色器按需直读（与 Cornell loadSpv 同法）。
#ifndef GN_VK_SPV_UTIL_H
#define GN_VK_SPV_UTIL_H

#include <cstdint>
#include <vector>

namespace GNg {

// 读取 SPIR-V 文件到 out（uint32 字）；文件缺失/空/非 4 字节倍数/读不全返回 false。
bool vkLoadSpvFile(const char *path, std::vector<uint32_t> *out);

} // namespace GNg

#endif // GN_VK_SPV_UTIL_H
