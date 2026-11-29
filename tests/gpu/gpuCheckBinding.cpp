// gpuCheckBinding.cpp — P2b：canonical 绑定表 → VkDescriptorSetLayout 的 GPU 验收。
//
// 覆盖两条：
//   1) binding.table：纯 CPU 绑定表自检（数量/连续性/类型/阴影例外）通过；
//   2) binding.layouts：在真实设备上创建 set0/set1/set2(UBO/SSBO)/阴影 五个布局，
//      全部非空；销毁后重复销毁安全。增量基础设施，不触碰现有绘制路径。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "vkBindingLayout.h"
#include "vkBindingLayoutGpu.h"
#include "vkLayerDraw.h"
#include "vkRenderQueue.h"
#include "vkShaderProgramGpu.h"

#include "gpuCheckBinding.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

void reportTable() {
    char reason[160] = {0};
    const bool ok = GN3d::ValidateCanonicalBindingTable(reason, sizeof(reason));
    char detail[192];
    std::snprintf(detail, sizeof(detail), "validate=%d %s", (int)ok, ok ? "table consistent" : reason);
    if(ok) ReportPass("binding.table", detail);
    else ReportFail("binding.table", detail);
}

void reportLayouts() {
    GN3d::sVK_BINDING_LAYOUTS layouts;
    std::memset(&layouts, 0, sizeof(layouts));
    const bool created = GN3d::CreateCanonicalBindingLayouts(Dev(), layouts);
    const bool allNonNull = layouts.aScene && layouts.aMaterial && layouts.aSkinUbo &&
                            layouts.aSkinSsbo && layouts.aShadow;
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "create=%d scene=%d material=%d skinUbo=%d skinSsbo=%d shadow=%d", (int)created,
                  (int)(layouts.aScene != VK_NULL_HANDLE), (int)(layouts.aMaterial != VK_NULL_HANDLE),
                  (int)(layouts.aSkinUbo != VK_NULL_HANDLE),
                  (int)(layouts.aSkinSsbo != VK_NULL_HANDLE),
                  (int)(layouts.aShadow != VK_NULL_HANDLE));
    if(created && allNonNull) ReportPass("binding.layouts", detail);
    else ReportFail("binding.layouts", detail);

    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts);
    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts); // 重复销毁安全
}

void reportPipelineLayouts() {
    GN3d::sVK_BINDING_LAYOUTS layouts;
    std::memset(&layouts, 0, sizeof(layouts));
    if(!GN3d::CreateCanonicalBindingLayouts(Dev(), layouts)) {
        ReportFail("binding.pipelineLayouts", "descriptor layouts create failed");
        return;
    }
    GN3d::sVK_BINDING_PIPELINE_LAYOUTS pipeLayouts;
    std::memset(&pipeLayouts, 0, sizeof(pipeLayouts));
    const bool created = GN3d::CreateCanonicalPipelineLayouts(Dev(), layouts, pipeLayouts);
    const bool allNonNull = pipeLayouts.aStatic && pipeLayouts.aSkinnedUbo &&
                            pipeLayouts.aSkinnedSsbo && pipeLayouts.aShadow;
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "create=%d static=%d skinnedUbo=%d skinnedSsbo=%d shadow=%d", (int)created,
                  (int)(pipeLayouts.aStatic != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aSkinnedUbo != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aSkinnedSsbo != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aShadow != VK_NULL_HANDLE));
    if(created && allNonNull) ReportPass("binding.pipelineLayouts", detail);
    else ReportFail("binding.pipelineLayouts", detail);

    GN3d::DestroyCanonicalPipelineLayouts(Dev(), pipeLayouts);
    GN3d::DestroyCanonicalPipelineLayouts(Dev(), pipeLayouts); // 重复销毁安全
    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts);
}

const float kColorTol = 0.05f;

// 沿 X 平移的模型矩阵（列主序，translation 在 m[12]）。
GNg::sMAT44 translateX(float tx) {
    GNg::sMAT44 m;
    GNg::Mat44Identity(&m);
    m.m[12] = tx;
    return m;
}

// canonical 路径画一个 albedo 四边形，中心像素应 ≈ albedo。
void reportLayerCanonical() {
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const float albedo[4] = {0.7f, 0.3f, 0.2f, 1.0f};
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.canonical.pixels", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const bool drew = GNg::GN_VkLayerDrawQuad(identity, identity, albedo, false);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(!drew) {
        ReportFail("layer.canonical.pixels", "GN_VkLayerDrawQuad returned false");
        return;
    }
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadSwapchain(0, 0, width, height, pixels)) {
        ReportFail("layer.canonical.pixels", "swapchain readback failed");
        return;
    }
    const sFLOAT_PIXEL c = SampleSwapchain(pixels, width, width / 2, height / 2);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "RGBA=%.3f,%.3f,%.3f expected 0.700,0.300,0.200", c.r,
                  c.g, c.b);
    if(std::fabs(c.r - 0.7f) <= kColorTol && std::fabs(c.g - 0.3f) <= kColorTol &&
       std::fabs(c.b - 0.2f) <= kColorTol)
        ReportPass("layer.canonical.pixels", detail);
    else
        ReportFail("layer.canonical.pixels", detail);
}

// 同一帧同一层两个不同程序：左 gn.layer（绿 albedo）、右 gn.layer.alt（固定品红）。
void reportMultiShader() {
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const float green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    const float any[4] = {0.2f, 0.4f, 0.6f, 1.0f}; // alt 程序忽略 albedo
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.multiShader.pixels", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const bool left = GNg::GN_VkLayerDrawQuad(identity, translateX(-0.5f), green, false);
    const bool right = GNg::GN_VkLayerDrawQuad(identity, translateX(0.5f), any, true);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(!left || !right) {
        ReportFail("layer.multiShader.pixels", "draw returned false");
        return;
    }
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadSwapchain(0, 0, width, height, pixels)) {
        ReportFail("layer.multiShader.pixels", "swapchain readback failed");
        return;
    }
    const sFLOAT_PIXEL l = SampleSwapchain(pixels, width, width / 4, height / 2);
    const sFLOAT_PIXEL r = SampleSwapchain(pixels, width, 3 * width / 4, height / 2);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "left=%.3f,%.3f,%.3f (exp 0,1,0) right=%.3f,%.3f,%.3f (exp 1,0,1)", l.r, l.g,
                  l.b, r.r, r.g, r.b);
    const bool leftOk = std::fabs(l.r) <= kColorTol && std::fabs(l.g - 1.0f) <= kColorTol &&
                        std::fabs(l.b) <= kColorTol;
    const bool rightOk = std::fabs(r.r - 1.0f) <= kColorTol && std::fabs(r.g) <= kColorTol &&
                         std::fabs(r.b - 1.0f) <= kColorTol;
    if(leftOk && rightOk) ReportPass("layer.multiShader.pixels", detail);
    else ReportFail("layer.multiShader.pixels", detail);
    GNg::GN_VkLayerDrawShutdown();
}

// P4：同一物体进两层（FORWARD_OPAQUE + FORWARD_ALPHA），逐层程序覆盖，两趟各用不同程序。
// 帧 1 只 flush 不透明层 → 绿；帧 2 flush 两层（透明层用 alt 品红覆盖）→ 品红。
void reportMultiPass() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.multiPass.order", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkLayerProgram();
    greenMat.aUbo.aAlbedo[0] = 0.0f;
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[2] = 0.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;

    GN3d::sRENDER_ITEM item{};
    item.aVertices = verts;
    item.aVertexCount = 4;
    item.aIndices = indices;
    item.aIndexCount = 6;
    item.aModelMatrix = identity;
    item.aMaterial = &greenMat;
    item.aLayerMask = (1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE) |
                      (1u << (uint32_t)GN3d::eLAYER_FORWARD_ALPHA);
    item.aLayerProgram[GN3d::eLAYER_FORWARD_OPAQUE] = GNg::GN_VkLayerProgram();
    item.aLayerProgram[GN3d::eLAYER_FORWARD_ALPHA] = GNg::GN_VkLayerAltProgram();

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, item, reason, sizeof(reason))) {
        ReportFail("layer.multiPass.order", reason);
        return;
    }
    // 同一项必须同时出现在两层（层掩码解析 + 逐层入口存在）。
    const uint32_t opaqueCount = GN3d::countRenderLayer(&queue, GN3d::eLAYER_FORWARD_OPAQUE);
    const uint32_t alphaCount = GN3d::countRenderLayer(&queue, GN3d::eLAYER_FORWARD_ALPHA);

    const int width = (int)Extent().width, height = (int)Extent().height;
    float frame1[3] = {0, 0, 0}, frame2[3] = {0, 0, 0};
    uint32_t drawnOpaque = 0, drawnAlpha = 0;
    for(int frame = 0; frame < 2; ++frame) {
        if(!GNg::GN_VkBeginFrame()) {
            ReportFail("layer.multiPass.order", "GN_VkBeginFrame failed");
            return;
        }
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        drawnOpaque = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
        if(frame == 1)
            drawnAlpha = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_ALPHA, identity);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        std::vector<uint8_t> pixels;
        if(!ReadSwapchain(0, 0, width, height, pixels)) {
            ReportFail("layer.multiPass.order", "swapchain readback failed");
            return;
        }
        const sFLOAT_PIXEL c = SampleSwapchain(pixels, width, width / 2, height / 2);
        float *dst = frame == 0 ? frame1 : frame2;
        dst[0] = c.r; dst[1] = c.g; dst[2] = c.b;
    }
    char detail[256];
    std::snprintf(detail, sizeof(detail),
                  "counts opaque=%u alpha=%u drawn=%u/%u f1=%.2f,%.2f,%.2f (exp 0,1,0) "
                  "f2=%.2f,%.2f,%.2f (exp 1,0,1)",
                  opaqueCount, alphaCount, drawnOpaque, drawnAlpha, frame1[0], frame1[1], frame1[2],
                  frame2[0], frame2[1], frame2[2]);
    const bool countsOk = opaqueCount == 1 && alphaCount == 1 && drawnOpaque == 1 && drawnAlpha == 1;
    const bool f1Green = std::fabs(frame1[0]) <= kColorTol && std::fabs(frame1[1] - 1.0f) <= kColorTol &&
                         std::fabs(frame1[2]) <= kColorTol;
    const bool f2Magenta = std::fabs(frame2[0] - 1.0f) <= kColorTol && std::fabs(frame2[1]) <= kColorTol &&
                           std::fabs(frame2[2] - 1.0f) <= kColorTol;
    if(countsOk && f1Green && f2Magenta) ReportPass("layer.multiPass.order", detail);
    else ReportFail("layer.multiPass.order", detail);
    GNg::GN_VkRenderQueueShutdown();
}

// P4 透明层真 alpha 混合：不透明黑底四边形 + 50% 透明白四边形叠在其上 → 中心 0.5 灰。
// 无混合时会得到白（1.0）；标准 srcAlpha/oneMinusSrcAlpha 混合得 0.5。
void reportBlend() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.blend.order", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE blackMat{};
    blackMat.aProgram = GNg::GN_VkLayerProgram();
    blackMat.aUbo.aAlbedo[0] = 0.0f;
    blackMat.aUbo.aAlbedo[1] = 0.0f;
    blackMat.aUbo.aAlbedo[2] = 0.0f;
    blackMat.aUbo.aAlbedo[3] = 1.0f;
    GN3d::sMATERIAL_INSTANCE whiteMat{};
    whiteMat.aProgram = GNg::GN_VkLayerProgram();
    whiteMat.aUbo.aAlbedo[0] = 1.0f;
    whiteMat.aUbo.aAlbedo[1] = 1.0f;
    whiteMat.aUbo.aAlbedo[2] = 1.0f;
    whiteMat.aUbo.aAlbedo[3] = 0.5f;

    GN3d::sRENDER_ITEM opaqueItem{};
    opaqueItem.aVertices = verts;
    opaqueItem.aVertexCount = 4;
    opaqueItem.aIndices = indices;
    opaqueItem.aIndexCount = 6;
    opaqueItem.aModelMatrix = identity;
    opaqueItem.aMaterial = &blackMat;
    opaqueItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;
    GN3d::sRENDER_ITEM alphaItem{};
    alphaItem = opaqueItem;
    alphaItem.aMaterial = &whiteMat;
    alphaItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_ALPHA;

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, opaqueItem, reason, sizeof(reason)) ||
       !GN3d::submitRenderItem(&queue, alphaItem, reason, sizeof(reason))) {
        ReportFail("layer.blend.order", reason);
        return;
    }
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.blend.order", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const uint32_t drawnOpaque = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
    const uint32_t drawnAlpha = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_ALPHA, identity);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadSwapchain(0, 0, width, height, pixels)) {
        ReportFail("layer.blend.order", "swapchain readback failed");
        return;
    }
    const sFLOAT_PIXEL c = SampleSwapchain(pixels, width, width / 2, height / 2);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "drawn=%u/%u RGBA=%.3f,%.3f,%.3f expected 0.5,0.5,0.5",
                  drawnOpaque, drawnAlpha, c.r, c.g, c.b);
    if(drawnOpaque == 1 && drawnAlpha == 1 && std::fabs(c.r - 0.5f) <= kColorTol &&
       std::fabs(c.g - 0.5f) <= kColorTol && std::fabs(c.b - 0.5f) <= kColorTol)
        ReportPass("layer.blend.order", detail);
    else ReportFail("layer.blend.order", detail);
    GNg::GN_VkRenderQueueShutdown();
}

// P4 描边趟：主体绿四边形（前向不透明）+ 外扩黑壳（描边层，gn.outline 外部程序）。
// 中心像素绿（壳被深度拒），轮廓外像素黑（壳在远平面处通过）。
void reportOutline() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.outline.pixels", "GN_VkRenderQueueInit failed");
        return;
    }
    GN3d::sSHADER_LOAD_DESC desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.aName = "gn.outline";
    desc.aVertexFormat = GN3d::eVF_STATIC;
    desc.aLayoutVersion = GN3d::kBindingLayoutVersion;
    desc.aEntryCount = 1;
    desc.aEntries[0].aLayer = GN3d::eLAYER_OUTLINE;
    desc.aEntries[0].aVertPath = "assets/shaders/gn3d_outline.vert.spv";
    desc.aEntries[0].aFragPath = "assets/shaders/gn3d_layer.frag.spv";
    desc.aEntries[0].aPushConstantSize = 80;
    char err[160] = {0};
    if(!GN3d::LoadShaderProgramGpu(desc, err, sizeof(err))) {
        ReportFail("layer.outline.pixels", err);
        return;
    }
    const GN3d::sSHADER_PROGRAM *outlineProg = GN3d::FindShaderProgramGpu("gn.outline");

    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkLayerProgram();
    greenMat.aUbo.aAlbedo[0] = 0.0f;
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[2] = 0.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;
    GN3d::sMATERIAL_INSTANCE blackMat{};
    blackMat.aProgram = outlineProg;
    blackMat.aUbo.aAlbedo[0] = 0.0f;
    blackMat.aUbo.aAlbedo[1] = 0.0f;
    blackMat.aUbo.aAlbedo[2] = 0.0f;
    blackMat.aUbo.aAlbedo[3] = 1.0f;

    GN3d::sRENDER_ITEM bodyItem{};
    bodyItem.aVertices = verts;
    bodyItem.aVertexCount = 4;
    bodyItem.aIndices = indices;
    bodyItem.aIndexCount = 6;
    bodyItem.aModelMatrix = identity;
    bodyItem.aMaterial = &greenMat;
    bodyItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;
    GN3d::sRENDER_ITEM outlineItem{};
    outlineItem = bodyItem;
    outlineItem.aMaterial = &blackMat;
    outlineItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_OUTLINE;

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, bodyItem, reason, sizeof(reason)) ||
       !GN3d::submitRenderItem(&queue, outlineItem, reason, sizeof(reason))) {
        ReportFail("layer.outline.pixels", reason);
        return;
    }
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.outline.pixels", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const uint32_t drawnBody = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
    const uint32_t drawnOutline = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_OUTLINE, identity);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadSwapchain(0, 0, width, height, pixels)) {
        ReportFail("layer.outline.pixels", "swapchain readback failed");
        return;
    }
    const sFLOAT_PIXEL center = SampleSwapchain(pixels, width, width / 2, height / 2);
    const sFLOAT_PIXEL border = SampleSwapchain(pixels, width, width / 5, height / 2);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "drawn=%u/%u center=%.2f,%.2f,%.2f (exp 0,1,0) border=%.2f,%.2f,%.2f (exp 0,0,0)",
                  drawnBody, drawnOutline, center.r, center.g, center.b, border.r, border.g, border.b);
    const bool centerGreen = std::fabs(center.r) <= kColorTol && std::fabs(center.g - 1.0f) <= kColorTol &&
                             std::fabs(center.b) <= kColorTol;
    const bool borderBlack = std::fabs(border.r) <= kColorTol && std::fabs(border.g) <= kColorTol &&
                             std::fabs(border.b) <= kColorTol;
    if(drawnBody == 1 && drawnOutline == 1 && centerGreen && borderBlack)
        ReportPass("layer.outline.pixels", detail);
    else ReportFail("layer.outline.pixels", detail);
    GN3d::UnloadShaderProgramGpu("gn.outline");
    GN3d::ShutdownShaderProgramsGpu();
    GNg::GN_VkRenderQueueShutdown();
}

// P4 阴影趟：同一物体进 SHADOW + FORWARD_OPAQUE，4 级 cascade 各 flush 一次同一队列，
// 回读 4 层阴影图中心深度各有值（~0.5），前向像素绿。证明逐物体多 pass 含阴影。
void reportShadowCascades() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.shadow.cascades", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkLayerProgram();
    greenMat.aUbo.aAlbedo[0] = 0.0f;
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[2] = 0.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;

    GN3d::sRENDER_ITEM item{};
    item.aVertices = verts;
    item.aVertexCount = 4;
    item.aIndices = indices;
    item.aIndexCount = 6;
    item.aModelMatrix = identity;
    item.aMaterial = &greenMat;
    item.aLayerMask = (1u << (uint32_t)GN3d::eLAYER_SHADOW) |
                      (1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE);
    item.aLayerProgram[GN3d::eLAYER_SHADOW] = GNg::GN_VkShadowProgram();

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, item, reason, sizeof(reason))) {
        ReportFail("layer.shadow.cascades", reason);
        return;
    }
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.shadow.cascades", "GN_VkBeginFrame failed");
        return;
    }
    uint32_t shadowDrawn[4] = {0, 0, 0, 0};
    for(uint32_t c = 0; c < 4; ++c)
        shadowDrawn[c] = GNg::GN_VkFlushShadowLayer(queue, identity, c);
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const uint32_t drawnForward = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());

    const uint32_t sm = Hooks().shadowMapSize;
    float minDepth[4] = {1, 1, 1, 1};
    bool readOk = true;
    for(uint32_t c = 0; c < 4; ++c) {
        std::vector<float> depth;
        if(!ReadDepthImageLayer(Hooks().shadowImage, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                                sm, sm, c, depth)) {
            readOk = false;
            break;
        }
        // 每级阴影图须有非背景深度（背景清除值 1.0）：证明几何渲染进了该级。
        float mn = 1.0f;
        for(size_t k = 0; k < depth.size(); ++k)
            if(depth[k] < mn) mn = depth[k];
        minDepth[c] = mn;
    }
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    float fwd[3] = {0, 0, 0};
    if(ReadSwapchain(0, 0, width, height, pixels)) {
        const sFLOAT_PIXEL fc = SampleSwapchain(pixels, width, width / 2, height / 2);
        fwd[0] = fc.r; fwd[1] = fc.g; fwd[2] = fc.b;
    }
    char detail[256];
    std::snprintf(detail, sizeof(detail),
                  "drawn=%u/%u/%u/%u fwd=%u minDepth=%.2f,%.2f,%.2f,%.2f (exp<0.99) fwdRGB=%.2f,%.2f,%.2f",
                  shadowDrawn[0], shadowDrawn[1], shadowDrawn[2], shadowDrawn[3], drawnForward,
                  minDepth[0], minDepth[1], minDepth[2], minDepth[3], fwd[0], fwd[1], fwd[2]);
    bool cascadesOk = readOk;
    for(uint32_t c = 0; c < 4; ++c)
        cascadesOk = cascadesOk && shadowDrawn[c] == 1 && minDepth[c] < 0.99f;
    const bool fwdGreen = std::fabs(fwd[0]) <= kColorTol && std::fabs(fwd[1] - 1.0f) <= kColorTol &&
                          std::fabs(fwd[2]) <= kColorTol;
    if(cascadesOk && drawnForward == 1 && fwdGreen) ReportPass("layer.shadow.cascades", detail);
    else ReportFail("layer.shadow.cascades", detail);
    GNg::GN_VkRenderQueueShutdown();
}

// P4 G-Buffer 趟：物体进 GBUFFER 层经队列绘制，回读 gAlbedoMetal（sRGB 解码）≈ albedo。
void reportGBuffer() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.gbuffer.mrt", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2}; // G-Buffer CCW 正面绕序
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));

    GN3d::sMATERIAL_INSTANCE mat{};
    mat.aProgram = GNg::GN_VkGBufferProgram();
    mat.aUbo.aAlbedo[0] = 0.9f;
    mat.aUbo.aAlbedo[1] = 0.1f;
    mat.aUbo.aAlbedo[2] = 0.2f;
    mat.aUbo.aAlbedo[3] = 1.0f;
    mat.aUbo.aPbr[0] = 0.5f; // roughness
    mat.aUbo.aPbr[1] = 0.0f; // metallic
    mat.aUbo.aPbr[2] = 1.0f; // ao

    GN3d::sRENDER_ITEM item{};
    item.aVertices = verts;
    item.aVertexCount = 4;
    item.aIndices = indicesBA;
    item.aIndexCount = 6;
    item.aModelMatrix = identity;
    item.aMaterial = &mat;
    item.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_GBUFFER;
    item.aLayerProgram[GN3d::eLAYER_GBUFFER] = GNg::GN_VkGBufferProgram();

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, item, reason, sizeof(reason))) {
        ReportFail("layer.gbuffer.mrt", reason);
        return;
    }
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("layer.gbuffer.mrt", "GN_VkBeginFrame failed");
        return;
    }
    const uint32_t drawn = GNg::GN_VkFlushGBufferLayer(queue, identity, eye, &light, sizeof(light));
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());

    std::vector<uint8_t> albedo;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadColorImage(Hooks().gAlbedoMetalImage, VK_FORMAT_R8G8B8A8_SRGB,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, albedo)) {
        ReportFail("layer.gbuffer.mrt", "albedo readback failed");
        return;
    }
    const size_t offset = ((size_t)(height / 2) * width + width / 2) * 4u;
    const float r = GN3d::srgbDecode((float)albedo[offset + 0] / 255.0f);
    const float g = GN3d::srgbDecode((float)albedo[offset + 1] / 255.0f);
    const float b = GN3d::srgbDecode((float)albedo[offset + 2] / 255.0f);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "drawn=%u gbufferAlbedo=%.3f,%.3f,%.3f expected 0.9,0.1,0.2",
                  drawn, r, g, b);
    if(drawn == 1 && std::fabs(r - 0.9f) < 0.02f && std::fabs(g - 0.1f) < 0.02f &&
       std::fabs(b - 0.2f) < 0.02f)
        ReportPass("layer.gbuffer.mrt", detail);
    else ReportFail("layer.gbuffer.mrt", detail);
    GNg::GN_VkRenderQueueShutdown();
}

GNg::sMAT44 translateZ(float tz) {
    GNg::sMAT44 m;
    GNg::Mat44Identity(&m);
    m.m[14] = tz;
    return m;
}

// P6 混排：延迟绿四边形（z=0.5）+ 前向红四边形。更近（z=0）覆盖→红主导；
// 更远（z=0.8）被延迟深度遮挡→绿主导。回读 hdrImage（RGBA16F）中心判定。
void reportDeferredMixed() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("path.deferred.mixed", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2}; // G-Buffer CCW
    const uint32_t indicesAB[6] = {0, 1, 2, 0, 2, 3}; // 前向
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkGBufferProgram();
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;
    greenMat.aUbo.aPbr[2] = 1.0f;
    GN3d::sMATERIAL_INSTANCE redMat{};
    redMat.aProgram = GNg::GN_VkLayerProgram();
    redMat.aUbo.aAlbedo[0] = 1.0f;
    redMat.aUbo.aAlbedo[3] = 1.0f;

    float result[2][3] = {{0, 0, 0}, {0, 0, 0}};
    uint32_t drawnG[2] = {0, 0}, drawnF[2] = {0, 0};
    for(int frame = 0; frame < 2; ++frame) {
        const float forwardTz = frame == 0 ? 0.0f : 0.8f;
        GN3d::sRENDER_ITEM deferred{};
        deferred.aVertices = verts;
        deferred.aVertexCount = 4;
        deferred.aIndices = indicesBA;
        deferred.aIndexCount = 6;
        deferred.aModelMatrix = translateZ(0.5f);
        deferred.aMaterial = &greenMat;
        deferred.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_GBUFFER;
        deferred.aLayerProgram[GN3d::eLAYER_GBUFFER] = GNg::GN_VkGBufferProgram();
        GN3d::sRENDER_ITEM forward{};
        forward.aVertices = verts;
        forward.aVertexCount = 4;
        forward.aIndices = indicesAB;
        forward.aIndexCount = 6;
        forward.aModelMatrix = translateZ(forwardTz);
        forward.aMaterial = &redMat;
        forward.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;

        GN3d::sRENDER_QUEUE queue;
        GN3d::resetRenderQueue(&queue);
        char reason[128];
        if(!GN3d::submitRenderItem(&queue, deferred, reason, sizeof(reason)) ||
           !GN3d::submitRenderItem(&queue, forward, reason, sizeof(reason))) {
            ReportFail("path.deferred.mixed", reason);
            return;
        }
        if(!GNg::GN_VkBeginFrame()) {
            ReportFail("path.deferred.mixed", "GN_VkBeginFrame failed");
            return;
        }
        drawnG[frame] = GNg::GN_VkFlushGBufferLayer(queue, identity, eye, &light, sizeof(light));
        drawnF[frame] = GNg::GN_VkFlushMixedLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());

        std::vector<uint8_t> hdr;
        const int width = (int)Extent().width, height = (int)Extent().height;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr)) {
            ReportFail("path.deferred.mixed", "hdr readback failed");
            return;
        }
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        result[frame][0] = HalfToFloat(rh[0]);
        result[frame][1] = HalfToFloat(rh[1]);
        result[frame][2] = HalfToFloat(rh[2]);
    }
    char detail[256];
    std::snprintf(detail, sizeof(detail),
                  "drawnG=%u/%u drawnF=%u/%u nearer=%.2f,%.2f,%.2f (r>g) farther=%.2f,%.2f,%.2f (g>r)",
                  drawnG[0], drawnG[1], drawnF[0], drawnF[1], result[0][0], result[0][1], result[0][2],
                  result[1][0], result[1][1], result[1][2]);
    const bool nearerRed = drawnG[0] == 1 && drawnF[0] == 1 && result[0][0] > result[0][1] + 0.1f;
    const bool fartherGreen = drawnG[1] == 1 && drawnF[1] == 1 && result[1][1] > result[1][0] + 0.05f;
    if(nearerRed && fartherGreen) ReportPass("path.deferred.mixed", detail);
    else ReportFail("path.deferred.mixed", detail);
    GNg::GN_VkRenderQueueShutdown();
}

} // namespace

// P4 描边宽度参数化：外扩系数走材质 aCustom[0].x → push override0.x。scale 1.4 时 NDC 0.8
// 处仍是背景（外扩壳 [-0.7,0.7] 未及）；scale 2.2 处该点落在黑边框内（[-1.1,1.1]）。
void reportOutlineWidth() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.outline.width", "GN_VkRenderQueueInit failed");
        return;
    }
    GN3d::sSHADER_LOAD_DESC desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.aName = "gn.outline.width";
    desc.aVertexFormat = GN3d::eVF_STATIC;
    desc.aLayoutVersion = GN3d::kBindingLayoutVersion;
    desc.aEntryCount = 1;
    desc.aEntries[0].aLayer = GN3d::eLAYER_OUTLINE;
    desc.aEntries[0].aVertPath = "assets/shaders/gn3d_outline.vert.spv";
    desc.aEntries[0].aFragPath = "assets/shaders/gn3d_layer.frag.spv";
    desc.aEntries[0].aPushConstantSize = 80;
    char err[160] = {0};
    if(!GN3d::LoadShaderProgramGpu(desc, err, sizeof(err))) {
        ReportFail("layer.outline.width", err);
        return;
    }
    const GN3d::sSHADER_PROGRAM *outlineProg = GN3d::FindShaderProgramGpu("gn.outline.width");

    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkLayerProgram();
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;
    GN3d::sMATERIAL_INSTANCE blackMat{};
    blackMat.aProgram = outlineProg;
    blackMat.aUbo.aAlbedo[3] = 1.0f;

    GN3d::sRENDER_ITEM bodyItem{};
    bodyItem.aVertices = verts;
    bodyItem.aVertexCount = 4;
    bodyItem.aIndices = indices;
    bodyItem.aIndexCount = 6;
    bodyItem.aModelMatrix = identity;
    bodyItem.aMaterial = &greenMat;
    bodyItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;
    GN3d::sRENDER_ITEM outlineItem{};
    outlineItem = bodyItem;
    outlineItem.aMaterial = &blackMat;
    outlineItem.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_OUTLINE;

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, bodyItem, reason, sizeof(reason)) ||
       !GN3d::submitRenderItem(&queue, outlineItem, reason, sizeof(reason))) {
        ReportFail("layer.outline.width", reason);
        return;
    }
    const int width = (int)Extent().width, height = (int)Extent().height;
    const float scales[2] = {1.4f, 2.2f};
    sFLOAT_PIXEL sample[2];
    for(int mode = 0; mode < 2; ++mode) {
        blackMat.aUbo.aCustom[0][0] = scales[mode]; // 外扩系数
        if(!GNg::GN_VkBeginFrame()) {
            ReportFail("layer.outline.width", "GN_VkBeginFrame failed");
            return;
        }
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
        GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_OUTLINE, identity);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        std::vector<uint8_t> pixels;
        if(!ReadSwapchain(0, 0, width, height, pixels)) {
            ReportFail("layer.outline.width", "swapchain readback failed");
            return;
        }
        sample[mode] = SampleSwapchain(pixels, width, (int)(0.9f * (float)width), height / 2);
    }
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "scale1.4=%.2f,%.2f,%.2f (exp bg 0.05,0.05,0.10) scale2.2=%.2f,%.2f,%.2f (exp 0,0,0)",
                  sample[0].r, sample[0].g, sample[0].b, sample[1].r, sample[1].g, sample[1].b);
    const bool narrowBg = std::fabs(sample[0].r - 0.05f) <= kColorTol &&
                          std::fabs(sample[0].g - 0.05f) <= kColorTol &&
                          std::fabs(sample[0].b - 0.10f) <= kColorTol;
    const bool wideBlack = std::fabs(sample[1].r) <= kColorTol &&
                           std::fabs(sample[1].g) <= kColorTol && std::fabs(sample[1].b) <= kColorTol;
    if(narrowBg && wideBlack) ReportPass("layer.outline.width", detail);
    else ReportFail("layer.outline.width", detail);
    GN3d::UnloadShaderProgramGpu("gn.outline.width");
    GN3d::ShutdownShaderProgramsGpu();
    GNg::GN_VkRenderQueueShutdown();
}

// P6 混排 MSAA 验收：延迟绿背景 + 前向红四边形（垂直边落在像素中心），MSAA resolve 使
// 边缘像素呈红绿中间色（单采样会是纯红或纯绿的硬边）。左纯红 / 边缘中间 / 右绿三段判定。
void reportDeferredMixedMsaa() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("path.deferred.mixed.msaa", "GN_VkRenderQueueInit failed");
        return;
    }
    const int width = (int)Extent().width, height = (int)Extent().height;
    // 前向红四边形：x∈[-1, 1/width]，垂直边 NDC 1/width 恰落在中心像素中部 → 部分覆盖。
    const float edgeX = 1.0f / (float)width;
    const float fwdVerts[12] = {-1.0f, -1.0f, 0.0f, edgeX, -1.0f, 0.0f,
                                edgeX, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f};
    const float bgVerts[12] = {-1.0f, -1.0f, 0.0f, 1.0f, -1.0f, 0.0f,
                               1.0f, 1.0f, 0.0f, -1.0f, 1.0f, 0.0f};
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    const uint32_t indicesAB[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkGBufferProgram();
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;
    greenMat.aUbo.aPbr[2] = 1.0f;
    GN3d::sMATERIAL_INSTANCE redMat{};
    redMat.aProgram = GNg::GN_VkLayerProgram();
    redMat.aUbo.aAlbedo[0] = 1.0f;
    redMat.aUbo.aAlbedo[3] = 1.0f;

    GN3d::sRENDER_ITEM deferred{};
    deferred.aVertices = bgVerts;
    deferred.aVertexCount = 4;
    deferred.aIndices = indicesBA;
    deferred.aIndexCount = 6;
    deferred.aModelMatrix = translateZ(0.5f);
    deferred.aMaterial = &greenMat;
    deferred.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_GBUFFER;
    deferred.aLayerProgram[GN3d::eLAYER_GBUFFER] = GNg::GN_VkGBufferProgram();
    GN3d::sRENDER_ITEM forward{};
    forward.aVertices = fwdVerts;
    forward.aVertexCount = 4;
    forward.aIndices = indicesAB;
    forward.aIndexCount = 6;
    forward.aModelMatrix = identity;
    forward.aMaterial = &redMat;
    forward.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, deferred, reason, sizeof(reason)) ||
       !GN3d::submitRenderItem(&queue, forward, reason, sizeof(reason))) {
        ReportFail("path.deferred.mixed.msaa", reason);
        return;
    }
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail("path.deferred.mixed.msaa", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkFlushGBufferLayer(queue, identity, eye, &light, sizeof(light));
    GNg::GN_VkFlushMixedLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());

    std::vector<uint8_t> hdr;
    if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr)) {
        ReportFail("path.deferred.mixed.msaa", "hdr readback failed");
        return;
    }
    auto sample = [&](int x) -> sFLOAT_PIXEL {
        const size_t off = ((size_t)(height / 2) * width + (size_t)x) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        sFLOAT_PIXEL p;
        p.r = HalfToFloat(rh[0]);
        p.g = HalfToFloat(rh[1]);
        p.b = HalfToFloat(rh[2]);
        return p;
    };
    const sFLOAT_PIXEL left = sample(width / 4);     // 纯红（完全覆盖）
    const sFLOAT_PIXEL edge = sample(width / 2);     // 边缘（部分覆盖 → 中间色）
    const sFLOAT_PIXEL right = sample(width * 3 / 4); // 绿背景
    char detail[256];
    std::snprintf(detail, sizeof(detail),
                  "left=%.2f,%.2f edge=%.2f,%.2f right=%.2f,%.2f (edge 需 0.1<r<0.9 且 g>0.05)",
                  left.r, left.g, edge.r, edge.g, right.r, right.g);
    const bool leftRed = left.r > 0.8f && left.g < 0.1f;
    const bool edgeBlend = edge.r > 0.1f && edge.r < 0.9f && edge.g > 0.05f;
    const bool rightGreen = right.g > right.r + 0.05f;
    if(leftRed && edgeBlend && rightGreen) ReportPass("path.deferred.mixed.msaa", detail);
    else ReportFail("path.deferred.mixed.msaa", detail);
    GNg::GN_VkRenderQueueShutdown();
}

// P6 v1 边界消除：完整 VkVertex3D（stride 44）几何项与 vec3（stride 0）项前向渲染逐像素一致。
// 前向 canonical 管线统一 stride 44；vec3 项上传时展开（补法线 +Z/切线 +X），完整项直接拷贝。
void reportFullVertex() {
    if(!GNg::GN_VkRenderQueueInit()) {
        ReportFail("layer.fullVertex", "GN_VkRenderQueueInit failed");
        return;
    }
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::VkVertex3D fullVerts[4];
    for(int i = 0; i < 4; ++i) {
        std::memset(&fullVerts[i], 0, sizeof(fullVerts[i]));
        fullVerts[i].px = verts[i * 3];
        fullVerts[i].py = verts[i * 3 + 1];
        fullVerts[i].pz = verts[i * 3 + 2];
        fullVerts[i].nz = 1.0f;
        fullVerts[i].tx = 1.0f;
        fullVerts[i].u = 0.5f;
        fullVerts[i].v = 0.5f;
    }
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE greenMat{};
    greenMat.aProgram = GNg::GN_VkLayerProgram();
    greenMat.aUbo.aAlbedo[0] = 0.0f;
    greenMat.aUbo.aAlbedo[1] = 1.0f;
    greenMat.aUbo.aAlbedo[2] = 0.0f;
    greenMat.aUbo.aAlbedo[3] = 1.0f;

    const int width = (int)Extent().width, height = (int)Extent().height;
    std::vector<uint8_t> vec3Pixels, fullPixels;
    uint32_t drawnVec3 = 0, drawnFull = 0;
    for(int mode = 0; mode < 2; ++mode) {
        GN3d::sRENDER_ITEM item{};
        item.aVertices = (mode == 0) ? (const void *)verts : (const void *)fullVerts;
        item.aVertexCount = 4;
        item.aVertexStride = (mode == 0) ? 0u : 44u;
        item.aIndices = indices;
        item.aIndexCount = 6;
        item.aModelMatrix = identity;
        item.aMaterial = &greenMat;
        item.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;
        GN3d::sRENDER_QUEUE queue;
        GN3d::resetRenderQueue(&queue);
        char reason[128];
        if(!GN3d::submitRenderItem(&queue, item, reason, sizeof(reason))) {
            ReportFail("layer.fullVertex", reason);
            return;
        }
        if(!GNg::GN_VkBeginFrame()) {
            ReportFail("layer.fullVertex", "GN_VkBeginFrame failed");
            return;
        }
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        const uint32_t drew = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        if(mode == 0) drawnVec3 = drew;
        else drawnFull = drew;
        std::vector<uint8_t> &dst = (mode == 0) ? vec3Pixels : fullPixels;
        if(!ReadSwapchain(0, 0, width, height, dst)) {
            ReportFail("layer.fullVertex", "swapchain readback failed");
            return;
        }
    }
    unsigned maxDiff = 0;
    if(vec3Pixels.size() == fullPixels.size()) {
        for(size_t i = 0; i < vec3Pixels.size(); ++i) {
            const unsigned d = (unsigned)std::abs((int)vec3Pixels[i] - (int)fullPixels[i]);
            if(d > maxDiff) maxDiff = d;
        }
    } else {
        maxDiff = 255;
    }
    const sFLOAT_PIXEL c = SampleSwapchain(fullPixels, width, width / 2, height / 2);
    char detail[192];
    std::snprintf(detail, sizeof(detail),
                  "drawn=%u/%u maxDiff=%u center=%.2f,%.2f,%.2f (exp 0,1,0)", drawnVec3, drawnFull,
                  maxDiff, c.r, c.g, c.b);
    const bool greenOk = std::fabs(c.r) <= kColorTol && std::fabs(c.g - 1.0f) <= kColorTol &&
                         std::fabs(c.b) <= kColorTol;
    if(drawnVec3 == 1 && drawnFull == 1 && maxDiff <= 2 && greenOk)
        ReportPass("layer.fullVertex", detail);
    else
        ReportFail("layer.fullVertex", detail);
    GNg::GN_VkRenderQueueShutdown();
}

void RunBindingChecks() {
    if(!EngineReady()) {
        ReportSkip("binding.setup", "GN_Vk not initialized");
        return;
    }
    reportTable();
    reportLayouts();
    reportPipelineLayouts();
    reportLayerCanonical();
    reportMultiShader();
    reportMultiPass();
    reportBlend();
    reportOutline();
    reportOutlineWidth();
    reportGBuffer();
    reportDeferredMixed();
    reportDeferredMixedMsaa();
    reportFullVertex();
}

void RunShadowCascadeCheck() {
    if(!EngineReady()) {
        ReportSkip("layer.shadow.cascades", "GN_Vk not initialized");
        return;
    }
    reportShadowCascades();
}

} // namespace GpuCheck