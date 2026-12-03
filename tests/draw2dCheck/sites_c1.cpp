// tests/draw2dCheck/sites_c1.cpp — canvas-c0-c7 C1 状态栈+纯色绘制站点（帧0/3；自 main.cpp 逐字移入）
//
// 职责：C1 行为站点（帧0，纯 CPU 断言）+ 帧3 独立像素帧绘制与 grab 断言。
// 帧1=c0 画布像素帧、帧2=golden 基线帧，两者路径零改动。
#include "draw2dCheck.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>

// ── canvas-c0-c7 C1：状态栈 + 纯色绘制站点（additive；行为站点帧0，像素站点新独立帧3；
//    帧1=c0 画布像素帧、帧2=golden 基线帧，两者路径零改动）──

namespace {
// 逐位比对：按字段 memcmp（sCANVAS_STATE 含填充字节，整结构 memcmp 不可靠；
// float 字段按位比较，锁「逐位还原」而非近似相等）。
bool canvasStateSame(const GNg::sCANVAS_STATE &a, const GNg::sCANVAS_STATE &b) {
    return std::memcmp(&a.aTransform, &b.aTransform, sizeof(a.aTransform)) == 0 &&
           std::memcmp(&a.aGlobalAlpha, &b.aGlobalAlpha, sizeof(a.aGlobalAlpha)) == 0 &&
           a.aBlend == b.aBlend &&
           std::memcmp(&a.aClipRect, &b.aClipRect, sizeof(a.aClipRect)) == 0 &&
           a.aHasClip == b.aHasClip &&
           a.aFillColor == b.aFillColor && a.aStrokeColor == b.aStrokeColor &&
           a.aFont == b.aFont &&
           std::memcmp(&a.aLineWidth, &b.aLineWidth, sizeof(a.aLineWidth)) == 0 &&
           a.aLineCap == b.aLineCap && a.aLineJoin == b.aLineJoin;
}
} // namespace

// C1 行为站点（帧0 运行；纯 CPU 断言，不依赖像素）
void canvasStateSites() {
    // 嵌套 Save/Restore parity：两级压栈，弹栈逐级还原
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    GNg::sMAT33 ma; GNg::M33GetMove(&ma, 10.0f, 20.0f);
    cv.CanvasSetTransform(&ma);
    cv.CanvasSetGlobalAlpha(0.25f);
    cv.CanvasSetBlend(GNg::eBLEND_BRIGHT);
    cv.CanvasSetLineWidth(7.0f);
    cv.CanvasSetLineCap(1);
    cv.CanvasSetLineJoin(2);
    const GNg::sCANVAS_STATE stateA = cv.CanvasState();
    cv.CanvasSave();
    GNg::sMAT33 mb; GNg::M33GetScale(&mb, 2.0f, 3.0f);
    cv.CanvasSetTransform(&mb);
    cv.CanvasSetGlobalAlpha(0.75f);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasSetLineWidth(3.0f);
    cv.CanvasSetLineCap(2);
    cv.CanvasSetLineJoin(1);
    const GNg::sCANVAS_STATE stateB = cv.CanvasState();
    cv.CanvasSave();
    cv.CanvasSetGlobalAlpha(1.0f);
    cv.CanvasSetLineWidth(1.0f);
    const bool cDiff = !canvasStateSame(cv.CanvasState(), stateB);
    cv.CanvasRestore();
    const bool backB = canvasStateSame(cv.CanvasState(), stateB);
    cv.CanvasRestore();
    const bool backA = canvasStateSame(cv.CanvasState(), stateA);
    cv.CanvasEnd();
    report("d2d.canvas.state.nestedParity", cDiff && backB && backA, "两级 Save/Restore：C≠B，弹→B，弹→A");

    // Restore 逐位还原：旋转矩阵分量 + 0.1f（非精确二进制 float）按位比对
    GNg::cCANVAS2D cv2;
    cv2.CanvasBegin(nullptr);
    GNg::sMAT33 mr; GNg::M33GetRot(&mr, 33.0f);
    cv2.CanvasSetTransform(&mr);
    cv2.CanvasSetGlobalAlpha(0.1f);
    cv2.CanvasSetLineWidth(2.5f);
    cv2.CanvasSetBlend(GNg::eBLEND_MODULATE);
    cv2.CanvasSetLineCap(2);
    cv2.CanvasSetLineJoin(1);
    const GNg::sCANVAS_STATE snap = cv2.CanvasState();
    cv2.CanvasSave();
    cv2.CanvasSetTransform(nullptr);
    cv2.CanvasSetGlobalAlpha(1.0f);
    cv2.CanvasSetLineWidth(1.0f);
    cv2.CanvasSetBlend(GNg::eBLEND_NULL);
    cv2.CanvasSetLineCap(0);
    cv2.CanvasSetLineJoin(0);
    const bool changed = !canvasStateSame(cv2.CanvasState(), snap);
    cv2.CanvasRestore();
    const bool exact = canvasStateSame(cv2.CanvasState(), snap);
    cv2.CanvasEnd();
    report("d2d.canvas.state.restoreBitwise", changed && exact, "Restore 逐字段 memcmp 逐位还原（旋转矩阵/0.1f alpha）");

    // 栈溢出 always-on 守卫：32 级压满 → 第 33 次拒绝（计数+状态不变）→ 32 级弹回逐位 → 空栈守卫
    GNg::cCANVAS2D cv3;
    cv3.CanvasBegin(nullptr);
    const GNg::sCANVAS_STATE init = cv3.CanvasState();
    const unsigned int gBefore = GNg::cCANVAS2D::CanvasStateGuardViolations();
    cv3.CanvasSave(); // 第 0 级=初始状态
    for (int i = 1; i < GNg::cCANVAS2D::STATE_STACK_MAX; ++i) {
        cv3.CanvasSetGlobalAlpha((float)i / 64.0f);
        cv3.CanvasSave();
    }
    const GNg::sCANVAS_STATE top = cv3.CanvasState();
    cv3.CanvasSave(); // 溢出：depth==STATE_STACK_MAX，守卫拒绝不 OOB
    const unsigned int gAfterPush = GNg::cCANVAS2D::CanvasStateGuardViolations();
    const bool pushGuard = (gAfterPush == gBefore + 1) && canvasStateSame(cv3.CanvasState(), top);
    for (int i = 0; i < GNg::cCANVAS2D::STATE_STACK_MAX; ++i) cv3.CanvasRestore();
    const bool popOk = canvasStateSame(cv3.CanvasState(), init);
    cv3.CanvasRestore(); // 空栈：no-op+告警+计数
    const unsigned int gAfterPop = GNg::cCANVAS2D::CanvasStateGuardViolations();
    const bool popGuard = (gAfterPop == gAfterPush + 1) && canvasStateSame(cv3.CanvasState(), init);
    cv3.CanvasEnd();
    GNg::cCANVAS2D cv4;
    const bool recover = cv4.CanvasBegin(nullptr); // 守卫后引擎仍可用（无 OOB 破坏）
    cv4.CanvasEnd();
    char obuf[96];
    std::snprintf(obuf, sizeof(obuf), "守卫计数 %u→%u→%u，32 级弹回逐位=%d", gBefore, gAfterPush, gAfterPop, (int)popOk);
    report("d2d.canvas.state.overflowGuard", pushGuard && popOk && popGuard && recover, obuf);

    // 空栈 Restore + 默认状态（K4 默认：单位阵/alpha1/NORMAL/lineWidth1）
    GNg::cCANVAS2D cv5;
    cv5.CanvasBegin(nullptr);
    const GNg::sCANVAS_STATE dflt = cv5.CanvasState();
    const unsigned int g0 = GNg::cCANVAS2D::CanvasStateGuardViolations();
    cv5.CanvasRestore();
    const bool guarded = GNg::cCANVAS2D::CanvasStateGuardViolations() == g0 + 1;
    const bool unchanged = canvasStateSame(cv5.CanvasState(), dflt);
    const bool defaults = dflt.aGlobalAlpha == 1.0f && dflt.aBlend == GNg::eBLEND_NORMAL &&
                          dflt.aLineWidth == 1.0f && dflt.aTransform.m11 == 1.0f && dflt.aTransform.m31 == 0.0f;
    cv5.CanvasEnd();
    report("d2d.canvas.state.emptyRestore", guarded && unchanged && defaults, "空栈 no-op+告警+计数，默认状态不变");

    // CanvasTransform 复合语义：MultM33T(当前,xf)=当前先 xf 后；nullptr 语义
    GNg::cCANVAS2D cv6;
    cv6.CanvasBegin(nullptr);
    GNg::sMAT33 t, s;
    GNg::M33GetMove(&t, 10.0f, 20.0f);
    GNg::M33GetScale(&s, 2.0f, 3.0f);
    cv6.CanvasSetTransform(&t);
    cv6.CanvasTransform(&s); // 先平移后缩放：m31=10*2=20，m32=20*3=60
    const bool ts = cv6.CanvasState().aTransform.m11 == 2.0f && cv6.CanvasState().aTransform.m22 == 3.0f &&
                    cv6.CanvasState().aTransform.m31 == 20.0f && cv6.CanvasState().aTransform.m32 == 60.0f;
    cv6.CanvasSetTransform(&s);
    cv6.CanvasTransform(&t); // 先缩放后平移：m31=10，m32=20（平移不被前缩放放大）
    const bool st = cv6.CanvasState().aTransform.m11 == 2.0f &&
                    cv6.CanvasState().aTransform.m31 == 10.0f && cv6.CanvasState().aTransform.m32 == 20.0f;
    cv6.CanvasTransform(nullptr); // no-op
    const bool noop = cv6.CanvasState().aTransform.m31 == 10.0f;
    cv6.CanvasSetTransform(nullptr); // 单位阵
    const bool id = cv6.CanvasState().aTransform.m11 == 1.0f && cv6.CanvasState().aTransform.m31 == 0.0f;
    cv6.CanvasEnd();
    report("d2d.canvas.state.composeOrder", ts && st && noop && id, "MultM33T 当前先 xf 后；nullptr=设单位阵/复合 no-op");

    // 设值器读回 + globalAlpha 钳制 0..1
    GNg::cCANVAS2D cv7;
    cv7.CanvasBegin(nullptr);
    cv7.CanvasSetGlobalAlpha(0.5f);
    cv7.CanvasSetBlend(GNg::eBLEND_DEEPEN);
    cv7.CanvasSetLineWidth(4.0f);
    cv7.CanvasSetLineCap(2);
    cv7.CanvasSetLineJoin(1);
    const bool set = cv7.CanvasState().aGlobalAlpha == 0.5f && cv7.CanvasState().aBlend == GNg::eBLEND_DEEPEN &&
                     cv7.CanvasState().aLineWidth == 4.0f && cv7.CanvasState().aLineCap == 2 && cv7.CanvasState().aLineJoin == 1;
    cv7.CanvasSetGlobalAlpha(2.0f);
    const bool clampHi = cv7.CanvasState().aGlobalAlpha == 1.0f;
    cv7.CanvasSetGlobalAlpha(-1.0f);
    const bool clampLo = cv7.CanvasState().aGlobalAlpha == 0.0f;
    cv7.CanvasEnd();
    report("d2d.canvas.state.setters", set && clampHi && clampLo, "状态设值读回 + alpha 钳制 0..1");
}

// C1 像素站点绘制（帧3 独立像素帧：Clear 黑后画状态驱动内容；不触碰帧1/帧2）
void canvasStatePixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    // 整幅黑底走 C1 FillRect（NULL 混合）：c0 CanvasClear 屏幕路径取 ViewCur ortho
    // （headless 下为默认 800×600，≠实际帧 640×1400，只清上半——越界缺陷已报 lead，
    // 不在 C1 写域修）；FillRect 用实际帧尺寸保证整幅覆盖。
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    // 行A y300..340：纯色 FillRect / StrokeRect / DrawLine（单位阵）+ 恒等 parity
    cv.CanvasFillRect(20, 300, 60, 40, 0xFFE03030u);
    cv.CanvasSetLineWidth(4.0f);
    cv.CanvasStrokeRect(100, 300, 60, 40, 0xFF30E030u);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasDrawLine(200.0f, 320.0f, 280.0f, 320.0f, 0xFFFFFFFFu);
    cv.CanvasFillRect(300, 300, 40, 40, 0xFF30E030u);
    GNg::ImageDraw(nullptr, 360, 300, 40, 40, 0xFF30E030u, 0, 1); // 旧 API 对照
    // 行B y380..410：SetTransform 平移 T(60,0)
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
    cv.CanvasSetTransform(&mv);
    cv.CanvasFillRect(20, 380, 40, 30, 0xFFE03030u); // 落 x80..120
    cv.CanvasSetTransform(nullptr);
    // 行C y460..540：CanvasTransform 复合绕 (100,500) 转 45°（T(-c)·R·T(c)）
    cv.CanvasSave();
    GNg::sMAT33 tn, tp, rot;
    GNg::M33GetMove(&tn, -100.0f, -500.0f);
    GNg::M33GetMove(&tp, 100.0f, 500.0f);
    GNg::M33GetRot(&rot, 45.0f);
    cv.CanvasSetTransform(&tn);
    cv.CanvasTransform(&rot);
    cv.CanvasTransform(&tp);
    cv.CanvasFillRect(80, 480, 40, 40, 0xFFE0E030u); // 菱形
    cv.CanvasRestore();
    // 行D y560..610：复合顺序 ST vs TS（顺序不可交换）
    GNg::sMAT33 sc; GNg::M33GetScale(&sc, 2.0f, 1.0f);
    GNg::sMAT33 mv2; GNg::M33GetMove(&mv2, 30.0f, 0.0f);
    cv.CanvasSave();
    cv.CanvasSetTransform(&sc);
    cv.CanvasTransform(&mv2); // 先缩放后平移 → x310..350
    cv.CanvasFillRect(140, 560, 20, 20, 0xFFE030E0u);
    cv.CanvasRestore();
    cv.CanvasSave();
    cv.CanvasSetTransform(&mv2);
    cv.CanvasTransform(&sc); // 先平移后缩放 → x340..380
    cv.CanvasFillRect(140, 590, 20, 20, 0xFFE08030u);
    cv.CanvasRestore();
    // 行E y640..680：globalAlpha 折入 color alpha + blend 既有参数
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(20, 640, 40, 40, 0xFF202020u); // 底
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    cv.CanvasSetGlobalAlpha(0.5f);
    cv.CanvasFillRect(20, 640, 40, 40, 0xFFFFFFFFu); // ≈199（与旧 normal 格同数学）
    cv.CanvasSetGlobalAlpha(0.0f);
    cv.CanvasFillRect(80, 640, 40, 40, 0xFFFFFFFFu); // alpha0 不可见
    cv.CanvasSetGlobalAlpha(1.0f);
    // 行F y710..790：DrawLine 变换（平移 + 绕 (400,750) 转 90°）
    cv.CanvasSave();
    GNg::sMAT33 mv3; GNg::M33GetMove(&mv3, 0.0f, 40.0f);
    cv.CanvasSetTransform(&mv3);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasDrawLine(200.0f, 720.0f, 280.0f, 720.0f, 0xFFFFFFFFu); // 落 y760
    cv.CanvasRestore();
    cv.CanvasSave();
    GNg::sMAT33 tn2, tp2, rot2;
    GNg::M33GetMove(&tn2, -400.0f, -750.0f);
    GNg::M33GetMove(&tp2, 400.0f, 750.0f);
    GNg::M33GetRot(&rot2, 90.0f);
    cv.CanvasSetTransform(&tn2);
    cv.CanvasTransform(&rot2);
    cv.CanvasTransform(&tp2);
    cv.CanvasDrawLine(360.0f, 750.0f, 440.0f, 750.0f, 0xFFFFFFFFu); // 竖线 x400 y710..790
    cv.CanvasRestore();
    // 行G y800..900：嵌套 Save/Restore 像素 parity（restore 后绘制落外层位置）
    GNg::sMAT33 mv4; GNg::M33GetMove(&mv4, 100.0f, 0.0f);
    cv.CanvasSave();
    cv.CanvasSetTransform(&mv4); // T(100,0)
    cv.CanvasFillRect(20, 800, 40, 40, 0xFFE03030u); // x120..160
    cv.CanvasSave();
    cv.CanvasTransform(&mv4); // T(200,0)
    cv.CanvasFillRect(20, 800, 40, 40, 0xFF30E030u); // x220..260
    cv.CanvasRestore(); // 回 T(100,0)
    cv.CanvasFillRect(20, 840, 40, 20, 0xFF3030E0u); // x120..160 y840..860
    cv.CanvasRestore(); // 回单位阵
    cv.CanvasFillRect(20, 880, 40, 20, 0xFFE0E030u); // x20..60 y880..900
    // 行H y815..855 右：lineWidth 状态（屏幕像素宽）
    cv.CanvasSetLineWidth(10.0f);
    cv.CanvasDrawLine(480.0f, 820.0f, 560.0f, 820.0f, 0xFFFFFFFFu);
    cv.CanvasSetLineWidth(2.0f);
    cv.CanvasDrawLine(480.0f, 850.0f, 560.0f, 850.0f, 0xFFFFFFFFu);
    cv.CanvasEnd();
}

// C1 像素站点断言（帧3 独立 grab；不触碰帧2 的 golden 基线比对）
void canvasStatePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c1.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[96];
    const unsigned char *q = px(rgba, w, 50, 320);
    std::snprintf(buf, sizeof(buf), "(50,320)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c1.fill", q[0] > 228 && q[1] > 105 && q[1] < 135, buf); // E0→241, 30→120
    q = px(rgba, w, 101, 320);
    report("d2d.canvas.c1.strokeEdge", q[1] > 228 && q[0] > 105 && q[0] < 135, "左边框 x100±2 绿");
    q = px(rgba, w, 130, 320);
    report("d2d.canvas.c1.strokeHollow", sum3(q) < 60, "边框中心为背景");
    q = px(rgba, w, 240, 320);
    report("d2d.canvas.c1.line", sum3(q) > 500, "线中心亮");
    q = px(rgba, w, 240, 310);
    report("d2d.canvas.c1.lineOut", sum3(q) < 60, "线外 10px 背景");
    q = px(rgba, w, 320, 320);
    const unsigned char *q2 = px(rgba, w, 380, 320);
    report("d2d.canvas.c1.identityParity", sum3(q) > 400 && std::abs((int)q[0]-q2[0])<6 && std::abs((int)q[1]-q2[1])<6 && std::abs((int)q[2]-q2[2])<6, "画布单位阵 xf 与旧 API 同色");
    q = px(rgba, w, 100, 395);
    report("d2d.canvas.c1.xfTranslateOn", sum3(q) > 400, "T(60,0) 落 x80..120");
    q = px(rgba, w, 40, 395);
    report("d2d.canvas.c1.xfTranslateOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 100, 500);
    report("d2d.canvas.c1.xfRotateCenter", q[0] > 228 && q[1] > 228 && q[2] > 105 && q[2] < 135, "绕心 45° 菱形中心黄");
    q = px(rgba, w, 82, 482);
    report("d2d.canvas.c1.xfRotateCornerOut", sum3(q) < 60, "原角点位置背景");
    q = px(rgba, w, 330, 570);
    report("d2d.canvas.c1.composeST", sum3(q) > 400, "先缩放后平移 x310..350");
    q = px(rgba, w, 370, 570);
    report("d2d.canvas.c1.composeSTout", sum3(q) < 60, "ST 矩形不到 370");
    q = px(rgba, w, 360, 600);
    report("d2d.canvas.c1.composeTS", sum3(q) > 400, "先平移后缩放 x340..380");
    q = px(rgba, w, 40, 660);
    std::snprintf(buf, sizeof(buf), "(40,660)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c1.alphaHalf", q[0] > 170 && q[0] < 225, buf); // ≈199 与旧 normal 格同口径
    q = px(rgba, w, 100, 660);
    report("d2d.canvas.c1.alphaZero", sum3(q) < 60, "alpha0 不可见");
    q = px(rgba, w, 240, 760);
    report("d2d.canvas.c1.lineTranslateOn", sum3(q) > 500, "T(0,40) 线落 y760");
    q = px(rgba, w, 240, 720);
    report("d2d.canvas.c1.lineTranslateOff", sum3(q) < 60, "原 y720 背景");
    q = px(rgba, w, 400, 730);
    report("d2d.canvas.c1.lineRotateOn", sum3(q) > 500, "90° 旋转竖线 x400");
    q = px(rgba, w, 370, 750);
    report("d2d.canvas.c1.lineRotateOff", sum3(q) < 60, "原水平位置背景");
    q = px(rgba, w, 140, 820);
    report("d2d.canvas.c1.nestOuter", q[0] > 228 && q[1] > 105 && q[1] < 135, "外层 T(100) 红 x120..160");
    q = px(rgba, w, 240, 820);
    report("d2d.canvas.c1.nestInner", q[1] > 228 && q[0] > 105 && q[0] < 135, "内层 T(200) 绿 x220..260");
    q = px(rgba, w, 140, 850);
    report("d2d.canvas.c1.nestRestore1", q[2] > 228 && q[0] > 105 && q[0] < 135, "弹回外层 T(100) 蓝");
    q = px(rgba, w, 40, 890);
    report("d2d.canvas.c1.nestRestore0", q[0] > 228 && q[1] > 228 && q[2] > 105 && q[2] < 135, "弹回单位阵黄 x20..60");
    q = px(rgba, w, 240, 850);
    report("d2d.canvas.c1.nestNoLeak", sum3(q) < 60, "内层变换不泄漏到 restore 后绘制");
    q = px(rgba, w, 520, 823);
    report("d2d.canvas.c1.width10on", sum3(q) > 500, "宽 10 覆盖 y823");
    q = px(rgba, w, 520, 812);
    report("d2d.canvas.c1.width10off", sum3(q) < 60, "y812 在宽 10 外");
    q = px(rgba, w, 520, 850);
    report("d2d.canvas.c1.width2on", sum3(q) > 500, "宽 2 中心亮");
    q = px(rgba, w, 520, 845);
    report("d2d.canvas.c1.width2off", sum3(q) < 60, "y845 在宽 2 外");
    GN_GrabFrameFree(rgba);
}
