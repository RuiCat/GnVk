#pragma once
#ifndef _GN_VK_SHADER_PROGRAM_GPU_H_
#define _GN_VK_SHADER_PROGRAM_GPU_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 外部 SPIR-V 程序加载/热重载（P5，GPU 侧）      ║
// ╚══════════════════════════════════════════════════════════╝
//
// 从磁盘加载 .spv 程序：读文件 → 校验 → 深拷贝自有存储 → 建管线 → 原子注册。
// 程序对象地址稳定：热重载原地替换 aDesc/aRuntime，材质/队列缓存的指针不悬空。
// 外部程序与内置程序共用 sLAYER_RUNTIME，经 GN_VkFlushLayer 绘制。
// 信任边界（§3.7.3）：SPIR-V 是可执行内容，只做格式/描述校验，不沙箱；须可信来源。
#include "GN_RenderPipeline.h"

#include <cstddef>
#include <cstdint>

namespace GN3d {

struct sSHADER_FILE_ENTRY {
    eRENDER_LAYER aLayer;
    const char *aVertPath;        // .spv 路径
    const char *aFragPath;        // 可空（深度专用层）
    uint32_t aPushConstantSize;   // ≤128
};

struct sSHADER_LOAD_DESC {
    const char *aName;
    eVERTEX_FORMAT aVertexFormat;
    uint32_t aEntryCount;
    sSHADER_FILE_ENTRY aEntries[eLAYER_COUNT];
    uint32_t aLayoutVersion;      // 必须 = kBindingLayoutVersion
};

// 加载并注册；任一校验/建管线失败则不注册（原子），返回 false + 原因。
bool LoadShaderProgramGpu(const sSHADER_LOAD_DESC &desc, char *outError, size_t errorSize);
// 用注册时记录的路径重读重建；成功原地替换（地址稳定），失败保留旧程序。
bool ReloadShaderProgramGpu(const char *name, char *outError, size_t errorSize);
void UnloadShaderProgramGpu(const char *name);
const sSHADER_PROGRAM *FindShaderProgramGpu(const char *name);
uint32_t LoadedShaderProgramCount();
// 释放全部加载程序自有资源（管线归 aPipelineCache）。可重复调用。
void ShutdownShaderProgramsGpu();

} // namespace GN3d
#endif // _GN_VK_SHADER_PROGRAM_GPU_H_