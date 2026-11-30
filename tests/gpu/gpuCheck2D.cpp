// P1b 2D 四混合验收实现：把 swapchain 回读统一解码为线性 RGBA，再做像素数学。
#include "gpuCheck2D.h"
#include "gpuTestHooks.h"

#include <GN.h>
#include "GN_Vk.h"

#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace GpuCheck {
namespace {

const float kTolerance = 0.012f;

bool Near(float actual, float expected) {
    return std::fabs(actual - expected) <= kTolerance;
}

const char *CompareText(const sFLOAT_PIXEL &p, float r, float g, float b, float a) {
    static char text[192];
    std::snprintf(text, sizeof(text), "actual RGBA=%.3f,%.3f,%.3f,%.3f expected=%.3f,%.3f,%.3f,%.3f",
                  p.r, p.g, p.b, p.a, r, g, b, a);
    return text;
}

void CheckPixel(const char *name, const sFLOAT_PIXEL &p, float r, float g, float b, float a) {
    if(Near(p.r, r) && Near(p.g, g) && Near(p.b, b) && Near(p.a, a)) {
        ReportPass(name, CompareText(p, r, g, b, a));
    } else {
        ReportFail(name, CompareText(p, r, g, b, a));
    }
}

void RunBlendCase(const char *name, unsigned short blendMode, float expectedR, float expectedG,
                  float expectedB, float expectedA, float expectedBgB) {
    const uint32_t width = Extent().width;
    const uint32_t height = Extent().height;
    if(!GNg::GN_VkBeginFrame()) {
        ReportFail(name, "GN_VkBeginFrame failed");
        return;
    }
    // 每帧首绘用 normal(1)，避免 vkDraw2d.cpp 的 static s_lastBlendMode 跨帧残留。
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000080u, 0, 1, 0, 0, 0, 0);
    GNg::ImageDraw(0, (int)(width / 4), (int)(height / 4), (int)(width / 2), (int)(height / 2),
                   0x80800000u, 0, blendMode, 0, 0, 0, 0);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());

    std::vector<uint8_t> pixels;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, pixels)) {
        ReportFail(name, "GN_VkReadBack returned null");
        return;
    }
    CheckPixel(name, SampleSwapchain(pixels, (int)width, (int)(width / 2), (int)(height / 2)),
               expectedR, expectedG, expectedB, expectedA);
    char bgName[96];
    std::snprintf(bgName, sizeof(bgName), "%s.background", name);
    CheckPixel(bgName, SampleSwapchain(pixels, (int)width, (int)(width / 8), (int)(height / 8)),
               0.0f, 0.0f, expectedBgB, 1.0f);
}

// DA-1130-05：>255 批 + 逐批混合正确性。用 scissor 脏标记强制 300 个批边界，
// 偶数格 NORMAL、奇数格 BRIGHT。旧实现批表上限 255 且 flush 只用最后绑定的管线，
// 第 255 批之后的格子会被并入末批、按末批管线绘制 ⇒ 偶数格蓝色偏亮。新实现逐批
// 重绑管线，偶数格 NORMAL(蓝 0.25)、奇数格 BRIGHT(蓝 0.5)。
void RunBatchManyCheck() {
    const uint32_t width = Extent().width, height = Extent().height;
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.batchMany", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000080u, 0, 1, 0, 0, 0, 0); // 蓝底
    const int cols = 20, rows = 15, N = cols * rows; // 300 格
    const int cw = (int)width / cols, ch = (int)height / rows;
    for(int i = 0; i < N; i++) {
        GNg::GN_VkSetScissor(0, 0, (int)width, (int)height, true); // 强制下一笔批边界
        const int cx = i % cols, cy = i / cols;
        const unsigned short blend = (i % 2) ? 2 : 1;
        GNg::ImageDraw(0, cx * cw, cy * ch, cw, ch, 0x80800000u, 0, blend, 0, 0, 0, 0);
    }
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> pixels;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, pixels)) {
        ReportFail("2d.batchMany", "readback failed"); return;
    }
    const float a = 0x80 / 255.0f, s = 0x80 / 255.0f, d = 0x80 / 255.0f;
    // 偶数格 NORMAL：(a*s, 0, (1-a)*d)；奇数格 BRIGHT：(a*s, 0, d)
    const int even = 290, odd = 291;
    const sFLOAT_PIXEL pe = SampleSwapchain(pixels, (int)width, (even % cols) * cw + cw / 2, (even / cols) * ch + ch / 2);
    const sFLOAT_PIXEL po = SampleSwapchain(pixels, (int)width, (odd % cols) * cw + cw / 2, (odd / cols) * ch + ch / 2);
    CheckPixel("2d.batchMany.normal", pe, a * s, 0.0f, (1.0f - a) * d, a);
    CheckPixel("2d.batchMany.bright", po, a * s, 0.0f, d, a);
}

// DA-1130-06：顶点缓冲扩容路径。画 >65536 顶点触发 GrowVBufIfNeeded（新建 GPU 缓冲 +
// 旧缓冲入退休表），验证扩容后末笔几何仍在且无崩溃。
void RunVbufGrowCheck() {
    const uint32_t width = Extent().width, height = Extent().height;
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.vbufGrow", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000080u, 0, 1, 0, 0, 0, 0); // 蓝底
    for(int i = 0; i < 12000; i++) // 12000×6=72000 顶点 > 65536 ⇒ 扩容
        GNg::ImageDraw(0, 0, 0, 1, 1, 0xFF000080u, 0, 1, 0, 0, 0, 0);
    // 末笔：中心红块（扩容后绘制）
    GNg::ImageDraw(0, (int)width / 2 - 10, (int)height / 2 - 10, 20, 20, 0xFF800000u, 0, 0, 0, 0, 0, 0);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> pixels;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, pixels)) {
        ReportFail("2d.vbufGrow", "readback failed"); return;
    }
    const sFLOAT_PIXEL p = SampleSwapchain(pixels, (int)width, (int)width / 2, (int)height / 2);
    CheckPixel("2d.vbufGrow", p, 0x80 / 255.0f, 0.0f, 0.0f, 1.0f);
}

// DA-1130-08：纯色方向性 alpha 渐变。eNEAR_LEFT ⇒ 左透明→右不透明（NULL 混合直写 src）。
void RunAlphaGradientCheck() {
    const uint32_t width = Extent().width, height = Extent().height;
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.alphaGradient", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000000u, 0, 0, 0, 0, 0, 0); // 黑底
    GNg::Draw2DAlphaDirectionSet(1); // eNEAR_LEFT
    const int x = (int)width / 4, y = (int)height / 4, w = (int)width / 2, h = (int)height / 2;
    GNg::ImageDraw(0, x, y, w, h, 0xFF800000u, 0, 0, 0, 0, 0, 0); // 红，alpha 左0→右1
    GNg::Draw2DAlphaDirectionSet(0);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> pixels;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, pixels)) { ReportFail("2d.alphaGradient", "readback failed"); return; }
    const sFLOAT_PIXEL pl = SampleSwapchain(pixels, (int)width, x + 2, y + h / 2);
    const sFLOAT_PIXEL pr = SampleSwapchain(pixels, (int)width, x + w - 3, y + h / 2);
    CheckPixel("2d.alphaGradient.left", pl, 0x80 / 255.0f, 0.0f, 0.0f, 0.0f);
    CheckPixel("2d.alphaGradient.right", pr, 0x80 / 255.0f, 0.0f, 0.0f, 1.0f);
}

// DA-1130-07：BLACK_MASK = dst×(1-srcA)；DST_ALPHA_MASK = src×dstA。
void RunBlendModeChecks() {
    const uint32_t width = Extent().width, height = Extent().height;
    // BLACK_MASK：蓝底(0,0,0.5,1) 上画红 srcA=0.5 ⇒ (0,0,0.25,0.5)
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.blend.blackMask", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000080u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, (int)width / 4, (int)height / 4, (int)width / 2, (int)height / 2, 0x80800000u, 0, 5, 0, 0, 0, 0);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> px;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, px)) { ReportFail("2d.blend.blackMask", "readback failed"); return; }
    CheckPixel("2d.blend.blackMask", SampleSwapchain(px, (int)width, (int)width / 2, (int)height / 2), 0.0f, 0.0f, 0.25f, 0.5f);

    // DST_ALPHA_MASK：底 alpha=0.5 上画红 srcA=1 ⇒ src×dstA=(0.25,0,0,0.5)
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.blend.dstAlphaMask", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0x80000080u, 0, 0, 0, 0, 0, 0); // 蓝 alpha0.5
    GNg::ImageDraw(0, (int)width / 4, (int)height / 4, (int)width / 2, (int)height / 2, 0xFF800000u, 0, 14, 0, 0, 0, 0);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(!ReadSwapchain(0, 0, (int)width, (int)height, px)) { ReportFail("2d.blend.dstAlphaMask", "readback failed"); return; }
    CheckPixel("2d.blend.dstAlphaMask", SampleSwapchain(px, (int)width, (int)width / 2, (int)height / 2), 0.25f, 0.0f, 0.0f, 0.5f);
}

// DA-1130-08：公共 ImageDrawDitherBlur（GN_2D.cpp 旋转抖动叠加）渲染守卫——中心非背景。
void RunDitherBlurCheck() {
    const uint32_t width = Extent().width, height = Extent().height;
    if(!GNg::GN_VkBeginFrame()) { ReportFail("2d.ditherBlur", "BeginFrame failed"); return; }
    GNg::ImageDraw(0, 0, 0, (int)width, (int)height, 0xFF000000u, 0, 0, 0, 0, 0, 0); // 黑底
    GNg::ImageDrawDitherBlur(0, (int)width / 2 - 30, (int)height / 2 - 30, 60, 60, 0xFF800000u, 0, 2, 8, 0.05f);
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    std::vector<uint8_t> px;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, px)) { ReportFail("2d.ditherBlur", "readback failed"); return; }
    const sFLOAT_PIXEL p = SampleSwapchain(px, (int)width, (int)width / 2, (int)height / 2);
    if(p.r > 0.1f) ReportPass("2d.ditherBlur", "center red present (multi-pass jitter rendered)");
    else ReportFail("2d.ditherBlur", "center not drawn");
}

} // namespace

void Run2DChecks() {
    if(!Pipe(GNg::eTEST_PIPE_2D) || !Pipe(GNg::eTEST_PIPE_2D_BRIGHT) || !Pipe(GNg::eTEST_PIPE_2D_MULTIPLY) ||
       !Pipe(GNg::eTEST_PIPE_2D_NULL)) {
        ReportSkip("2d.pipelines", "one or more 2D pipelines missing");
        return;
    }
    // 颜色约定：ARGB。背景 = 半亮蓝，前景 = 半亮红且 alpha=0.5。
    const float alpha = 0x80 / 255.0f;
    const float src = 0x80 / 255.0f;
    const float dst = 0x80 / 255.0f;

    // alpha: (a*src, 0, (1-a)*dst, a)
    RunBlendCase("2d.alpha", 1, alpha * src, 0.0f, (1.0f - alpha) * dst, alpha, dst);
    // bright: 颜色 = src*alpha + dst，alpha 因子 ONE/ZERO
    RunBlendCase("2d.bright", 2, alpha * src, 0.0f, dst, alpha, dst);
    // multiply: 颜色 = src*dst（红×蓝→0）。背景用 NORMAL 单独成批保留蓝 dst
    // （DA-1130-05 修复前 bg/fg 同批被乘成 0，旧期望 0 编码了该 bug）。
    RunBlendCase("2d.multiply", 11, 0.0f, 0.0f, 0.0f, alpha, dst);
    // null: 直接覆盖，不做混合
    RunBlendCase("2d.null", 0, src, 0.0f, 0.0f, alpha, dst);

    RunBatchManyCheck();
    RunVbufGrowCheck();
    RunAlphaGradientCheck();
    RunBlendModeChecks();
    RunDitherBlurCheck();
}

} // namespace GpuCheck
