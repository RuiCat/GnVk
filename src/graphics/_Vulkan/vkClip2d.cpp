// vkClip2d.cpp — 2D stencil 路径剪裁（2D_LIBRARY_PLAN P4，Q2=stencil 裁决）。
//
// 架构：overlay pass 增 S8 stencil 附件（loadOp=CLEAR 每帧归零）；位平面嵌套 ≤8 层——
// push 第 k 层用「测试前 k-1 位 EQUAL + 写第 k 位 REPLACE」求交，draw 测试全部活跃位，
// pop 只改 draw 的 compareMask/ref（无需重写 stencil）。掩码写入趟 colorWriteMask=0。
// 管线组：overlay 普通 6 混合（stencil 关）+ 掩码测试 6 混合（EQUAL/KEEP 动态 ref/mask）
// + 掩码写入 1（REPLACE 动态）；RT 趟无 stencil 附件，仍用旧 pipeline* 组（Select2DPipeline 分流）。
// 掩码几何立即封批+flush（第五张批表带写入参数），与颜色批按录制顺序执行。
#include <GN.h> // 必须先于本组头：GN_USING_3D 等模块宏决定 vkContext.inc 布局（ODR）
#include "vkInternal.h"
#include "GN_Vk.h"
#include "base/vkMemUtil.h"
#include "GN_2Ddraw.h"
#include "GN_Pipeline.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace GNg {

// ── c4a：clip/RT 上下文的 screen(9)/darken(6,8) 变体 + evenodd INVERT 掩码管线 ──
// 存储为文件级 static（GN_VkContext 不扩字段：B7 收敛 tech debt，abi/changes.md 登记）；
// 管线本体归 cPIPELINE_CACHE 所有，随 device 销毁统一释放。RT 变体按 renderPass 登记
// （create2DPipelineSet 的 RT 调用点在 vkRenderTarget.cpp，不改其写域）。
namespace {
VkPipeline sClipScreen = VK_NULL_HANDLE; // clip 上下文 screen（固定功能 ONE/ONE_MINUS_SRC_COLOR）
VkPipeline sClipDarken = VK_NULL_HANDLE; // clip 上下文 darken（MIN）
VkPipeline sEvenoddMaskWrite = VK_NULL_HANDLE; // evenodd/孔洞掩码写入（INVERT 翻转）
struct sPassBlendExtra {
    VkRenderPass aPass;
    VkPipeline aScreen;
    VkPipeline aDarken;
};
const int kPassExtraCap = 12;
sPassBlendExtra sPassExtras[kPassExtraCap] = {};
int sPassExtraCount = 0;
int sPassExtraCursor = 0;
VkPipeline findPassExtra(VkRenderPass rp, bool darken) {
    if(rp == VK_NULL_HANDLE) return VK_NULL_HANDLE;
    for(int i = 0; i < sPassExtraCount; ++i)
        if(sPassExtras[i].aPass == rp) return darken ? sPassExtras[i].aDarken : sPassExtras[i].aScreen;
    return VK_NULL_HANDLE;
}
void addPassExtra(VkRenderPass rp, VkPipeline screen, VkPipeline darken) {
    if(rp == VK_NULL_HANDLE) return;
    for(int i = 0; i < sPassExtraCount; ++i) {
        if(sPassExtras[i].aPass == rp) {
            sPassExtras[i].aScreen = screen;
            sPassExtras[i].aDarken = darken;
            return;
        }
    }
    int i = (sPassExtraCount < kPassExtraCap) ? sPassExtraCount++ : (sPassExtraCursor++ % kPassExtraCap);
    sPassExtras[i].aPass = rp;
    sPassExtras[i].aScreen = screen;
    sPassExtras[i].aDarken = darken;
}
} // namespace

// ── stencil 资源 ──────────────────────────────────────────
void destroyClipStencilImage() {
    if(GN_Vk.clipStencilView != VK_NULL_HANDLE) { vkDestroyImageView(GN_Vk.device, GN_Vk.clipStencilView, 0); GN_Vk.clipStencilView = VK_NULL_HANDLE; }
    if(GN_Vk.clipStencilImage != VK_NULL_HANDLE) { vkDestroyImage(GN_Vk.device, GN_Vk.clipStencilImage, 0); GN_Vk.clipStencilImage = VK_NULL_HANDLE; }
    if(GN_Vk.clipStencilMemory != VK_NULL_HANDLE) { vkFreeMemory(GN_Vk.device, GN_Vk.clipStencilMemory, 0); GN_Vk.clipStencilMemory = VK_NULL_HANDLE; }
}

bool createClipStencilImage() {
    destroyClipStencilImage(); // resize 重建（调用方保证 waitIdle）
    if(GN_Vk.swapchainExtent.width == 0 || GN_Vk.swapchainExtent.height == 0) return false;
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {GN_Vk.swapchainExtent.width, GN_Vk.swapchainExtent.height, 1};
    ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.format = VK_FORMAT_S8_UINT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateImage(GN_Vk.device, &ii, 0, &GN_Vk.clipStencilImage) != VK_SUCCESS) return false;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(GN_Vk.device, GN_Vk.clipStencilImage, &mr);
    VkMemoryAllocateInfo ai{}; ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); // lavapipe 无 DEVICE_LOCAL，须用带回退的 FindMemType
    if(vkAllocateMemory(GN_Vk.device, &ai, 0, &GN_Vk.clipStencilMemory) != VK_SUCCESS) return false;
    vkBindImageMemory(GN_Vk.device, GN_Vk.clipStencilImage, GN_Vk.clipStencilMemory, 0);
    VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = GN_Vk.clipStencilImage;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_S8_UINT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
    vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
    return vkCreateImageView(GN_Vk.device, &vi, 0, &GN_Vk.clipStencilView) == VK_SUCCESS;
}

// ── 管线组构建 ────────────────────────────────────────────
// 主 2D pass 与 overlay pass 都含 stencil 附件（2 附件，格式一致 → 互相兼容），
// 共用 GN_Vk.pipeline* 主组（stencil 状态提供、测试关闭）+ ovClipPipeline 测试组 + ovMaskWrite。
// RT pass 无 stencil 附件（1 附件）→ 独立 rtPipeline 组（aDepthStencil=false，旧口径）。
namespace {
// eBLEND 值 → 组内索引（0 NULL/1 NORMAL/2 BRIGHT/3 MODULATE/4 DST_ALPHA_MASK/5 BLACK_MASK）
int blendIdx(unsigned short b) {
    switch(b) {
    case 0: return 0;
    case 2: return 2;
    case 11: return 3;
    case 14: return 4;
    case 5: return 5;
    default: return 1; // 其余暂 fallback NORMAL（与既有口径一致，P7 补全）
    }
}
struct BlendCfg { bool custom; VkBlendFactor sc, dc, sa, da; };
const BlendCfg kBlends[6] = {
    {false, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO},
    {true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO},
    {true, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO},
    {true, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO},
    {true, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ZERO},
    {true, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA},
};
} // namespace

VkPipeline Select2DPipeline(unsigned short blendmode) {
    const bool darkenMode = (blendmode == 6 || blendmode == 8);
    int idx = blendIdx(blendmode);
    if(GN_Vk.rtInProgress) {
        // c4a：RT 上下文 screen/darken 用专用固定功能混合变体（原 6 组只有 NORMAL 回退）。
        if(blendmode == 9 || darkenMode) {
            VkRenderPass rp = (GN_Vk.rtCurVariant >= 0) ? GN_Vk.rtVariants[GN_Vk.rtCurVariant].pass
                                                        : GN_Vk.rtRenderPass;
            VkPipeline ext = findPassExtra(rp, darkenMode);
            if(ext != VK_NULL_HANDLE) return ext;
        }
        // P5：当前 RT 变体管线组优先（samples/is3d/load 匹配），回退旧 rtPipeline
        if(GN_Vk.rtCurVariant >= 0 && GN_Vk.rtVariants[GN_Vk.rtCurVariant].pipe[idx])
            return GN_Vk.rtVariants[GN_Vk.rtCurVariant].pipe[idx];
        if(GN_Vk.rtPipeline[idx]) return GN_Vk.rtPipeline[idx];
    }
    if(GN_Vk.clip2dLevel > 0) {
        // c4a：clip 上下文 screen/darken 用带 stencil 测试的专用变体。
        if(blendmode == 9 && sClipScreen != VK_NULL_HANDLE) return sClipScreen;
        if(darkenMode && sClipDarken != VK_NULL_HANDLE) return sClipDarken;
        if(GN_Vk.ovClipPipeline[idx]) return GN_Vk.ovClipPipeline[idx];
    }
    // P7：blend 值 → 主组管线（9=screen，6/8=darken；其余可分离模式归着色器反馈层）
    switch(blendmode) {
    case 0: return GN_Vk.pipelineNull;
    case 2: return GN_Vk.pipelineBright;
    case 11: return GN_Vk.pipelineMultiply;
    case 14: return GN_Vk.pipelineDstAlphaMask;
    case 5: return GN_Vk.pipelineBlackMask;
    case 9: return GN_Vk.pipelineScreen ? GN_Vk.pipelineScreen : GN_Vk.pipeline;
    case 6: case 8: return GN_Vk.pipelineDarken ? GN_Vk.pipelineDarken : GN_Vk.pipeline;
    default: return GN_Vk.pipeline;
    }
}

// 统一 2D 管线组构建：stencilState=提供深度/模板状态（pass 有 stencil 附件时必须 true）；
// clipTest=stencil 测试组（EQUAL/KEEP 动态 ref/mask）；maskWrite 非空时额外建掩码写入管线。
bool create2DPipelineSet(VkRenderPass rp, VkPipeline out[6], bool stencilState, bool clipTest,
                         VkPipeline *maskWrite, int samples) {
    if(rp == VK_NULL_HANDLE || GN_Vk.pipelineLayout == VK_NULL_HANDLE) return false;
    auto vertSpv = LoadSPIRVFile("assets/shaders/gn2d.vert.spv");
    auto fragSpv = LoadSPIRVFile("assets/shaders/gn2d.frag.spv");
    if(vertSpv.empty() || fragSpv.empty()) return false;
    GN3d::sVERTEX_LAYOUT layout2D;
    layout2D.Add(0, (uint32_t)offsetof(VkVertex, x), VK_FORMAT_R32G32_SFLOAT);
    layout2D.Add(1, (uint32_t)offsetof(VkVertex, u), VK_FORMAT_R32G32_SFLOAT);
    layout2D.Add(2, (uint32_t)offsetof(VkVertex, r), VK_FORMAT_R32G32B32A32_SFLOAT);
    layout2D.aStride = (uint32_t)sizeof(VkVertex);
    GN3d::sPIPELINE_DESC d;
    d.aKind = GN3d::ePIPE_GRAPHICS;
    d.aVertSpv = vertSpv.data(); d.aVertSize = vertSpv.size() * sizeof(uint32_t);
    d.aFragSpv = fragSpv.data(); d.aFragSize = fragSpv.size() * sizeof(uint32_t);
    d.aVertexLayout = layout2D;
    d.aRenderPass = rp;
    d.aSubpass = 0;
    d.aLayout = GN_Vk.pipelineLayout;
    d.aDepthTest = false; d.aDepthWrite = false;
    d.aDepthStencil = stencilState;
    d.aStencilTest = clipTest;
    d.aStencilCompare = VK_COMPARE_OP_EQUAL;
    d.aStencilPassOp = VK_STENCIL_OP_KEEP;
    d.aStencilDynamic = clipTest;
    d.aCullBack = true;
    d.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
    d.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    d.aSamples = (VkSampleCountFlagBits)(samples > 1 ? samples : 1);
    d.aColorAttachmentCount = 1;
    d.aDynamicViewport = false;
    d.aViewport = VkViewport{0.0f, 0.0f, (float)GN_Vk.swapchainExtent.width,
                             (float)GN_Vk.swapchainExtent.height, 0.0f, 1.0f};
    d.aDynamicScissor = true;
    d.aScissor = VkRect2D{{0, 0}, GN_Vk.swapchainExtent};
    for(int i = 0; i < 6; ++i) {
        const BlendCfg &b = kBlends[i];
        d.aCustomBlend = b.custom;
        d.aBlend = b.custom ? GN3d::eBLEND_ALPHA : GN3d::eBLEND_NONE;
        d.aBlendSrcColor = b.sc; d.aBlendDstColor = b.dc;
        d.aBlendSrcAlpha = b.sa; d.aBlendDstAlpha = b.da;
        out[i] = GN_Vk.aPipelineCache.GetOrCreate(d);
        if(!out[i]) return false;
    }
    // c4a：原组只有 6 配置（eBLEND 0/2/11/14/5/1），screen(9)/darken(6,8) 在 clip/RT 会退 NORMAL。
    // 这里补两组固定功能混合（与 vkInit 主组 pipelineScreen/pipelineDarken 同因子），
    // 继承本组 renderPass/stencil 基础态；clip 组存文件级 static，RT 组按 renderPass 登记。
    {
        GN3d::sPIPELINE_DESC ed = d;
        ed.aBlendOp = VK_BLEND_OP_ADD;
        ed.aBlendOpAlpha = VK_BLEND_OP_ADD;
        ed.aCustomBlend = true;
        ed.aBlend = GN3d::eBLEND_ALPHA;
        ed.aBlendSrcColor = VK_BLEND_FACTOR_ONE; // screen = 1-(1-s)(1-d)
        ed.aBlendDstColor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        ed.aBlendSrcAlpha = VK_BLEND_FACTOR_ONE;
        ed.aBlendDstAlpha = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        VkPipeline screenPipe = GN_Vk.aPipelineCache.GetOrCreate(ed);
        ed.aBlendOp = VK_BLEND_OP_MIN; // darken = min(s,d)
        ed.aBlendSrcColor = VK_BLEND_FACTOR_ONE;
        ed.aBlendDstColor = VK_BLEND_FACTOR_ONE;
        VkPipeline darkenPipe = GN_Vk.aPipelineCache.GetOrCreate(ed);
        if(!screenPipe || !darkenPipe) return false;
        if(clipTest) {
            sClipScreen = screenPipe;
            sClipDarken = darkenPipe;
        } else {
            addPassExtra(rp, screenPipe, darkenPipe);
        }
    }
    if(maskWrite) {
        d.aCustomBlend = false; d.aBlend = GN3d::eBLEND_NONE;
        d.aColorWrite = false;
        d.aStencilTest = true;
        d.aStencilCompare = VK_COMPARE_OP_EQUAL; // compareMask=0 时恒真（首层）
        d.aStencilPassOp = VK_STENCIL_OP_REPLACE;
        d.aStencilDynamic = true;
        *maskWrite = GN_Vk.aPipelineCache.GetOrCreate(d);
        if(!*maskWrite) return false;
        // c4a：evenodd/孔洞掩码趟——INVERT 逐片元翻转（奇偶），测试前 k-1 位口径不变。
        // 多轮廓 XOR 与轮廓绕向无关：内孔反向绕向的三角形不能被背面剔除（否则孔洞不出现）。
        d.aStencilPassOp = VK_STENCIL_OP_INVERT;
        d.aCullBack = false;
        sEvenoddMaskWrite = GN_Vk.aPipelineCache.GetOrCreate(d);
        if(!sEvenoddMaskWrite) return false;
    }
    return true;
}

bool create2DClipPipelines() {
    return create2DPipelineSet(GN_Vk.renderPass, GN_Vk.ovClipPipeline, true, true, &GN_Vk.ovMaskWrite);
}
bool create2DRtPipelines() {
    return create2DPipelineSet(GN_Vk.rtRenderPass, GN_Vk.rtPipeline, false, false, nullptr);
}

// ── 掩码几何细分（与 P1 图元同算法；此处产出裸顶点供掩码趟）──────────
namespace {
inline void mvPush(std::vector<VkVertex> &v, float x, float y) {
    VkVertex q{}; q.x = x; q.y = y; q.u = 0; q.v = 0; q.r = q.g = q.b = q.a = 1.0f;
    v.push_back(q);
}
inline void mvTri(std::vector<VkVertex> &v, const sVEC2 &a, const sVEC2 &b, const sVEC2 &c) {
    mvPush(v, a.x, a.y); mvPush(v, b.x, b.y); mvPush(v, c.x, c.y);
}
inline float cross2(const sVEC2 &o, const sVEC2 &a, const sVEC2 &b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}
void mvPolygon(std::vector<VkVertex> &v, const sVEC2 *pts, int count) {
    if(count < 3) return;
    if(count == 3) { mvTri(v, pts[0], pts[1], pts[2]); return; }
    float area2 = 0;
    for(int i = 0; i < count; ++i) {
        const sVEC2 &a = pts[i]; const sVEC2 &b = pts[(i + 1) % count];
        area2 += a.x * b.y - b.x * a.y;
    }
    if(std::fabs(area2) < 1e-9f) return;
    bool ccw = area2 > 0;
    std::vector<int> idx((size_t)count);
    for(int i = 0; i < count; ++i) idx[(size_t)i] = i;
    int guard = count * count + 8;
    while(idx.size() > 3 && guard-- > 0) {
        bool cut = false;
        size_t m = idx.size();
        for(size_t i = 0; i < m; ++i) {
            int a = idx[(i + m - 1) % m], b = idx[i], c = idx[(i + 1) % m];
            float cr = cross2(pts[a], pts[b], pts[c]);
            if(ccw ? cr <= 1e-9f : cr >= -1e-9f) continue;
            bool contains = false;
            for(size_t k = 0; k < m; ++k) {
                int j = idx[k];
                if(j == a || j == b || j == c) continue;
                float d1 = cross2(pts[a], pts[b], pts[j]), d2 = cross2(pts[b], pts[c], pts[j]), d3 = cross2(pts[c], pts[a], pts[j]);
                if(!(((d1 < 0) || (d2 < 0) || (d3 < 0)) && ((d1 > 0) || (d2 > 0) || (d3 > 0)))) { contains = true; break; }
            }
            if(contains) continue;
            mvTri(v, pts[a], pts[b], pts[c]);
            idx.erase(idx.begin() + (long)i);
            cut = true; break;
        }
        if(!cut) break;
    }
    if(idx.size() == 3) mvTri(v, pts[idx[0]], pts[idx[1]], pts[idx[2]]);
}
inline sVEC2 polar(float cx, float cy, float r, float deg) {
    float rad = deg * 3.14159265f / 180.0f;
    return sVEC2(cx + r * std::cos(rad), cy + r * std::sin(rad));
}
void mvCircle(std::vector<VkVertex> &v, float cx, float cy, float r) {
    int n = (int)(r * 1.6f) + 8; if(n < 8) n = 8; if(n > 128) n = 128;
    sVEC2 c(cx, cy), prev = polar(cx, cy, r, 0);
    for(int i = 1; i <= n; ++i) {
        sVEC2 cur = polar(cx, cy, r, 360.0f * i / n);
        mvTri(v, c, prev, cur);
        prev = cur;
    }
}
void mvRoundRect(std::vector<VkVertex> &v, float x, float y, float w, float h, float r) {
    float maxR = (w < h ? w : h) * 0.5f;
    if(r > maxR) r = maxR;
    if(r <= 0.5f) {
        mvTri(v, sVEC2(x, y), sVEC2(x + w, y), sVEC2(x + w, y + h));
        mvTri(v, sVEC2(x, y), sVEC2(x + w, y + h), sVEC2(x, y + h));
        return;
    }
    mvTri(v, sVEC2(x + r, y), sVEC2(x + w - r, y), sVEC2(x + w - r, y + h));
    mvTri(v, sVEC2(x + r, y), sVEC2(x + w - r, y + h), sVEC2(x + r, y + h));
    mvTri(v, sVEC2(x, y + r), sVEC2(x + r, y + r), sVEC2(x + r, y + h - r));
    mvTri(v, sVEC2(x, y + r), sVEC2(x + r, y + h - r), sVEC2(x, y + h - r));
    mvTri(v, sVEC2(x + w - r, y + r), sVEC2(x + w, y + r), sVEC2(x + w, y + h - r));
    mvTri(v, sVEC2(x + w - r, y + r), sVEC2(x + w, y + h - r), sVEC2(x + w - r, y + h - r));
    const float ccx[4] = {x + r, x + w - r, x + w - r, x + r};
    const float ccy[4] = {y + r, y + r, y + h - r, y + h - r};
    const float a0[4] = {180, 270, 0, 90};
    int n = (int)(r * 1.6f) + 4; if(n < 4) n = 4; if(n > 32) n = 32;
    for(int k = 0; k < 4; ++k) {
        sVEC2 c(ccx[k], ccy[k]), prev = polar(ccx[k], ccy[k], r, a0[k]);
        for(int i = 1; i <= n; ++i) {
            sVEC2 cur = polar(ccx[k], ccy[k], r, a0[k] + 90.0f * i / n);
            mvTri(v, c, prev, cur);
            prev = cur;
        }
    }
}

// 掩码趟：封批（第五表带写入参数）→ 立即 flush（游标追加上传，不覆写已录批）。
// c4a：pipe 参数化——REPLACE 写入（ClipPath2DPush 旧路径）与 INVERT 奇偶写入（PushEx）共用。
bool pushMaskVertsWith(VkPipeline pipe, const std::vector<VkVertex> &v) {
    if(v.empty()) return false;
    if(!GN_Vk.initialized || !GN_Vk.inRenderPass || GN_Vk.rtInProgress) return false;
    if(GN_Vk.clip2dLevel >= 8) return false;
    if(pipe == VK_NULL_HANDLE) return false;
    FlushVertexBatch();
    BatchSwitchPipeline(pipe); // vcnt==0 → 不封批
    BatchSwitch(GN_Vk.defaultDS);
    unsigned char before = GN_Vk.clip2dMask;
    unsigned char bit = (unsigned char)(1u << GN_Vk.clip2dLevel);
    GN_Vk.stencilRef = (unsigned int)(before | bit);
    GN_Vk.stencilCmpMask = before;
    GN_Vk.stencilWriteMask = bit;
    GN_Vk.stencilOn = true;
    if(!GrowVBufIfNeeded((uint32_t)v.size())) return false;
    std::memcpy(GN_Vk.vbuf + GN_Vk.vcnt, v.data(), v.size() * sizeof(VkVertex));
    GN_Vk.vcnt += (uint32_t)v.size();
    BatchSwitchScissor(); // 强制封批（五表同步，带写入参数）
    FlushVertexBatch();   // 立即执行掩码趟（颜色批在其后按序录制）
    GN_Vk.clip2dLevel++;
    GN_Vk.clip2dMask = (unsigned char)(before | bit);
    GN_Vk.stencilRef = GN_Vk.clip2dMask;
    GN_Vk.stencilCmpMask = GN_Vk.clip2dMask;
    GN_Vk.stencilWriteMask = 0;
    return true;
}
bool pushMaskVerts(const std::vector<VkVertex> &v) { return pushMaskVertsWith(GN_Vk.ovMaskWrite, v); }

// ── c4a：evenodd/孔洞（多轮廓）──────────────���───────────────
float polyArea2(const sVEC2 *p, int n) {
    float a = 0.0f;
    for(int i = 0; i < n; ++i) {
        const sVEC2 &q0 = p[i];
        const sVEC2 &q1 = p[(i + 1) % n];
        a += q0.x * q1.y - q1.x * q0.y;
    }
    return a;
}
// 射线穿越法（轮廓不共线；嵌套/不相交轮廓的包含判定）。
bool pointInPoly(const sVEC2 &q, const sVEC2 *p, int n) {
    bool inside = false;
    for(int i = 0, j = n - 1; i < n; j = i++) {
        const sVEC2 &a = p[i];
        const sVEC2 &b = p[j];
        if(((a.y > q.y) != (b.y > q.y)) &&
           (q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x))
            inside = !inside;
    }
    return inside;
}
// nonzero 轮廓选择：沿包含链累计绕数和 S；区域填充=S≠0。
// INVERT 奇偶只能表达「翻转/不翻转」，故选择 include_i = [S_i≠0] XOR [S_{i-1}≠0]，
// 使 XOR 奇偶 telescopes 成 [S_d≠0]。仅非自交/非交叉轮廓精确（自交按 evenodd 近似，登记）。
void selectNonzeroContours(const std::vector<int> &starts, const std::vector<int> &lens,
                           const sVEC2 *pts, std::vector<char> &include) {
    const int n = (int)starts.size();
    std::vector<float> area2(n), areaAbs(n);
    std::vector<int> parent(n, -1);
    for(int i = 0; i < n; ++i) {
        area2[i] = polyArea2(pts + starts[i], lens[i]);
        areaAbs[i] = std::fabs(area2[i]);
    }
    for(int i = 0; i < n; ++i) {
        for(int j = 0; j < n; ++j) {
            if(j == i || areaAbs[j] <= areaAbs[i]) continue;
            if(!pointInPoly(pts[starts[i]], pts + starts[j], lens[j])) continue;
            if(parent[i] < 0 || areaAbs[j] < areaAbs[parent[i]]) parent[i] = j;
        }
    }
    std::vector<std::vector<int>> children((size_t)n);
    for(int i = 0; i < n; ++i)
        if(parent[i] >= 0) children[(size_t)parent[i]].push_back(i);
    include.assign((size_t)n, 1);
    // 显式栈 DFS：携带累计绕数和 S（int）与父区域是否已填充（prevIn）。
    std::vector<int> node;
    std::vector<int> sum;
    std::vector<char> prevIn;
    std::vector<int> childIdx;
    for(int root = 0; root < n; ++root) {
        if(parent[root] >= 0) continue;
        node.clear(); sum.clear(); prevIn.clear(); childIdx.clear();
        // 根轮廓区域恒填充：S 初值=根轮廓绕向（±1），prevIn 初值=1；子轮廓据此比较。
        node.push_back(root);
        sum.push_back(area2[root] > 0.0f ? 1 : -1);
        prevIn.push_back(1); childIdx.push_back(0);
        while(!node.empty()) {
            const size_t top = node.size() - 1;
            int v = node[top];
            if(childIdx[top] >= (int)children[(size_t)v].size()) {
                node.pop_back(); sum.pop_back(); prevIn.pop_back(); childIdx.pop_back();
                continue;
            }
            int c = children[(size_t)v][childIdx[top]++];
            int s = sum[top] + (area2[c] > 0.0f ? 1 : -1);
            char in = (s != 0) ? 1 : 0;
            include[(size_t)c] = (in != prevIn[top]) ? 1 : 0;
            node.push_back(c); sum.push_back(s); prevIn.push_back(in); childIdx.push_back(0);
        }
    }
}
} // namespace

bool ClipPath2DPush(const sVEC2 *pts, int count) {
    if(!pts || count < 3) return false;
    std::vector<VkVertex> v;
    mvPolygon(v, pts, count);
    return pushMaskVerts(v);
}
bool ClipPath2DPushCircle(float cx, float cy, float r) {
    if(r <= 0) return false;
    std::vector<VkVertex> v;
    mvCircle(v, cx, cy, r);
    return pushMaskVerts(v);
}
bool ClipPath2DPushRoundRect(float x, float y, float w, float h, float r) {
    if(w <= 0 || h <= 0) return false;
    std::vector<VkVertex> v;
    mvRoundRect(v, x, y, w, h, r);
    return pushMaskVerts(v);
}
// c4a：多轮廓 evenodd/孔洞路径剪裁（stencil INVERT 奇偶写入；详见 GN_2Ddraw.h 注释）。
bool ClipPath2DPushEx(const sVEC2 *pts, int count, const int *contourEnds, int contourCount, int rule) {
    if(!pts || !contourEnds || count < 3 || contourCount < 1) return false;
    if(rule != 0 && rule != 1) return false; // 0=nonzero / 1=evenodd（eCANVAS_FILL_RULE 同值）
    std::vector<int> starts((size_t)contourCount), lens((size_t)contourCount);
    int prev = 0;
    for(int c = 0; c < contourCount; ++c) {
        const int end = contourEnds[c];
        if(end <= prev || end > count || end - prev < 3) return false;
        starts[(size_t)c] = prev;
        lens[(size_t)c] = end - prev;
        prev = end;
    }
    if(prev != count) return false; // 轮廓必须恰好覆盖 pts（无缝隙/无多余点）
    std::vector<char> include;
    if(rule == 0) selectNonzeroContours(starts, lens, pts, include);
    else include.assign((size_t)contourCount, 1); // evenodd：全部轮廓参与翻转
    std::vector<VkVertex> v;
    for(int c = 0; c < contourCount; ++c) {
        if(!include[(size_t)c]) continue;
        mvPolygon(v, pts + starts[(size_t)c], lens[(size_t)c]);
    }
    if(v.empty()) return false;
    return pushMaskVertsWith(sEvenoddMaskWrite, v);
}
void ClipPath2DPop() {
    if(GN_Vk.clip2dLevel == 0) return;
    // 状态变更前先封 pending 批（DA-1202-02 同类教训：批按封批时的状态绘制，
    // pop 不封批会把剪裁期画的顶点记到 pop 后的状态上 → 反剪裁/泄漏）。
    if(GN_Vk.vcnt > 0) BatchSwitchScissor();
    GN_Vk.clip2dLevel--;
    GN_Vk.clip2dMask &= (unsigned char)~(1u << GN_Vk.clip2dLevel);
    GN_Vk.stencilRef = GN_Vk.clip2dMask;
    GN_Vk.stencilCmpMask = GN_Vk.clip2dMask;
    GN_Vk.stencilWriteMask = 0;
    GN_Vk.stencilOn = GN_Vk.clip2dLevel > 0;
}
void ClipPath2DReset() {
    if(GN_Vk.vcnt > 0) BatchSwitchScissor(); // 同 Pop：先封批再改状态
    GN_Vk.clip2dLevel = 0;
    GN_Vk.clip2dMask = 0;
    GN_Vk.stencilOn = false;
    GN_Vk.stencilRef = GN_Vk.stencilCmpMask = GN_Vk.stencilWriteMask = 0;
}
bool ClipPath2DActive() { return GN_Vk.clip2dLevel > 0; }

} // namespace GNg
