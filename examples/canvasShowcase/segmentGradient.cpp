// segmentGradient.cpp — 展示段2：渐变（线性多色标 + 径向多色标 + 任意方向/脉动）。
//
// 视觉：左上多色标线性矩形角度随 SineInOut 缓动摆动；右上多色标径向矩形圆心/半径脉动；
// 下方两条横向色标带（含 2 色标与 5 色标），叠加半透明白色高光块展示 globalAlpha。
#include "segments.h"
#include "showcaseCommon.h"

void showcase::drawGradientSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "02 GRADIENT");
    const float t = ctx.aSegmentTime / ((float)SEGMENT_FRAMES / (float)FPS);
    const float ease = GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);

    // 左上：线性多色标（红→橙→黄→白），角度在 -35°..+35° 间缓动。
    {
        GNg::sCANVAS_STYLE style;
        style.aType = GNg::eCANVAS_STYLE_LINEAR;
        style.aStopCount = 4;
        style.aStops[0] = {0.0f, 0xFFE03030u}; // 红
        style.aStops[1] = {0.34f, 0xFFE08030u}; // 橙
        style.aStops[2] = {0.67f, 0xFFE0E030u}; // 黄
        style.aStops[3] = {1.0f, 0xFFF2F5FAu}; // 近白
        style.aAngle = -35.0f + 70.0f * ease;
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillRect(80, 140, 520, 280);
        canvas.CanvasSetStrokeColor(0xFF3A4C70);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(80, 140, 520, 280, COLOR_WHITE);
    }

    // 右上：径向多色标（白→青→蓝→深蓝），圆心轻微漂移 + 外半径脉动。
    {
        GNg::sCANVAS_STYLE style;
        style.aType = GNg::eCANVAS_STYLE_RADIAL;
        style.aStopCount = 4;
        style.aStops[0] = {0.0f, 0xFFF2F5FAu};
        style.aStops[1] = {0.35f, 0xFF30E0E0u};
        style.aStops[2] = {0.72f, 0xFF3030E0u};
        style.aStops[3] = {1.0f, 0xFF101A2Eu};
        style.aCenterX = 0.5f + 0.16f * (ease - 0.5f);
        style.aCenterY = 0.5f - 0.12f * (ease - 0.5f);
        style.aInnerR = 8.0f;
        style.aOuterR = 190.0f + 70.0f * ease;
        style.aSegments = 48;
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillRect(680, 140, 520, 280);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(680, 140, 520, 280, COLOR_WHITE);
    }

    // 中下：横向 5 色标带（水平方向 0°）。
    {
        GNg::sCANVAS_STYLE style;
        style.aType = GNg::eCANVAS_STYLE_LINEAR;
        style.aStopCount = 5;
        style.aStops[0] = {0.0f, 0xFFE03030u};
        style.aStops[1] = {0.25f, 0xFFE0E030u};
        style.aStops[2] = {0.5f, 0xFF30E030u};
        style.aStops[3] = {0.75f, 0xFF30E0E0u};
        style.aStops[4] = {1.0f, 0xFF3030E0u};
        style.aAngle = 0.0f;
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillRect(80, 470, 1120, 70);
        // 叠加半透明白色高光块：CanvasSetGlobalAlpha 折入顶点 alpha。
        canvas.CanvasSave();
        canvas.CanvasSetGlobalAlpha(0.25f);
        canvas.CanvasSetFillColor(COLOR_WHITE);
        canvas.CanvasFillRect(80 + (int)(900.0f * ease), 470, 220, 70, COLOR_WHITE);
        canvas.CanvasRestore();
    }

    // 底部：垂直 2 色标带（白→黑）+ 竖向 4 色标小条。
    {
        GNg::sCANVAS_STYLE style;
        style.aType = GNg::eCANVAS_STYLE_LINEAR;
        style.aStopCount = 2;
        style.aStops[0] = {0.0f, 0xFFF2F5FAu};
        style.aStops[1] = {1.0f, 0xFF101A2Eu};
        style.aAngle = 90.0f;
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillRect(80, 570, 520, 80);

        style.aStopCount = 4;
        style.aStops[0] = {0.0f, 0xFFE03030u};
        style.aStops[1] = {0.33f, 0xFFE0C040u};
        style.aStops[2] = {0.66f, 0xFF30E030u};
        style.aStops[3] = {1.0f, 0xFF3030E0u};
        style.aAngle = 90.0f;
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillRect(640, 570, 260, 80);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(640, 570, 260, 80, COLOR_WHITE);
    }
}
