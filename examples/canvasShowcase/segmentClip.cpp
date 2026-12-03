// segmentClip.cpp — 展示段3：剪裁（全局 scissor 矩形剪裁 + 路径 stencil 剪裁 + 嵌套）。
//
// 视觉：网格底图上一块 360×300 的矩形窗口随 QuadInOut 缓动左右滑动，窗口内是明亮渐变/圆盘
// 内容（窗口外只露网格）；右侧星形路径剪裁内是横向彩虹条带；两者先 Save 后 Restore，验证
// 剪裁不泄漏。裁剪边界用细描边标出（不依赖剪裁状态）。
#include "segments.h"
#include "showcaseCommon.h"

#include <cmath>

namespace {

void buildStarPath(GNg::cPATH2D &path, float cx, float cy, float r) {
    for (int i = 0; i < 10; ++i) {
        const float ang = -1.57079633f + (float)i * 0.62831853f;
        const float rr = (i % 2 == 0) ? r : r * 0.42f;
        if (i == 0) path.PathMoveTo(cx + std::cos(ang) * rr, cy + std::sin(ang) * rr);
        else path.PathLineTo(cx + std::cos(ang) * rr, cy + std::sin(ang) * rr);
    }
    path.PathClose();
}

} // namespace

void showcase::drawClipSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "03 CLIP");
    const float t = ctx.aSegmentTime / ((float)SEGMENT_FRAMES / (float)FPS);
    const float ease = GNg::EaseValue(GNg::eEASE_QUAD_INOUT, t);

    // 网格底（40px 间距细线，超出剪裁窗口时可见）。
    for (int x = 80; x <= 1200; x += 40) canvas.CanvasFillRect(x, 130, 1, 470, 0xFF1C2A44);
    for (int y = 130; y <= 600; y += 40) canvas.CanvasFillRect(80, y, 1120, 1, 0xFF1C2A44);

    // ① 矩形剪裁窗口：x 从 120 缓动到 760；窗口内画一个径向渐变大圆 + 圆环。
    const int winX = 120 + (int)(640.0f * ease);
    const int winY = 210;
    const int winW = 360;
    const int winH = 300;
    canvas.CanvasSave();
    if (canvas.CanvasClipRect(winX, winY, winW, winH)) {
        GNg::sCANVAS_STYLE radial;
        radial.aType = GNg::eCANVAS_STYLE_RADIAL;
        radial.aStopCount = 3;
        radial.aStops[0] = {0.0f, 0xFFF2F5FAu};
        radial.aStops[1] = {0.55f, 0xFFE0C040u};
        radial.aStops[2] = {1.0f, 0xFFE03030u};
        radial.aCenterX = 0.5f;
        radial.aCenterY = 0.5f;
        radial.aOuterR = 210.0f;
        radial.aSegments = 48;
        canvas.CanvasSetFillStyle(&radial);
        canvas.CanvasFillRect(winX, winY, winW, winH);
        drawRing(canvas, (float)(winX + winW / 2), (float)(winY + winH / 2), 130.0f, 10.0f,
                 0xFFF2F5FAu);
        drawRing(canvas, (float)(winX + winW / 2), (float)(winY + winH / 2), 80.0f, 6.0f,
                 0xFF203050u);
        canvas.CanvasSetFillColor(COLOR_WHITE);
        canvas.CanvasFillText("CLIPPED BY RECT", winX + 28, winY + 26);
    }
    canvas.CanvasRestore();
    // 窗口边界描边（画在剪裁外）。
    canvas.CanvasSetStrokeColor(COLOR_WHITE);
    canvas.CanvasSetLineWidth(2.0f);
    canvas.CanvasStrokeRect(winX, winY, winW, winH, COLOR_WHITE);

    // ② 路径剪裁（星形 stencil）：内部填充横向彩虹条带（6 条，随缓动移动）。
    {
        const float cx = 980.0f;
        const float cy = 360.0f;
        const float r = 150.0f + 10.0f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);
        GNg::cPATH2D star;
        buildStarPath(star, cx, cy, r);
        canvas.CanvasSave();
        if (canvas.CanvasClipPath(star)) {
            const unsigned int bands[6] = {0xFFE03030u, 0xFFE08030u, 0xFFE0E030u,
                                           0xFF30E030u, 0xFF30E0E0u, 0xFF3030E0u};
            for (int i = 0; i < 6; ++i) {
                const int bx = (int)(820.0f + (float)i * 70.0f + 30.0f * ease);
                canvas.CanvasFillRect(bx, 200, 70, 340, bands[i]);
            }
        }
        canvas.CanvasRestore();
        // 星形轮廓（不依赖 stencil 状态）。
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(3.0f);
        canvas.CanvasStroke(star);
    }

    // ③ 嵌套剪裁：矩形 ∩ 圆，内容为亮黄方块（证明只有交集可见）。
    {
        canvas.CanvasSave();
        if (canvas.CanvasClipRect(420, 520, 240, 130)) {
            GNg::cPATH2D mask;
            mask.PathEllipse(540.0f, 585.0f, 90.0f, 60.0f);
            if (canvas.CanvasClipPath(mask)) {
                canvas.CanvasFillRect(400, 500, 300, 170, COLOR_YELLOW);
                drawDisc(canvas, 540.0f, 585.0f, 40.0f, 0xFFE03030u);
            }
        }
        canvas.CanvasRestore();
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(420, 520, 240, 130, COLOR_WHITE);
        canvas.CanvasSetFillColor(COLOR_WHITE);
        canvas.CanvasFillText("RECT ∩ CIRCLE", 430, 505);
    }

    // ④ 剪裁泄漏检查的视觉锚：窗口外左上角亮块（若剪裁泄漏会被覆盖）。
    canvas.CanvasSetFillColor(COLOR_GREEN);
    canvas.CanvasFillRect(100, 150, 60, 30, COLOR_GREEN);
}
