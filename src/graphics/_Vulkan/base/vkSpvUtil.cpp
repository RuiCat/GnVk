// vkSpvUtil.cpp — V0 SPIR-V 读取实现（move-only 自 modules/vkRtTemporal.cpp 匿名 loadSpv）。
#include "vkSpvUtil.h"

#include <cstdio>

namespace GNg {

bool vkLoadSpvFile(const char *path, std::vector<uint32_t> *out) {
    if(!path || !out) return false;
    FILE *file = std::fopen(path, "rb");
    if(!file) return false;
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if(size <= 0 || size % 4 != 0) {
        std::fclose(file);
        return false;
    }
    out->resize(static_cast<size_t>(size) / 4u);
    const size_t read = std::fread(out->data(), 1, static_cast<size_t>(size), file);
    std::fclose(file);
    return read == static_cast<size_t>(size);
}

} // namespace GNg
