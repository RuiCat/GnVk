// vkShaderProgramGpu.cpp — 外部 SPIR-V 程序加载/热重载（P5，GPU 侧）。
//
// 加载链（任一失败原子拒绝，不留半注册）：读 .spv → validateSpirvModule → 深拷贝自有
// 存储 → 填程序描述 → ValidateShaderProgramDesc → 建 opaque/overlay 管线 → 注册。
// 热重载：用注册时记录的路径重读重建，成功后原地替换 aDesc/aRuntime（程序地址稳定），
// 失败保留旧程序。旧管线归 aPipelineCache，按帧 CollectGarbage 回收（不在此销毁）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkShaderProgramGpu.h"
#include "vkRenderQueue.h"
#include "vkBindingLayoutGpu.h"
#include "GN_Spirv.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GN3d {
namespace {

using GNg::GN_Vk;

const uint32_t kMaxLoaded = 16;

struct sLOADED {
    bool aUsed;
    char aName[64];
    sSHADER_PROGRAM aProgram;
    GNg::sLAYER_RUNTIME aRuntime;
    std::vector<uint32_t> aVert[eLAYER_COUNT];
    std::vector<uint32_t> aFrag[eLAYER_COUNT];
    char aVertPath[eLAYER_COUNT][160];
    char aFragPath[eLAYER_COUNT][160];
    uint32_t aPush[eLAYER_COUNT];
    uint32_t aLayerMask;
    eVERTEX_FORMAT aFormat;
};

sLOADED sLoaded[kMaxLoaded];
GN3d::sVK_BINDING_LAYOUTS s_layouts;
GN3d::sVK_BINDING_PIPELINE_LAYOUTS s_pipeLayouts;
bool s_layoutsReady = false;

void setErr(char *err, size_t size, const char *msg) {
    if(err && size) std::snprintf(err, size, "%s", msg);
}

int32_t findLoaded(const char *name) {
    if(!name) return -1;
    for(uint32_t i = 0; i < kMaxLoaded; ++i)
        if(sLoaded[i].aUsed && std::strcmp(sLoaded[i].aName, name) == 0) return (int32_t)i;
    return -1;
}

bool ensureLayouts() {
    if(s_layoutsReady) return true;
    if(!GN_Vk.initialized) return false;
    if(!CreateCanonicalBindingLayouts(GN_Vk.device, s_layouts)) return false;
    if(!CreateCanonicalPipelineLayouts(GN_Vk.device, s_layouts, s_pipeLayouts)) {
        DestroyCanonicalBindingLayouts(GN_Vk.device, s_layouts);
        return false;
    }
    s_layoutsReady = true;
    return true;
}

sPIPELINE_DESC makeDesc(const std::vector<uint32_t> &vert, const std::vector<uint32_t> &frag,
                        bool depthWrite, VkCompareOp compare, ePIPELINE_BLEND blend) {
    sPIPELINE_DESC desc;
    desc.aKind = ePIPE_GRAPHICS;
    desc.aVertSpv = vert.data();
    desc.aVertSize = vert.size() * sizeof(uint32_t);
    desc.aFragSpv = frag.data();
    desc.aFragSize = frag.size() * sizeof(uint32_t);
    desc.aVertexLayout.Clear();
    desc.aVertexLayout.Add(0, 0, VK_FORMAT_R32G32B32_SFLOAT);
    desc.aVertexLayout.aStride = 44; // 前向 canonical 统一 VkVertex3D（与 vkRenderQueue uploadItem 一致）
    desc.aRenderPass = GN_Vk.renderPass3D;
    desc.aSubpass = 0;
    desc.aLayout = s_pipeLayouts.aStatic;
    desc.aDepthTest = true;
    desc.aDepthWrite = depthWrite;
    desc.aDepthCompare = compare;
    desc.aDepthStencil = true;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
    desc.aBlend = blend;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = GN_Vk.msaaSamples;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    desc.aViewport = VkViewport{0.0f, 0.0f, (float)GN_Vk.swapchainExtent.width,
                                (float)GN_Vk.swapchainExtent.height, 0.0f, 1.0f};
    desc.aScissor = VkRect2D{{0, 0}, GN_Vk.swapchainExtent};
    desc.aCustomBlend = false;
    return desc;
}

// 用某层入口的 vert/frag 建 opaque/overlay 两条管线；任一失败返回 false。
bool buildRuntime(const std::vector<uint32_t> &vert, const std::vector<uint32_t> &frag,
                  GNg::sLAYER_RUNTIME &rt) {
    rt.aOpaque = GN_Vk.aPipelineCache.GetOrCreate(
        makeDesc(vert, frag, true, VK_COMPARE_OP_LESS, eBLEND_NONE));
    rt.aOverlay = GN_Vk.aPipelineCache.GetOrCreate(
        makeDesc(vert, frag, false, VK_COMPARE_OP_LESS_OR_EQUAL, eBLEND_NONE));
    rt.aBlend = GN_Vk.aPipelineCache.GetOrCreate(
        makeDesc(vert, frag, false, VK_COMPARE_OP_LESS_OR_EQUAL, eBLEND_ALPHA));
    return rt.aOpaque && rt.aOverlay && rt.aBlend;
}

// 把 slot 的自有存储接进程序描述（指针指向 slot 内缓冲，地址稳定）。
void wireDesc(sLOADED &slot) {
    std::memset(&slot.aProgram, 0, sizeof(slot.aProgram));
    slot.aProgram.aDesc.aName = slot.aName;
    slot.aProgram.aDesc.aLayerMask = slot.aLayerMask;
    slot.aProgram.aDesc.aLayoutVersion = kBindingLayoutVersion;
    slot.aProgram.aDesc.aVertexFormat = slot.aFormat;
    slot.aProgram.aDesc.aSkinData = eSKIN_NONE;
    slot.aProgram.aDesc.aFlags = 0;
    for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer) {
        sSHADER_ENTRY &e = slot.aProgram.aDesc.aEntries[layer];
        e.aBlend = e.aDepthTest = e.aDepthWrite = e.aCullBack = e.aTopology = -1;
        if(!slot.aVert[layer].empty()) {
            e.aVertSpv = slot.aVert[layer].data();
            e.aVertSize = (uint32_t)(slot.aVert[layer].size() * sizeof(uint32_t));
            e.aFragSpv = slot.aFrag[layer].empty() ? nullptr : slot.aFrag[layer].data();
            e.aFragSize = (uint32_t)(slot.aFrag[layer].size() * sizeof(uint32_t));
            e.aPushConstantSize = slot.aPush[layer];
        }
    }
    slot.aProgram.aRuntime = &slot.aRuntime;
}

// 选一个有 vert+frag 的层作为建管线样本（v1 单着色器对）。
int32_t sampleLayer(const sLOADED &slot) {
    for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer)
        if(!slot.aVert[layer].empty() && !slot.aFrag[layer].empty()) return (int32_t)layer;
    return -1;
}

// 读 desc 的各层 .spv 到 slot 自有存储并校验；失败返回 false。
bool readEntries(const sSHADER_LOAD_DESC &desc, sLOADED &slot, char *err, size_t errSize) {
    slot.aLayerMask = 0;
    slot.aFormat = desc.aVertexFormat;
    for(uint32_t i = 0; i < desc.aEntryCount && i < (uint32_t)eLAYER_COUNT; ++i) {
        const sSHADER_FILE_ENTRY &fe = desc.aEntries[i];
        const uint32_t layer = (uint32_t)fe.aLayer;
        if(layer >= (uint32_t)eLAYER_COUNT) { setErr(err, errSize, "unknown render layer"); return false; }
        if(!fe.aVertPath) { setErr(err, errSize, "entry missing vertex path"); return false; }
        std::vector<uint32_t> vert = GNg::LoadSPIRVFile(fe.aVertPath);
        char detail[160];
        if(vert.empty() || !validateSpirvModule(vert.data(), vert.size() * 4u, detail, sizeof(detail))) {
            setErr(err, errSize, "vertex spir-v invalid or unreadable");
            return false;
        }
        std::vector<uint32_t> frag;
        if(fe.aFragPath) {
            frag = GNg::LoadSPIRVFile(fe.aFragPath);
            if(frag.empty() ||
               !validateSpirvModule(frag.data(), frag.size() * 4u, detail, sizeof(detail))) {
                setErr(err, errSize, "fragment spir-v invalid or unreadable");
                return false;
            }
        }
        if(fe.aPushConstantSize > kMaxPushConstantBytes) {
            setErr(err, errSize, "push constant exceeds 128 bytes");
            return false;
        }
        slot.aVert[layer] = std::move(vert);
        slot.aFrag[layer] = std::move(frag);
        std::snprintf(slot.aVertPath[layer], sizeof(slot.aVertPath[layer]), "%s", fe.aVertPath);
        std::snprintf(slot.aFragPath[layer], sizeof(slot.aFragPath[layer]), "%s",
                      fe.aFragPath ? fe.aFragPath : "");
        slot.aPush[layer] = fe.aPushConstantSize;
        slot.aLayerMask |= (1u << layer);
    }
    return slot.aLayerMask != 0;
}

} // namespace

bool LoadShaderProgramGpu(const sSHADER_LOAD_DESC &desc, char *outError, size_t errorSize) {
    if(outError && errorSize) outError[0] = 0;
    if(!desc.aName || desc.aName[0] == 0 || std::strlen(desc.aName) > 63u) {
        setErr(outError, errorSize, "program name empty or too long");
        return false;
    }
    if(findLoaded(desc.aName) >= 0) { setErr(outError, errorSize, "program already loaded"); return false; }
    if(desc.aLayoutVersion != kBindingLayoutVersion) {
        setErr(outError, errorSize, "binding layout version mismatch");
        return false;
    }
    if(desc.aVertexFormat != eVF_STATIC) {
        setErr(outError, errorSize, "v1 only supports static vertex format");
        return false;
    }
    if(!ensureLayouts()) { setErr(outError, errorSize, "canonical layouts unavailable"); return false; }

    sLOADED temp;
    std::memset(&temp, 0, sizeof(temp));
    std::snprintf(temp.aName, sizeof(temp.aName), "%s", desc.aName);
    if(!readEntries(desc, temp, outError, errorSize)) return false;
    wireDesc(temp);
    char detail[160];
    if(!ValidateShaderProgramDesc(temp.aProgram.aDesc, detail, sizeof(detail))) {
        setErr(outError, errorSize, detail);
        return false;
    }
    const int32_t sample = sampleLayer(temp);
    if(sample < 0) { setErr(outError, errorSize, "no layer with vertex+fragment"); return false; }
    if(!buildRuntime(temp.aVert[sample], temp.aFrag[sample], temp.aRuntime)) {
        setErr(outError, errorSize, "pipeline creation failed");
        return false; // 管线归缓存，标 lastUsed=0 由 CollectGarbage 回收
    }

    int32_t free = -1;
    for(uint32_t i = 0; i < kMaxLoaded; ++i)
        if(!sLoaded[i].aUsed) { free = (int32_t)i; break; }
    if(free < 0) { setErr(outError, errorSize, "loaded program table full"); return false; }
    sLoaded[free] = std::move(temp);
    sLoaded[free].aUsed = true;
    sLoaded[free].aProgram.aId = (uint32_t)free + 1u;
    wireDesc(sLoaded[free]); // 重新指向落位后的自有缓冲
    return true;
}

bool ReloadShaderProgramGpu(const char *name, char *outError, size_t errorSize) {
    if(outError && errorSize) outError[0] = 0;
    const int32_t idx = findLoaded(name);
    if(idx < 0) { setErr(outError, errorSize, "program not loaded"); return false; }
    sLOADED &slot = sLoaded[idx];

    // 用记录的路径重建加载描述。
    sSHADER_LOAD_DESC desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.aName = slot.aName;
    desc.aVertexFormat = slot.aFormat;
    desc.aLayoutVersion = kBindingLayoutVersion;
    for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer) {
        if(slot.aVertPath[layer][0] == 0) continue;
        sSHADER_FILE_ENTRY &fe = desc.aEntries[desc.aEntryCount++];
        fe.aLayer = (eRENDER_LAYER)layer;
        fe.aVertPath = slot.aVertPath[layer];
        fe.aFragPath = slot.aFragPath[layer][0] ? slot.aFragPath[layer] : nullptr;
        fe.aPushConstantSize = slot.aPush[layer];
    }

    sLOADED temp;
    std::memset(&temp, 0, sizeof(temp));
    std::snprintf(temp.aName, sizeof(temp.aName), "%s", slot.aName);
    if(!readEntries(desc, temp, outError, errorSize)) return false; // 保留旧程序
    wireDesc(temp);
    char detail[160];
    if(!ValidateShaderProgramDesc(temp.aProgram.aDesc, detail, sizeof(detail))) {
        setErr(outError, errorSize, detail);
        return false;
    }
    const int32_t sample = sampleLayer(temp);
    if(sample < 0) { setErr(outError, errorSize, "no layer with vertex+fragment"); return false; }
    GNg::sLAYER_RUNTIME newRt{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    if(!buildRuntime(temp.aVert[sample], temp.aFrag[sample], newRt)) {
        setErr(outError, errorSize, "pipeline creation failed");
        return false;
    }
    // 原地替换：程序对象地址（slot）不变，材质/队列缓存的指针不悬空。
    for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer) {
        slot.aVert[layer] = std::move(temp.aVert[layer]);
        slot.aFrag[layer] = std::move(temp.aFrag[layer]);
    }
    slot.aRuntime = newRt; // 旧管线归缓存按帧回收
    wireDesc(slot);
    return true;
}

void UnloadShaderProgramGpu(const char *name) {
    const int32_t idx = findLoaded(name);
    if(idx < 0) return;
    sLoaded[idx].aUsed = false;
    sLoaded[idx].aRuntime = GNg::sLAYER_RUNTIME{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
    for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer) {
        sLoaded[idx].aVert[layer].clear();
        sLoaded[idx].aFrag[layer].clear();
        sLoaded[idx].aVertPath[layer][0] = 0;
        sLoaded[idx].aFragPath[layer][0] = 0;
    }
}

const sSHADER_PROGRAM *FindShaderProgramGpu(const char *name) {
    const int32_t idx = findLoaded(name);
    return idx < 0 ? nullptr : &sLoaded[idx].aProgram;
}

uint32_t LoadedShaderProgramCount() {
    uint32_t count = 0;
    for(uint32_t i = 0; i < kMaxLoaded; ++i)
        if(sLoaded[i].aUsed) ++count;
    return count;
}

void ShutdownShaderProgramsGpu() {
    for(uint32_t i = 0; i < kMaxLoaded; ++i) {
        sLoaded[i].aUsed = false;
        sLoaded[i].aRuntime = GNg::sLAYER_RUNTIME{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};
        for(uint32_t layer = 0; layer < (uint32_t)eLAYER_COUNT; ++layer) {
            sLoaded[i].aVert[layer].clear();
            sLoaded[i].aFrag[layer].clear();
        }
    }
    if(GN_Vk.device) {
        DestroyCanonicalPipelineLayouts(GN_Vk.device, s_pipeLayouts);
        DestroyCanonicalBindingLayouts(GN_Vk.device, s_layouts);
    }
    s_layoutsReady = false;
}

} // namespace GN3d