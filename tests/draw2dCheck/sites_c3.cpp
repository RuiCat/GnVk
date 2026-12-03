// tests/draw2dCheck/sites_c3.cpp — canvas-c0-c7 C3 渐变/图案样式站点（帧0/6；新独立像素帧）
//
// 职责：C3 样式值对象/守卫行为站点（帧0，纯 CPU 断言）+ 帧6 独立像素帧的样式绘制与 grab 断言
// （色标中点 / 径向中心与边缘 / 平铺接缝 / 多色标环带 / 任意方向 / 样式路径填充 / 样式描边）。
// 帧1/2/3/4/5 渲染路径零改动，golden 基线帧=帧2 逐字节不变。
#include "draw2dCheck.h"

#include <cmath>
#include <cstdio>
#include <cstring>

// ── C3 样式值对象/守卫行为站点（帧0 运行；纯 CPU 断言，不依赖像素）──

namespace {

// 线性多色标样式构造（pos 单调）。
GNg::sCANVAS_STYLE c3Linear(const GNg::sGRAD_STOP *stops, int count, float angle) {
    GNg::sCANVAS_STYLE st;
    st.aType = GNg::eCANVAS_STYLE_LINEAR;
    st.aStopCount = count;
    for (int i = 0; i < count && i < GNg::sCANVAS_STYLE::STOP_MAX; ++i) st.aStops[i] = stops[i];
    st.aAngle = angle;
    return st;
}

} // namespace
// C3 行为站点（帧0 运行；样式值对象/非法样式拒绝/Save-Restore 逐位还原）
void canvasStyleSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    // 默认样式：纯色白、色标 0、图像空
    const GNg::sCANVAS_STATE dflt = cv.CanvasState();
    const bool defOk = dflt.aFillStyle.aType == GNg::eCANVAS_STYLE_SOLID &&
                       dflt.aFillStyle == GNg::sCANVAS_STYLE() &&
                       dflt.aFillStyle.aColor == 0xFFFFFFFFu && dflt.aFillStyle.aStopCount == 0 &&
                       dflt.aStrokeStyle == GNg::sCANVAS_STYLE();
    report("d2d.canvas.c3.styleDefault", defOk, "默认 fill/stroke 样式=纯色白，色标 0");

    // 值对象可比较：同字段 ==、改一字段 !=（含色标）
    GNg::sGRAD_STOP g2[2] = {{0.0f, 0xFFE03030u}, {1.0f, 0xFF3030E0u}};
    GNg::sCANVAS_STYLE a = c3Linear(g2, 2, 0.0f);
    GNg::sCANVAS_STYLE b = c3Linear(g2, 2, 0.0f);
    GNg::sCANVAS_STYLE c = b;
    c.aAngle = 45.0f;
    GNg::sCANVAS_STYLE d = b;
    d.aStops[1].color = 0xFF30E030u;
    report("d2d.canvas.c3.styleEquals", a == b && a != c && b != d && !(a != b),
           "同字段==，改 angle/色标 后 !=");

    // 设样式按值拷入 + 代表色同步 aFillColor（C1/C2 显式 color 入口继续可用）
    cv.CanvasSetFillStyle(&a);
    const GNg::sCANVAS_STATE sa = cv.CanvasState();
    const bool setOk = sa.aFillStyle == a && sa.aFillStyle.aStopCount == 2 &&
                       sa.aFillColor == g2[0].color && sa.aStrokeStyle == GNg::sCANVAS_STYLE();
    report("d2d.canvas.c3.styleSetSync", setOk, "fill 样式拷入 + aFillColor=首色标，stroke 不受影响");

    // 非法样式拒绝（C20）：非单调色标 / 色标<2 / 径向 outerR<=innerR / 图案缺图像
    const unsigned int g0 = GNg::cCANVAS2D::CanvasStyleGuardViolations();
    GNg::sGRAD_STOP bad2[2] = {{0.6f, 0xFFFFFFFFu}, {0.2f, 0xFF000000u}};
    GNg::sCANVAS_STYLE badMono = c3Linear(bad2, 2, 0.0f);
    GNg::sCANVAS_STYLE badCount = c3Linear(g2, 1, 0.0f);
    GNg::sCANVAS_STYLE badRadial = a;
    badRadial.aType = GNg::eCANVAS_STYLE_RADIAL;
    badRadial.aInnerR = 20.0f;
    badRadial.aOuterR = 10.0f;
    GNg::sCANVAS_STYLE badPattern;
    badPattern.aType = GNg::eCANVAS_STYLE_PATTERN;
    badPattern.aImage = nullptr;
    cv.CanvasSetFillStyle(&badMono);
    cv.CanvasSetFillStyle(&badCount);
    cv.CanvasSetFillStyle(&badRadial);
    cv.CanvasSetFillStyle(&badPattern);
    const unsigned int g1 = GNg::cCANVAS2D::CanvasStyleGuardViolations();
    const bool rejOk = (g1 == g0 + 4) && cv.CanvasState().aFillStyle == a;
    char rbuf[96];
    std::snprintf(rbuf, sizeof(rbuf), "守卫 %u→%u（4 次拒绝），样式保持原值", g0, g1);
    report("d2d.canvas.c3.styleReject", rejOk, rbuf);

    // 合法样式接受且不计数：径向（多色标）+ 图案（有效图像）
    const unsigned int g2Before = GNg::cCANVAS2D::CanvasStyleGuardViolations();
    GNg::sGRAD_STOP g3[3] = {{0.0f, 0xFFE0E030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
    GNg::sCANVAS_STYLE radial = c3Linear(g3, 3, 0.0f);
    radial.aType = GNg::eCANVAS_STYLE_RADIAL;
    radial.aInnerR = 10.0f;
    radial.aOuterR = 45.0f;
    GNg::sCANVAS_STYLE pattern;
    pattern.aType = GNg::eCANVAS_STYLE_PATTERN;
    pattern.aImage = &gTex;
    pattern.aTileW = 8.0f;
    pattern.aTileH = 8.0f;
    cv.CanvasSetFillStyle(&radial);
    const bool radialOk = cv.CanvasState().aFillStyle == radial;
    cv.CanvasSetFillStyle(&pattern);
    const bool patternOk = cv.CanvasState().aFillStyle == pattern;
    const bool noGuard = GNg::cCANVAS2D::CanvasStyleGuardViolations() == g2Before;
    report("d2d.canvas.c3.styleAccept", radialOk && patternOk && noGuard,
           "径向多色标/图案样式接受，守卫计数不变");

    // Save/Restore 逐位还原样式（K4）；Restore 后代表色同步回旧值
    cv.CanvasSetFillStyle(&a);
    const GNg::sCANVAS_STATE snapA = cv.CanvasState();
    cv.CanvasSave();
    cv.CanvasSetFillStyle(&radial);
    cv.CanvasSetStrokeStyle(&pattern);
    const bool changed = !(cv.CanvasState().aFillStyle == a);
    cv.CanvasRestore();
    const bool back = cv.CanvasState().aFillStyle == snapA.aFillStyle &&
                      cv.CanvasState().aStrokeStyle == snapA.aStrokeStyle &&
                      cv.CanvasState().aFillColor == snapA.aFillColor &&
                      cv.CanvasState().aStrokeColor == snapA.aStrokeColor;
    report("d2d.canvas.c3.styleSaveRestore", changed && back, "Save/设置/ Restore 逐位还原 fill+stroke 样式");

    // nullptr 复位为默认纯色白（含代表色）
    cv.CanvasSetFillStyle(nullptr);
    cv.CanvasSetStrokeStyle(nullptr);
    const bool resetOk = cv.CanvasState().aFillStyle == GNg::sCANVAS_STYLE() &&
                         cv.CanvasState().aFillColor == 0xFFFFFFFFu &&
                         cv.CanvasState().aStrokeStyle == GNg::sCANVAS_STYLE() &&
                         cv.CanvasState().aStrokeColor == 0xFFFFFFFFu;
    report("d2d.canvas.c3.styleNullReset", resetOk, "nullptr=恢复默认纯色白 + 代表色白");
    cv.CanvasEnd();
}

// C3 像素站点绘制（帧6 独立像素帧；黑底用 CanvasClear 整幅，M-known-defects-59 已修）
void canvasStylePixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    // 行A y300..360：水平线性 3 色标（红→绿→蓝；库 Draw2DLinearGradient 路径）
    {
        GNg::sGRAD_STOP st[3] = {{0.0f, 0xFFE03030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE s = c3Linear(st, 3, 0.0f);
        cv.CanvasSetFillStyle(&s);
        cv.CanvasFillRect(50, 300, 120, 60);
    }
    // 行B y300..400：垂直线性 2 色标（白→黑）；行C：45° 任意方向（红→蓝）
    {
        GNg::sGRAD_STOP st[2] = {{0.0f, 0xFFFFFFFFu}, {1.0f, 0xFF000000u}};
        GNg::sCANVAS_STYLE s = c3Linear(st, 2, 90.0f);
        cv.CanvasSetFillStyle(&s);
        cv.CanvasFillRect(200, 300, 60, 100);
        GNg::sGRAD_STOP st2[2] = {{0.0f, 0xFFE03030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE s2 = c3Linear(st2, 2, 45.0f);
        cv.CanvasSetFillStyle(&s2);
        cv.CanvasFillRect(300, 300, 100, 100);
    }
    // 行D y300..400：径向多色标（黄→绿→蓝，innerR=10 内纯黄盘）
    {
        GNg::sGRAD_STOP st[3] = {{0.0f, 0xFFE0E030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE s = c3Linear(st, 3, 0.0f);
        s.aType = GNg::eCANVAS_STYLE_RADIAL;
        s.aInnerR = 10.0f;
        s.aOuterR = 45.0f;
        cv.CanvasSetFillStyle(&s);
        cv.CanvasFillRect(450, 300, 100, 100);
    }
    // 行E y500..560：图案平铺（8×8 棋盘 REPEAT，周期 8）+ no-repeat 拉伸 + 变换下平铺
    {
        GNg::sCANVAS_STYLE s;
        s.aType = GNg::eCANVAS_STYLE_PATTERN;
        s.aImage = &gChecker;
        s.aTileW = 8.0f;
        s.aTileH = 8.0f;
        cv.CanvasSetFillStyle(&s);
        cv.CanvasFillRect(50, 500, 80, 40);
        GNg::sCANVAS_STYLE ns = s;
        ns.aRepeat = false;
        cv.CanvasSetFillStyle(&ns);
        cv.CanvasFillRect(200, 500, 80, 40);
        cv.CanvasSave();
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 30.0f, 0.0f);
        cv.CanvasSetTransform(&mv);
        cv.CanvasSetFillStyle(&s);
        cv.CanvasFillRect(350, 500, 60, 60);
        cv.CanvasRestore();
    }
    // 行F y600..660：样式路径填充（线性 rect / 径向 ellipse / 图案 rect）
    {
        GNg::cPATH2D p;
        GNg::sGRAD_STOP st[2] = {{0.0f, 0xFFE03030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE lin = c3Linear(st, 2, 0.0f);
        cv.CanvasSetFillStyle(&lin);
        p.PathRect(20.0f, 600.0f, 80.0f, 50.0f);
        cv.CanvasFillStyle(p);
        GNg::sGRAD_STOP st3[3] = {{0.0f, 0xFFE0E030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE rad = c3Linear(st3, 3, 0.0f);
        rad.aType = GNg::eCANVAS_STYLE_RADIAL;
        rad.aInnerR = 0.0f;
        rad.aOuterR = 25.0f;
        cv.CanvasSetFillStyle(&rad);
        p.PathClear();
        p.PathEllipse(200.0f, 630.0f, 25.0f, 25.0f);
        cv.CanvasFillStyle(p);
        GNg::sCANVAS_STYLE pat;
        pat.aType = GNg::eCANVAS_STYLE_PATTERN;
        pat.aImage = &gChecker;
        pat.aTileW = 8.0f;
        pat.aTileH = 8.0f;
        cv.CanvasSetFillStyle(&pat);
        p.PathClear();
        p.PathRect(300.0f, 600.0f, 80.0f, 50.0f);
        cv.CanvasFillStyle(p);
    }
    // 行G y720..790：样式描边（线性 左右 红→蓝，线宽 8 边带）
    {
        GNg::sGRAD_STOP st[2] = {{0.0f, 0xFFE03030u}, {1.0f, 0xFF3030E0u}};
        GNg::sCANVAS_STYLE lin = c3Linear(st, 2, 0.0f);
        cv.CanvasSetStrokeStyle(&lin);
        cv.CanvasSetLineWidth(8.0f);
        cv.CanvasStrokeRect(50, 720, 80, 50);
        cv.CanvasSetLineWidth(1.0f);
    }
    // 行H y820..850：globalAlpha 折入样式色（纯色红 50%）
    {
        GNg::sCANVAS_STYLE s;
        s.aColor = 0xFFE03030u;
        cv.CanvasSetFillStyle(&s);
        cv.CanvasSetGlobalAlpha(0.5f);
        cv.CanvasFillRect(50, 820, 60, 30);
        cv.CanvasSetGlobalAlpha(1.0f);
    }
    cv.CanvasEnd();
}

// C3 像素站点断言（帧6 独立 grab；不触碰帧2 的 golden 基线比对）
void canvasStylePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c3.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[112];
    const unsigned char *q;
    // 行A：水平 3 色标（红→绿→蓝）：近红端 / 中点色标 / 近蓝端
    q = px(rgba, w, 55, 330);
    std::snprintf(buf, sizeof(buf), "(55,330)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearRedEnd", q[0] > 200 && q[0] > q[2] + 60, buf);
    q = px(rgba, w, 112, 330);
    std::snprintf(buf, sizeof(buf), "(112,330)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearMidStop", q[1] > q[0] + 70 && q[1] > q[2] + 70, buf);
    q = px(rgba, w, 165, 330);
    std::snprintf(buf, sizeof(buf), "(165,330)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearBlueEnd", q[2] > 200 && q[2] > q[0] + 60, buf);
    // 行B：垂直渐变单调（上亮下暗）
    q = px(rgba, w, 230, 310);
    const int vTop = sum3(q);
    q = px(rgba, w, 230, 390);
    const int vBot = sum3(q);
    std::snprintf(buf, sizeof(buf), "sum 顶=%d 底=%d", vTop, vBot);
    report("d2d.canvas.c3.linearVertical", vTop > 600 && vBot < 450 && vTop - vBot > 300, buf);
    // 行C：45° 任意方向（近红 / 中点 / 近蓝）
    q = px(rgba, w, 306, 306);
    std::snprintf(buf, sizeof(buf), "(306,306)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearDiagRed", q[0] > 150 && q[0] > q[2] + 50, buf);
    q = px(rgba, w, 350, 350);
    std::snprintf(buf, sizeof(buf), "(350,350)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearDiagMid", q[0] > 150 && q[2] > 150 && std::abs(q[0] - q[2]) < 40, buf);
    q = px(rgba, w, 394, 394);
    std::snprintf(buf, sizeof(buf), "(394,394)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.linearDiagBlue", q[2] > 150 && q[2] > q[0] + 50, buf);
    // 行D：径向多色标（中心黄盘 / 首个色标环带绿 / 外缘蓝 / 外边界外背景）
    q = px(rgba, w, 500, 350);
    std::snprintf(buf, sizeof(buf), "(500,350)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.radialCenter", q[0] > 180 && q[1] > 180 && q[2] < 170, buf);
    q = px(rgba, w, 504, 350);
    std::snprintf(buf, sizeof(buf), "(504,350)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.radialInnerDisc", sum3(q) > 500, buf);
    q = px(rgba, w, 527, 350);
    std::snprintf(buf, sizeof(buf), "(527,350)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.radialRingGreen", q[1] > q[0] + 70 && q[1] > q[2] + 70, buf);
    q = px(rgba, w, 541, 350);
    std::snprintf(buf, sizeof(buf), "(541,350)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.radialEdgeBlue", q[2] > q[0] + 50, buf);
    q = px(rgba, w, 552, 350);
    std::snprintf(buf, sizeof(buf), "(552,350) sum=%d", sum3(q));
    report("d2d.canvas.c3.radialOut", sum3(q) < 70, buf);
    // 行E：图案平铺接缝（周期 8：x=50/58 同色、x=54 反色）+ no-repeat 拉伸 + 变换平铺
    q = px(rgba, w, 50, 502);
    const int patA = sum3(q);
    q = px(rgba, w, 58, 502);
    const int patB = sum3(q);
    q = px(rgba, w, 54, 502);
    const int patC = sum3(q);
    std::snprintf(buf, sizeof(buf), "50/58/54 sum=%d/%d/%d", patA, patB, patC);
    report("d2d.canvas.c3.patternSeam", patA > 600 && patB > 600 && patC < 420, buf);
    q = px(rgba, w, 230, 510);
    const int fitA = sum3(q);
    q = px(rgba, w, 250, 510);
    const int fitB = sum3(q);
    std::snprintf(buf, sizeof(buf), "no-repeat 230/250 sum=%d/%d", fitA, fitB);
    report("d2d.canvas.c3.patternNoRepeat", fitA > 600 && fitB < 420, buf);
    q = px(rgba, w, 382, 502);
    const int xfOn = sum3(q);
    q = px(rgba, w, 378, 502);
    const int xfOff = sum3(q);
    q = px(rgba, w, 352, 502);
    const int xfOld = sum3(q);
    std::snprintf(buf, sizeof(buf), "382/378/352 sum=%d/%d/%d", xfOn, xfOff, xfOld);
    report("d2d.canvas.c3.patternXf", xfOn > 600 && xfOff < 420 && xfOld < 70, buf);
    // 行F：样式路径填充（线性 rect 左右 / 径向 ellipse 中心与外缘 / 图案 rect 接缝）
    q = px(rgba, w, 30, 625);
    const int plRed = q[0];
    q = px(rgba, w, 90, 625);
    const int plBlue = q[2];
    std::snprintf(buf, sizeof(buf), "路径线性 (30,625) r=%d /(90,625) b=%d", plRed, plBlue);
    report("d2d.canvas.c3.pathLinear", plRed > 150 && plBlue > 150, buf);
    q = px(rgba, w, 200, 630);
    std::snprintf(buf, sizeof(buf), "(200,630)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.pathRadialCenter", q[0] > 170 && q[1] > 170 && q[2] < 170, buf);
    q = px(rgba, w, 218, 630);
    std::snprintf(buf, sizeof(buf), "(218,630)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.pathRadialEdge", q[2] > q[0] + 40, buf);
    q = px(rgba, w, 300, 602);
    const int ppA = sum3(q);
    q = px(rgba, w, 308, 602);
    const int ppB = sum3(q);
    q = px(rgba, w, 304, 602);
    const int ppC = sum3(q);
    std::snprintf(buf, sizeof(buf), "路径图案 300/308/304 sum=%d/%d/%d", ppA, ppB, ppC);
    report("d2d.canvas.c3.pathPattern", ppA > 600 && ppB > 600 && ppC < 420, buf);
    // 行G：样式描边（左红 / 右蓝 / 内部背景）
    q = px(rgba, w, 48, 745);
    std::snprintf(buf, sizeof(buf), "(48,745)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.strokeLeft", q[0] > 150 && q[0] > q[2] + 40, buf);
    q = px(rgba, w, 132, 745);
    std::snprintf(buf, sizeof(buf), "(132,745)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.strokeRight", q[2] > 150 && q[2] > q[0] + 40, buf);
    q = px(rgba, w, 90, 745);
    report("d2d.canvas.c3.strokeHollow", sum3(q) < 70, "边带内部背景");
    // 行H：globalAlpha 折入样式色（50% 红 → 通道约为满值 0.7 倍）
    q = px(rgba, w, 80, 835);
    std::snprintf(buf, sizeof(buf), "(80,835)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c3.styleAlpha", q[0] > 150 && q[0] < 210 && q[1] < 130, buf);
    GN_GrabFrameFree(rgba);
}
