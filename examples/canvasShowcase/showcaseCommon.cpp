// showcaseCommon.cpp — 6 段公共视觉框架（背景/标题/进度条 + 圆环/圆盘图元）。
// 纯画布 API 调用；零时间轴逻辑（时间由 ctx 传入，C7 边界）。
#include "showcaseCommon.h"

void showcase::drawBackdrop(GNg::cCANVAS2D &canvas, const sFrameContext &ctx,
                            const char *title) {
    canvas.CanvasClear(COLOR_BG);

    // 顶部渐隐装饰条：三段纯色条（避免依赖渐变样式，写死视觉锚点）。
    canvas.CanvasFillRect(48, 84, 1184, 2, 0xFF2A3C60);

    // 段标题（ASCII，默认可视字库；画布状态默认左上对齐）。
    canvas.CanvasSetFillColor(COLOR_WHITE);
    canvas.CanvasFillText(title, 48, 36);

    // 底部全局进度条：底槽 + 已播比例 + 6 段刻度。
    canvas.CanvasFillRect(48, 682, 1184, 10, COLOR_PANEL);
    const float p = (float)(ctx.aFrame + 1) / (float)FRAME_COUNT;
    int fillW = (int)(1184.0f * p + 0.5f);
    if (fillW > 0) canvas.CanvasFillRect(48, 682, fillW, 10, COLOR_PROGRESS);
    for (int i = 1; i < SEGMENT_COUNT; ++i) {
        const int x = 48 + (1184 * i) / SEGMENT_COUNT;
        canvas.CanvasFillRect(x - 1, 677, 3, 20, 0xFF8899BB);
    }
}

void showcase::drawRing(GNg::cCANVAS2D &canvas, float cx, float cy, float r, float lineWidth,
                        unsigned int color) {
    GNg::cPATH2D path;
    path.PathEllipse(cx, cy, r, r);
    canvas.CanvasSetStrokeColor(color);
    canvas.CanvasSetLineWidth(lineWidth);
    canvas.CanvasStroke(path);
}

void showcase::drawDisc(GNg::cCANVAS2D &canvas, float cx, float cy, float r,
                        unsigned int color) {
    GNg::cPATH2D path;
    path.PathEllipse(cx, cy, r, r);
    canvas.CanvasSetFillColor(color);
    canvas.CanvasFill(path);
}
