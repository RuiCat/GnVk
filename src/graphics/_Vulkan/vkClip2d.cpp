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
    int idx = blendIdx(blendmode);
    if(GN_Vk.rtInProgress) {
        // P5：当前 RT 变体管线组优先（samples/is3d/load 匹配），回退旧 rtPipeline
        if(GN_Vk.rtCurVariant >= 0 && GN_Vk.rtVariants[GN_Vk.rtCurVariant].pipe[idx])
            return GN_Vk.rtVariants[GN_Vk.rtCurVariant].pipe[idx];
        if(GN_Vk.rtPipeline[idx]) return GN_Vk.rtPipeline[idx];
    }
    if(GN_Vk.clip2dLevel > 0 && GN_Vk.ovClipPipeline[idx]) return GN_Vk.ovClipPipeline[idx];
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
    if(maskWrite) {
        d.aCustomBlend = false; d.aBlend = GN3d::eBLEND_NONE;
        d.aColorWrite = false;
        d.aStencilTest = true;
        d.aStencilCompare = VK_COMPARE_OP_EQUAL; // compareMask=0 时恒真（首层）
        d.aStencilPassOp = VK_STENCIL_OP_REPLACE;
        d.aStencilDynamic = true;
        *maskWrite = GN_Vk.aPipelineCache.GetOrCreate(d);
        if(!*maskWrite) return false;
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
bool pushMaskVerts(const std::vector<VkVertex> &v) {
    if(v.empty()) return false;
    if(!GN_Vk.initialized || !GN_Vk.inRenderPass || GN_Vk.rtInProgress) return false;
    if(GN_Vk.clip2dLevel >= 8) return false;
    if(GN_Vk.ovMaskWrite == VK_NULL_HANDLE) return false;
    FlushVertexBatch();
    BatchSwitchPipeline(GN_Vk.ovMaskWrite); // vcnt==0 → 不封批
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
