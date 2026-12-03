// segmentLayer.cpp — 展示段5：离屏层（画布离屏目标 + 主帧合成）。
//
// 机制：屏幕会话之前，先把两幅内容分别画进离屏 sIMAGE 渲染目标（CanvasBegin(target)，
// 即 C0 离屏画布入口，同一套 BeginRender/EndRender RT 机制）；本帧屏幕会话中把它们以
// 不同不透明度/位置合成回主帧（ImageDraw + NORMAL 混合），层内容每帧全量重绘。
// 离屏目标为进程级静态对象（命令引用其图像，函数返回销毁会 UAF，C27 教训）。
// 视觉：两块带渐变的 320×200 面板从两侧向中间缓动靠拢、半透明交叠，背景可见。
#include "segments.h"
#include "showcaseCommon.h"

namespace {

const int LAYER_W = 320;
const int LAYER_H = 200;

GNg::sIMAGE sLayerA;
GNg::sIMAGE sLayerB;
bool sLayerAReady = false;
bool sLayerBReady = false;

// 层 A 内容：径向多色标底 + 两圈白环 + 左上角亮块。
void drawLayerAContent(GNg::cCANVAS2D &canvas) {
    GNg::sCANVAS_STYLE radial;
    radial.aType = GNg::eCANVAS_STYLE_RADIAL;
    radial.aStopCount = 3;
    radial.aStops[0] = {0.0f, 0xFFF2F5FAu};
    radial.aStops[1] = {0.5f, 0xFFE0C040u};
    radial.aStops[2] = {1.0f, 0xFFE03030u};
    radial.aCenterX = 0.42f;
    radial.aCenterY = 0.38f;
    radial.aOuterR = 240.0f;
    radial.aSegments = 48;
    canvas.CanvasSetFillStyle(&radial);
    canvas.CanvasFillRect(0, 0, LAYER_W, LAYER_H);
    showcase::drawRing(canvas, 160.0f, 100.0f, 70.0f, 6.0f, 0xFFF2F5FAu);
    showcase::drawRing(canvas, 160.0f, 100.0f, 46.0f, 4.0f, 0xFF203050u);
    canvas.CanvasSetFillColor(0xFFF2F5FAu);
    canvas.CanvasFillRect(18, 16, 52, 14, 0xFFF2F5FAu);
}

// 层 B 内容：线性多色标底 + 随段内时间移动的亮条 + 三角。
void drawLayerBContent(GNg::cCANVAS2D &canvas, const showcase::sFrameContext &ctx) {
    const float t =
        ctx.aSegmentTime / ((float)showcase::SEGMENT_FRAMES / (float)showcase::FPS);
    GNg::sCANVAS_STYLE linear;
    linear.aType = GNg::eCANVAS_STYLE_LINEAR;
    linear.aStopCount = 4;
    linear.aStops[0] = {0.0f, 0xFF3030E0u};
    linear.aStops[1] = {0.35f, 0xFF30E0E0u};
    linear.aStops[2] = {0.7f, 0xFF30E030u};
    linear.aStops[3] = {1.0f, 0xFFE0E030u};
    linear.aAngle = 20.0f;
    canvas.CanvasSetFillStyle(&linear);
    canvas.CanvasFillRect(0, 0, LAYER_W, LAYER_H);
    const int barX = (int)(20.0f + 240.0f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t));
    canvas.CanvasSetBlend(GNg::eBLEND_BRIGHT);
    canvas.CanvasFillRect(barX, 24, 40, LAYER_H - 48, 0xFFF2F5FAu);
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);
    GNg::cPATH2D tri;
    tri.PathMoveTo(60.0f, 170.0f);
    tri.PathLineTo(140.0f, 60.0f);
    tri.PathLineTo(220.0f, 170.0f);
    tri.PathClose();
    canvas.CanvasSetFillColor(0xFF101A2Eu);
    canvas.CanvasFill(tri);
    canvas.CanvasSetStrokeColor(0xFFF2F5FAu);
    canvas.CanvasSetLineWidth(4.0f);
    canvas.CanvasStroke(tri);
}

void ensureLayerTargets() {
    if (!sLayerAReady) {
        sLayerA.CreateEmptyToData(LAYER_W, LAYER_H, 1, GNg::CR_RGBA, 1, false, false);
        sLayerAReady = true;
    }
    if (!sLayerBReady) {
        sLayerB.CreateEmptyToData(LAYER_W, LAYER_H, 1, GNg::CR_RGBA, 1, false, false);
        sLayerBReady = true;
    }
}

} // namespace

// 屏幕画布会话之前调用：两幅离屏内容在全量重绘（每次 Begin=CLEAR）。
void showcase::prepareLayers(const sFrameContext &ctx) {
    ensureLayerTargets();
    GNg::cCANVAS2D canvas;
    if (canvas.CanvasBegin(&sLayerA)) {
        drawLayerAContent(canvas);
        canvas.CanvasEnd();
    }
    if (canvas.CanvasBegin(&sLayerB)) {
        drawLayerBContent(canvas, ctx);
        canvas.CanvasEnd();
    }
}

void showcase::drawLayerSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "05 LAYER");
    const float t = ctx.aSegmentTime / ((float)SEGMENT_FRAMES / (float)FPS);
    const float ease = GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);

    // 两块离屏面板从两侧向中间靠拢、半透明交叠（合成回主帧）。
    const int ax = 120 + (int)(220.0f * ease);
    const int bx = 840 - (int)(220.0f * ease);
    const int ay = 210;
    const int by = 290;
    const unsigned int alphaA = 0xF0FFFFFFu; // 0xF0 alpha：略透明
    const unsigned int alphaB = 0xB0FFFFFFu; // 0xB0 alpha：更透明
    if (sLayerAReady) {
        GNg::ImageDraw(&sLayerA, ax, ay, LAYER_W, LAYER_H, alphaA, 0, GNg::eBLEND_NORMAL);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(ax, ay, LAYER_W, LAYER_H, COLOR_WHITE);
    }
    if (sLayerBReady) {
        GNg::ImageDraw(&sLayerB, bx, by, LAYER_W, LAYER_H, alphaB, 0, GNg::eBLEND_NORMAL);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(bx, by, LAYER_W, LAYER_H, COLOR_WHITE);
    }
    // 说明性装饰：主帧上画一条横贯亮线，证明离屏层是"合成上来"而非屏幕直画。
    canvas.CanvasFillRect(48, 560, 1184, 2, 0xFF3A4C70);
    canvas.CanvasSetFillColor(COLOR_WHITE);
    canvas.CanvasFillText("OFFSCREEN RT A (alpha F0)", ax + 12, ay + LAYER_H + 10);
    canvas.CanvasFillText("OFFSCREEN RT B (alpha B0)", bx + 12, by - 26);
}
