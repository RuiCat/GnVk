// segmentComposite.cpp — 展示段4：合成（6 种混合模式并排 + 半透明 alpha）。
//
// 视觉：6 个灰底面板，彩色方块在面板内上下往返（QuadInOut 缓动、相位错开），各自使用
// 不同混合模式叠加：NORMAL / BRIGHT / SHADOW / MODULATE / REVERSE / DST_ALPHA_MASK；
// 面板下方有 ASCII 模式名。最右面板同时演示 globalAlpha=0.5 的白色高光。
#include "segments.h"
#include "showcaseCommon.h"

void showcase::drawCompositeSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "04 COMPOSITE");
    const float t = ctx.aSegmentTime / ((float)SEGMENT_FRAMES / (float)FPS);

    struct sMode {
        unsigned short aMode;
        const char *aName;
        unsigned int aColor;
    };
    const sMode modes[6] = {
        {GNg::eBLEND_NORMAL, "NORMAL", 0xFFE03030u},
        {GNg::eBLEND_BRIGHT, "BRIGHT", 0xFF30E030u},
        {GNg::eBLEND_SHADOW, "SHADOW", 0xFF3030E0u},
        {GNg::eBLEND_MODULATE, "MODULATE", 0xFFE0E030u},
        {GNg::eBLEND_REVERSE, "REVERSE", 0xFF30E0E0u},
        {GNg::eBLEND_DST_ALPHA_MASK, "DST_ALPHA", 0xFFF2F5FAu},
    };

    const int colW = 184;
    const int gap = 16;
    for (int i = 0; i < 6; ++i) {
        const int x = 64 + i * (colW + gap);
        // 灰底（纯色覆盖，避免前一块的混合影响底色）。
        canvas.CanvasSetBlend(GNg::eBLEND_NULL);
        canvas.CanvasFillRect(x, 150, colW, 400, COLOR_GRAY);
        // 彩色方块：面板内上下往返（相位错开 1/6 周期）。
        const float local = t + (float)i / 6.0f;
        const float phase = local - (float)((int)local); // 0..1
        const float upDown = phase < 0.5f ? phase * 2.0f : (1.0f - phase) * 2.0f;
        const float k = GNg::EaseValue(GNg::eEASE_QUAD_INOUT, upDown);
        const int oy = 175 + (int)(280.0f * k); // 280+90=370 < 400，方块不越出面板底
        canvas.CanvasSetBlend((GNg::eBLEND_MODE)modes[i].aMode);
        canvas.CanvasFillRect(x + 22, oy, colW - 44, 90, modes[i].aColor);
        canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);
        // 面板轮廓 + 模式名（句柄复位后再画）。
        canvas.CanvasSetFillColor(COLOR_WHITE);
        canvas.CanvasFillText(modes[i].aName, x + 12, 565);
        canvas.CanvasSetStrokeColor(0xFF3A4C70);
        canvas.CanvasSetLineWidth(2.0f);
        canvas.CanvasStrokeRect(x, 150, colW, 400, 0xFF3A4C70u);
    }

    // 半透明高光：最右面板叠 50% 白块（CanvasSetGlobalAlpha + NORMAL）。
    {
        const int x = 64 + 5 * (colW + gap);
        canvas.CanvasSave();
        canvas.CanvasSetGlobalAlpha(0.5f);
        canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);
        canvas.CanvasFillRect(x + 22, 200, colW - 44, 60, COLOR_WHITE);
        canvas.CanvasRestore();
        canvas.CanvasSetFillColor(COLOR_WHITE);
        canvas.CanvasFillText("ALPHA 0.5", x + 70, 610);
    }
}
