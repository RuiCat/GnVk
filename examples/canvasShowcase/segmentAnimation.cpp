// segmentAnimation.cpp — 展示段6：动画（库 P6 样条 + 缓动驱动）。
//
// 机制：cPATH_ANIM2D 以 Catmull-Rom 闭合样条 + eEASE_CUBIC_INOUT 缓动驱动主球；
// SampleSpline2D 画虚线轨迹；第二球用 SampleSpline2D + eEASE_ELASTIC_OUT 展示另一种缓动；
// 尺寸/光环用 EaseValue(SINE_INOUT) 脉动。每帧推进 1000/FPS ms（时间轴归演示，不归画布）。
// 视觉：两个发光球沿环形样条运动、拖尾淡出，背景是 48 点样条轨迹。
#include "segments.h"
#include "showcaseCommon.h"
#include "GN_2Dpath.h" // 库 P6 样条/路径动画器（公共头，examples 白名单已登记）

namespace {

const int TRAIL_MAX = 12;
const float ANIM_MS = 2000.0f; // 段长 2s

// 环形样条控制点（Catmull-Rom 穿过所有点）。
const GNg::sVEC2 kPoints[6] = {
    GNg::sVEC2(340.0f, 520.0f), GNg::sVEC2(520.0f, 220.0f), GNg::sVEC2(840.0f, 180.0f),
    GNg::sVEC2(1060.0f, 360.0f), GNg::sVEC2(900.0f, 560.0f), GNg::sVEC2(560.0f, 560.0f),
};

GNg::cPATH_ANIM2D sAnim; // 主球：库 P6 路径动画器
bool sAnimReady = false;
int sAnimLastFrame = -1;
GNg::sVEC2 sTrail[TRAIL_MAX];
int sTrailCount = 0; // <= TRAIL_MAX
int sTrailHead = 0;  // 下一个写入位置

void pushTrail(const GNg::sVEC2 &p) {
    sTrail[sTrailHead] = p;
    sTrailHead = (sTrailHead + 1) % TRAIL_MAX;
    if (sTrailCount < TRAIL_MAX) ++sTrailCount;
}

// 带 alpha 的颜色（0xRRGGBB + a）。
unsigned int withAlpha(unsigned int rgb, unsigned int a) {
    return (rgb & 0x00FFFFFFu) | ((a & 0xFFu) << 24);
}

} // namespace

void showcase::drawAnimationSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "06 ANIMATION");
    const float t = ctx.aSegmentTime / (ANIM_MS / 1000.0f); // 0..1

    if (!sAnimReady) {
        sAnim.Init(kPoints, 6, ANIM_MS, true, GNg::eEASE_CUBIC_INOUT,
                   GNg::eSPLINE2D_CATMULL_ROM, true);
        sAnimReady = true;
    }
    // 每帧只推进一次（P6 动画器状态在函数内静态持有）。
    if (ctx.aFrame != sAnimLastFrame) {
        sAnim.UpdateRun(1000.0f / (float)FPS);
        sAnimLastFrame = ctx.aFrame;
    }

    // 轨迹：SampleSpline2D 采 48 个点画小圆点（闭合 Catmull-Rom）。
    for (int i = 0; i < 48; ++i) {
        GNg::sVEC2 p;
        if (GNg::SampleSpline2D(kPoints, 6, (float)i / 48.0f, p, true,
                                GNg::eSPLINE2D_CATMULL_ROM)) {
            canvas.CanvasSetFillColor(0xFF2A3C60);
            drawDisc(canvas, p.x, p.y, 3.0f, 0xFF3A4C70u);
        }
    }

    // 主球：cPATH_ANIM2D 位置 + 脉动半径 + 拖尾。
    GNg::sVEC2 pos;
    if (sAnim.PosGet(pos)) {
        pushTrail(pos);
        for (int i = 0; i < sTrailCount; ++i) {
            const int idx = (sTrailHead - 1 - i + TRAIL_MAX * 2) % TRAIL_MAX; // i=0 最新
            const float fade = 1.0f - (float)i / (float)TRAIL_MAX;
            const unsigned int a = (unsigned int)(110.0f * fade);
            drawDisc(canvas, sTrail[idx].x, sTrail[idx].y, 4.0f + 10.0f * fade, withAlpha(COLOR_CYAN, a));
        }
        const float pulse = 22.0f + 8.0f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);
        GNg::sCANVAS_STYLE glow;
        glow.aType = GNg::eCANVAS_STYLE_RADIAL;
        glow.aStopCount = 3;
        glow.aStops[0] = {0.0f, 0xFFF2F5FAu};
        glow.aStops[1] = {0.45f, 0xFF30E0E0u};
        glow.aStops[2] = {1.0f, 0x00203050u};
        glow.aCenterX = 0.5f;
        glow.aCenterY = 0.5f;
        glow.aInnerR = 2.0f;
        glow.aOuterR = pulse * 2.2f;
        glow.aSegments = 40;
        GNg::cPATH2D ball;
        ball.PathEllipse(pos.x, pos.y, pulse, pulse);
        canvas.CanvasSetFillStyle(&glow);
        canvas.CanvasFillStyle(ball);
        canvas.CanvasSetStrokeStyle(nullptr);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(3.0f);
        canvas.CanvasStroke(ball);
    }

    // 副球：SampleSpline2D + eEASE_ELASTIC_OUT（越界会钳制到端点），展示另一种缓动。
    {
        const float k = GNg::EaseValue(GNg::eEASE_ELASTIC_OUT, t);
        GNg::sVEC2 p;
        if (GNg::SampleSpline2D(kPoints, 6, k, p, true, GNg::eSPLINE2D_CATMULL_ROM)) {
            drawDisc(canvas, p.x, p.y, 14.0f, COLOR_YELLOW);
            drawRing(canvas, p.x, p.y, 20.0f, 2.0f, COLOR_WHITE);
        }
    }

    canvas.CanvasSetFillColor(COLOR_WHITE);
    canvas.CanvasFillText("CATMULL-ROM + CUBIC_INOUT (CYAN) / ELASTIC_OUT (YELLOW)", 48, 640);
}
