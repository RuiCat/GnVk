// segmentPath.cpp — 展示段1：路径（cPATH2D 星形/贝塞尔填充与描边 + 库 P6 缓动驱动的旋转/游标）。
//
// 视觉：左侧金色五角星随 SineInOut 缓动缓慢旋转并呼吸；右侧贝塞尔闭合块用线性多色标样式
// 填充（CanvasFillStyle）；下方青色 S 形曲线描边（round cap/join），一枚亮点沿曲线往返。
// 时间轴由 ctx 传入（画布不带时间轴，C7 边界）。
#include "segments.h"
#include "showcaseCommon.h"

#include <cmath>

namespace {

// 五角星路径（外半径 r，内半径 0.42r，一个尖角朝上；中心 cx,cy）。
void buildStar(GNg::cPATH2D &path, float cx, float cy, float r) {
    for (int i = 0; i < 10; ++i) {
        const float ang = -1.57079633f + (float)i * 0.62831853f; // -90° 起每 36°
        const float rr = (i % 2 == 0) ? r : r * 0.42f;
        const float x = cx + std::cos(ang) * rr;
        const float y = cy + std::sin(ang) * rr;
        if (i == 0) path.PathMoveTo(x, y);
        else path.PathLineTo(x, y);
    }
    path.PathClose();
}

// 三次贝塞尔求值（路径段游标用）。
void cubicPoint(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
                float t, float &ox, float &oy) {
    const float u = 1.0f - t;
    const float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
    ox = a * x0 + b * x1 + c * x2 + d * x3;
    oy = a * y0 + b * y1 + c * y2 + d * y3;
}

} // namespace

void showcase::drawPathSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx) {
    drawBackdrop(canvas, ctx, "01 PATH");
    const float t = ctx.aSegmentTime / ((float)SEGMENT_FRAMES / (float)FPS); // 0..1

    // 五角星：绕 (340,300) 缓动旋转 + 呼吸缩放（库 P6 EaseValue）。
    {
        const float spin = -22.0f + 44.0f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);
        const float scl = 1.0f + 0.07f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);
        GNg::sMAT33 sc, rot, mv, m;
        GNg::M33GetScale(&sc, scl, scl);
        GNg::M33GetRot(&rot, spin);
        GNg::M33GetMove(&mv, 340.0f, 300.0f);
        m = sc;
        GNg::MultM33T(&m, &rot);
        GNg::MultM33T(&m, &mv);
        canvas.CanvasSave();
        canvas.CanvasSetTransform(&m);
        GNg::cPATH2D star;
        buildStar(star, 0.0f, 0.0f, 132.0f);
        canvas.CanvasSetFillColor(COLOR_GOLD);
        canvas.CanvasFill(star);
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(3.0f);
        canvas.CanvasStroke(star);
        canvas.CanvasRestore();
    }
    drawRing(canvas, 340.0f, 300.0f, 176.0f, 2.0f, 0xFF2A3C60);

    // 贝塞尔闭合块：线性多色标样式填充（CanvasSetFillStyle + CanvasFillStyle）。
    {
        GNg::cPATH2D blob;
        blob.PathMoveTo(810.0f, 320.0f);
        blob.PathBezier(860.0f, 170.0f, 1010.0f, 130.0f, 1090.0f, 230.0f);
        blob.PathBezier(1170.0f, 330.0f, 1090.0f, 500.0f, 950.0f, 500.0f);
        blob.PathBezier(880.0f, 500.0f, 830.0f, 430.0f, 810.0f, 320.0f);
        blob.PathClose();
        GNg::sCANVAS_STYLE style;
        style.aType = GNg::eCANVAS_STYLE_LINEAR;
        style.aStopCount = 3;
        style.aStops[0] = {0.0f, 0xFFE03030u}; // 红
        style.aStops[1] = {0.5f, 0xFF8030E0u}; // 紫
        style.aStops[2] = {1.0f, 0xFF30E0E0u}; // 青
        style.aAngle = -20.0f + 40.0f * GNg::EaseValue(GNg::eEASE_SINE_INOUT, t);
        canvas.CanvasSetFillStyle(&style);
        canvas.CanvasFillStyle(blob);
        canvas.CanvasSetStrokeStyle(nullptr); // 描边样式复位纯色白（C3 入口）
        canvas.CanvasSetStrokeColor(COLOR_WHITE);
        canvas.CanvasSetLineWidth(4.0f);
        canvas.CanvasStroke(blob);
    }

    // S 形曲线：两段三次贝塞尔描边（round cap/join），亮点沿曲线往返（平方缓动）。
    {
        GNg::cPATH2D curve;
        curve.PathMoveTo(140.0f, 600.0f);
        curve.PathBezier(280.0f, 380.0f, 460.0f, 660.0f, 620.0f, 520.0f);
        curve.PathBezier(740.0f, 420.0f, 840.0f, 470.0f, 930.0f, 620.0f);
        canvas.CanvasSetStrokeColor(COLOR_CYAN);
        canvas.CanvasSetLineWidth(9.0f);
        canvas.CanvasSetLineCap(1);  // round
        canvas.CanvasSetLineJoin(1); // round
        canvas.CanvasStroke(curve);

        const float raw = std::fmod(t * 2.0f, 1.0f); // 2 个往返
        const float k = GNg::EaseValue(GNg::eEASE_QUAD_INOUT, raw < 0.5f ? raw * 2.0f
                                                                        : (1.0f - raw) * 2.0f);
        float dotX = 0.0f, dotY = 0.0f;
        if (k < 0.5f) {
            cubicPoint(140.0f, 600.0f, 280.0f, 380.0f, 460.0f, 660.0f, 620.0f, 520.0f,
                       k * 2.0f, dotX, dotY);
        } else {
            cubicPoint(620.0f, 520.0f, 740.0f, 420.0f, 840.0f, 470.0f, 930.0f, 620.0f,
                       (k - 0.5f) * 2.0f, dotX, dotY);
        }
        drawDisc(canvas, dotX, dotY, 16.0f, COLOR_YELLOW);
        drawRing(canvas, dotX, dotY, 22.0f, 2.0f, COLOR_WHITE);
    }
}
