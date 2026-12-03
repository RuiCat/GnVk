// tests/draw2dCheck/sites_c2.cpp — canvas-c0-c7 C2 保留路径+填充/描边站点（帧0/4/5；自 main.cpp 逐字移入）
//
// 职责：C2 路径行为站点（帧0，纯 CPU 断言）+ 帧4 填充 / 帧5 描边独立像素帧绘制与 grab 断言。
// 帧1/2/3 渲染路径零改动，golden 基线帧=帧2 逐字节不变。
#include "draw2dCheck.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>

// ── canvas-c0-c7 C2：保留路径 + 填充/描边站点（additive；行为站点帧0，像素站点新独立帧4/5；
//    帧1/2/3 渲染路径零改动，golden 基线帧=帧2 逐字节不变）──

// C2 行为站点（帧0 运行；纯 CPU 断言，不依赖像素）
void canvasPathSites() {
    // record/clear/empty：MoveTo/LineTo 开放轮廓 + Rect 独立闭合轮廓
    GNg::cPATH2D p;
    const bool empty0 = p.PathEmpty();
    p.PathMoveTo(10.0f, 20.0f);
    p.PathLineTo(30.0f, 40.0f);
    p.PathRect(0.0f, 0.0f, 10.0f, 10.0f);
    const int cnt = p.PathContourCount();
    p.PathClear();
    report("d2d.canvas.path.record", empty0 && cnt == 2 && p.PathEmpty() && p.PathContourCount() == 0,
           "MoveTo/LineTo+Rect=2 轮廓，Clear 归零");

    // PathTransform 纯函数：变换副本、原路径逐位不变、nullptr=恒等副本
    p.PathRect(0.0f, 0.0f, 40.0f, 20.0f);
    std::vector<GNg::cPATH2D::sFLAT_CONTOUR> fa, fb, fq, fr;
    p.PathFlatten(fa);
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 100.0f, 50.0f);
    const GNg::cPATH2D q = p.PathTransform(&mv);
    p.PathFlatten(fb);
    q.PathFlatten(fq);
    const GNg::cPATH2D r = p.PathTransform(nullptr);
    r.PathFlatten(fr);
    const bool shapeSame = fa.size() == 1 && fb.size() == 1 && fq.size() == 1 && fr.size() == 1 &&
        fa[0].aPts.size() == fb[0].aPts.size() && fa[0].aPts.size() == fq[0].aPts.size() &&
        fa[0].aPts.size() == fr[0].aPts.size() && fa[0].aPts.size() == 4;
    bool orig = true, moved = true;
    for (size_t i = 0; shapeSame && i < fa[0].aPts.size(); ++i) {
        if (std::memcmp(&fa[0].aPts[i], &fb[0].aPts[i], sizeof(GNg::sVEC2)) != 0) orig = false;
        if (std::fabs(fq[0].aPts[i].x - (fa[0].aPts[i].x + 100.0f)) > 1e-4f ||
            std::fabs(fq[0].aPts[i].y - (fa[0].aPts[i].y + 50.0f)) > 1e-4f) moved = false;
    }
    const bool idcopy = shapeSame &&
        std::memcmp(fr[0].aPts.data(), fa[0].aPts.data(), fa[0].aPts.size() * sizeof(GNg::sVEC2)) == 0;
    report("d2d.canvas.path.transformPure", shapeSame && orig && moved && idcopy,
           "副本 +100/+50，原路径逐位不变，nullptr=恒等副本");

    // flatten：rect 4 点闭合；bezier 细分 >2 点端点精确；arc 90° 终点 (0,10)
    p.PathClear();
    p.PathMoveTo(0.0f, 0.0f);
    p.PathBezier(10.0f, -20.0f, 30.0f, -20.0f, 40.0f, 0.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool bez = fa.size() == 1 && fa[0].aPts.size() > 2 &&
        fa[0].aPts.front().x == 0.0f && fa[0].aPts.front().y == 0.0f &&
        std::fabs(fa[0].aPts.back().x - 40.0f) < 1e-4f && std::fabs(fa[0].aPts.back().y) < 1e-4f;
    p.PathClear();
    p.PathArc(0.0f, 0.0f, 10.0f, 0.0f, 90.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool arc = fa.size() == 1 && fa[0].aPts.size() >= 3 &&
        std::fabs(fa[0].aPts.back().x) < 0.01f && std::fabs(fa[0].aPts.back().y - 10.0f) < 0.01f;
    p.PathClear();
    p.PathRect(0.0f, 0.0f, 10.0f, 10.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool rect = fa.size() == 1 && fa[0].aPts.size() == 4 && fa[0].aClosed;
    report("d2d.canvas.path.flatten", bez && arc && rect, "bezier 细分/arc 终点(0,10)/rect 4 点闭合");

    // close 语义：闭合后当前点=起点，后续 LineTo 自该点起新轮廓
    p.PathClear();
    p.PathMoveTo(0.0f, 0.0f);
    p.PathLineTo(10.0f, 0.0f);
    p.PathLineTo(10.0f, 10.0f);
    p.PathClose();
    p.PathLineTo(20.0f, 20.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool close = fa.size() == 2 && fa[0].aClosed && fa[0].aPts.size() == 3 &&
        fa[1].aPts.size() == 2 && fa[1].aPts[0].x == 0.0f && fa[1].aPts[0].y == 0.0f &&
        fa[1].aPts[1].x == 20.0f && fa[1].aPts[1].y == 20.0f;
    report("d2d.canvas.path.close", close, "close 后 LineTo 自起点起新轮廓");

    // arcTo 切线弧：终点=切点 T1(10,0)，非拐角 (0,0)/(20,0)
    p.PathClear();
    p.PathMoveTo(0.0f, 20.0f);
    p.PathArcTo(0.0f, 0.0f, 20.0f, 0.0f, 10.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool arcto = fa.size() == 1 &&
        std::fabs(fa[0].aPts.back().x - 10.0f) < 0.01f && std::fabs(fa[0].aPts.back().y) < 0.01f;
    report("d2d.canvas.path.arcTo", arcto, "arcTo 终点=切点 (10,0)");

    // ellipse/roundrect：闭合轮廓 + 曲线细分点数
    p.PathClear();
    p.PathEllipse(50.0f, 50.0f, 30.0f, 20.0f);
    p.PathRoundRect(0.0f, 0.0f, 40.0f, 30.0f, 8.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool shapes = fa.size() == 2 && fa[0].aClosed && fa[1].aClosed &&
        fa[0].aPts.size() >= 8 && fa[1].aPts.size() >= 12;
    report("d2d.canvas.path.shapes", shapes, "ellipse/roundrect 闭合轮廓+曲线细分");
}
// C2 填充像素站点绘制（帧4 独立像素帧；黑底走 FillRect 整幅，M-known-defects-59 绕行）
void canvasPathFillPixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    GNg::cPATH2D p;
    // 行A y300..340：rect 填充 + 孔洞（nonzero 默认：外 CW + 孔 CCW）
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(20.0f, 300.0f, 60.0f, 40.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathRect(120.0f, 300.0f, 80.0f, 40.0f);
    p.PathMoveTo(140.0f, 310.0f);
    p.PathLineTo(140.0f, 330.0f);
    p.PathLineTo(180.0f, 330.0f);
    p.PathLineTo(180.0f, 310.0f);
    p.PathClose();
    cv.CanvasFill(p);
    // 行B y400..450：nonzero/evenodd 同向嵌套差异 + nonzero 部分重叠并集
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRect(20.0f, 400.0f, 80.0f, 50.0f);
    p.PathRect(40.0f, 410.0f, 40.0f, 30.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 内绕数 2 → 填
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathRect(160.0f, 400.0f, 80.0f, 50.0f);
    p.PathRect(180.0f, 410.0f, 40.0f, 30.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_EVENODD); // 内深度 1 → 孔
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(280.0f, 400.0f, 60.0f, 40.0f);
    p.PathRect(310.0f, 410.0f, 60.0f, 40.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 部分重叠=并集
    // 行C y500..560：ellipse / roundrect / 孔中岛（nonzero）
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathEllipse(60.0f, 530.0f, 30.0f, 20.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRoundRect(120.0f, 500.0f, 80.0f, 50.0f, 12.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathRect(240.0f, 500.0f, 80.0f, 60.0f);
    p.PathMoveTo(250.0f, 510.0f);
    p.PathLineTo(250.0f, 550.0f);
    p.PathLineTo(310.0f, 550.0f);
    p.PathLineTo(310.0f, 510.0f);
    p.PathClose();
    p.PathRect(265.0f, 520.0f, 30.0f, 20.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 孔 w0、岛 w1 → 岛填
    // 行D y600..670：arc 饼 / bezier 闭合形 / quadratic 闭合形 / arcTo 圆角块
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathMoveTo(60.0f, 640.0f);
    p.PathArc(60.0f, 640.0f, 30.0f, 0.0f, 90.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathMoveTo(140.0f, 660.0f);
    p.PathBezier(160.0f, 600.0f, 200.0f, 600.0f, 220.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathMoveTo(260.0f, 660.0f);
    p.PathQuadratic(290.0f, 600.0f, 320.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathMoveTo(360.0f, 660.0f);
    p.PathLineTo(360.0f, 620.0f);
    p.PathArcTo(360.0f, 600.0f, 380.0f, 600.0f, 15.0f);
    p.PathLineTo(420.0f, 600.0f);
    p.PathLineTo(420.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    // 行E y720..770：矩阵传值 + PathTransform 纯函数像素版（原路径/副本/旋转副本）
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(20.0f, 720.0f, 40.0f, 40.0f);
    cv.CanvasSave();
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
    cv.CanvasSetTransform(&mv);
    cv.CanvasFill(p); // 落 x80..120
    cv.CanvasRestore();
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathRect(180.0f, 720.0f, 40.0f, 40.0f);
    GNg::sMAT33 mv2; GNg::M33GetMove(&mv2, 100.0f, 0.0f);
    const GNg::cPATH2D q = p.PathTransform(&mv2);
    cv.CanvasFill(p); // 原路径 x180..220（纯函数不改原路径）
    cv.CanvasFill(q); // 副本 x280..320
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRect(360.0f, 720.0f, 40.0f, 40.0f);
    GNg::sMAT33 tn, tp, rot;
    GNg::M33GetMove(&tn, -380.0f, -740.0f);
    GNg::M33GetMove(&tp, 380.0f, 740.0f);
    GNg::M33GetRot(&rot, 45.0f);
    GNg::sMAT33 rm = tn; GNg::MultM33T(&rm, &rot); GNg::MultM33T(&rm, &tp);
    const GNg::cPATH2D rq = p.PathTransform(&rm);
    cv.CanvasFill(rq); // 菱形中心 (380,740)
    cv.CanvasEnd();
}

// C2 填充像素站点断言（帧4 独立 grab；不触碰帧2 的 golden 基线比对）
void canvasPathFillPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c2.fillGrab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[96];
    const unsigned char *q;
    // 行A：rect / 孔洞
    q = px(rgba, w, 50, 320);
    std::snprintf(buf, sizeof(buf), "(50,320)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c2.rectIn", q[0] > 228 && q[1] > 105 && q[1] < 135, buf);
    q = px(rgba, w, 90, 320);
    report("d2d.canvas.c2.rectOut", sum3(q) < 60, "rect 外背景");
    q = px(rgba, w, 130, 320);
    report("d2d.canvas.c2.holeRing", q[1] > 228 && q[0] > 105 && q[0] < 135, "孔外环绿");
    q = px(rgba, w, 160, 320);
    report("d2d.canvas.c2.holeEmpty", sum3(q) < 60, "nonzero 孔空（CCW 绕数抵消）");
    // 行B：nonzero/evenodd 差异 + 部分重叠并集
    q = px(rgba, w, 60, 425);
    report("d2d.canvas.c2.nonzeroInner", sum3(q) > 400, "同向嵌套 nonzero 内绕数 2 填");
    q = px(rgba, w, 200, 425);
    report("d2d.canvas.c2.evenoddInner", sum3(q) < 60, "同向嵌套 evenodd 内深度 1 孔");
    q = px(rgba, w, 165, 425);
    report("d2d.canvas.c2.evenoddRing", sum3(q) > 400, "evenodd 外环填");
    q = px(rgba, w, 325, 425);
    report("d2d.canvas.c2.overlapOn", sum3(q) > 400, "nonzero 部分重叠区填（并集）");
    q = px(rgba, w, 360, 445);
    report("d2d.canvas.c2.overlapTail", sum3(q) > 400, "nonzero 单轮廓区填");
    // 行C：ellipse / roundrect / 孔中岛
    q = px(rgba, w, 60, 530);
    report("d2d.canvas.c2.ellipseIn", sum3(q) > 400, "椭圆中心有色");
    q = px(rgba, w, 60, 556);
    report("d2d.canvas.c2.ellipseOut", sum3(q) < 60, "ry=20 外（556）背景");
    q = px(rgba, w, 160, 525);
    report("d2d.canvas.c2.roundIn", sum3(q) > 400, "圆角矩形中心有色");
    q = px(rgba, w, 122, 502);
    report("d2d.canvas.c2.roundCorner", sum3(q) < 60, "尖角位置被切掉");
    q = px(rgba, w, 244, 530);
    report("d2d.canvas.c2.islandRing", sum3(q) > 400, "孔中岛外环有色");
    q = px(rgba, w, 255, 515);
    report("d2d.canvas.c2.islandHole", sum3(q) < 60, "孔区（岛外）空");
    q = px(rgba, w, 280, 530);
    report("d2d.canvas.c2.islandIn", sum3(q) > 400, "孔内岛填（nonzero w1）");
    // 行D：arc 饼 / bezier / quadratic / arcTo
    q = px(rgba, w, 75, 655);
    report("d2d.canvas.c2.arcPieIn", sum3(q) > 400, "90° 饼内有色");
    q = px(rgba, w, 45, 625);
    report("d2d.canvas.c2.arcPieOut", sum3(q) < 60, "对侧象限背景");
    q = px(rgba, w, 180, 640);
    report("d2d.canvas.c2.bezierIn", sum3(q) > 400, "bezier 闭合形内有色");
    q = px(rgba, w, 180, 600);
    report("d2d.canvas.c2.bezierOut", sum3(q) < 60, "曲线顶点上方背景");
    q = px(rgba, w, 290, 645);
    report("d2d.canvas.c2.quadIn", sum3(q) > 400, "quadratic 闭合形内有色");
    q = px(rgba, w, 290, 615);
    report("d2d.canvas.c2.quadOut", sum3(q) < 60, "曲线顶点上方背景");
    q = px(rgba, w, 390, 630);
    report("d2d.canvas.c2.arcToIn", sum3(q) > 400, "arcTo 圆角块内有色");
    q = px(rgba, w, 362, 602);
    report("d2d.canvas.c2.arcToCorner", sum3(q) < 60, "arcTo 圆角切掉处背景");
    // 行E：矩阵传值 / PathTransform 纯函数
    q = px(rgba, w, 100, 740);
    report("d2d.canvas.c2.xfOn", sum3(q) > 400, "T(60,0) 填充落 x80..120");
    q = px(rgba, w, 40, 740);
    report("d2d.canvas.c2.xfOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 200, 740);
    report("d2d.canvas.c2.origIn", sum3(q) > 400, "PathTransform 原路径不变");
    q = px(rgba, w, 300, 740);
    report("d2d.canvas.c2.copyIn", sum3(q) > 400, "变换副本落 x280..320");
    q = px(rgba, w, 380, 740);
    report("d2d.canvas.c2.rotCenter", sum3(q) > 400, "45° 旋转副本菱形中心有色");
    q = px(rgba, w, 362, 722);
    report("d2d.canvas.c2.rotCorner", sum3(q) < 60, "原角点位置背景");
    GN_GrabFrameFree(rgba);
}
// C2 描边像素站点绘制（帧5 独立像素帧：3×3 cap/join 全组合网格 + 屏幕像素宽 + 闭合环）
void canvasStrokePixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    cv.CanvasSetStrokeColor(0xFFFFFFFFu);
    cv.CanvasSetLineWidth(16.0f); // hw=8
    GNg::cPATH2D p;
    const int cx[3] = {20, 220, 420};  // join 列：0=miter 1=round 2=bevel
    const int cy[3] = {300, 470, 640}; // cap 行：0=butt 1=round 2=square
    for (int ci = 0; ci < 3; ++ci) {
        for (int ji = 0; ji < 3; ++ji) {
            cv.CanvasSetLineCap((unsigned char)ci);
            cv.CanvasSetLineJoin((unsigned char)ji);
            p.PathClear();
            p.PathMoveTo((float)(cx[ji] + 20), (float)(cy[ci] + 30));
            p.PathLineTo((float)(cx[ji] + 100), (float)(cy[ci] + 30));
            p.PathLineTo((float)(cx[ji] + 100), (float)(cy[ci] + 110));
            cv.CanvasStroke(p);
        }
    }
    // 屏幕像素宽：S(3,3) 下宽 6 → 屏幕 hw3（不随矩阵缩放成 hw9）
    cv.CanvasSetStrokeColor(0xFFE03030u);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasSetLineCap(0);
    cv.CanvasSetLineJoin(0);
    cv.CanvasSave();
    GNg::sMAT33 sc; GNg::M33GetScale(&sc, 3.0f, 3.0f);
    cv.CanvasSetTransform(&sc);
    p.PathClear();
    p.PathMoveTo(20.0f, 270.0f);
    p.PathLineTo(60.0f, 270.0f);
    cv.CanvasStroke(p); // 屏幕 (60,810)-(180,810)
    cv.CanvasRestore();
    // 闭合轮廓描边（rect 环，miter 角）
    cv.CanvasSetStrokeColor(0xFF30E030u);
    cv.CanvasSetLineWidth(8.0f);
    p.PathClear();
    p.PathRect(240.0f, 780.0f, 80.0f, 60.0f);
    cv.CanvasStroke(p);
    // 描边色状态（aStrokeColor 消费）
    cv.CanvasSetStrokeColor(0xFF3030E0u);
    cv.CanvasSetLineWidth(6.0f);
    p.PathClear();
    p.PathMoveTo(400.0f, 790.0f);
    p.PathLineTo(480.0f, 790.0f);
    cv.CanvasStroke(p);
    cv.CanvasEnd();
}

// C2 描边像素站点断言（帧5 独立 grab；9 组合 ×4 探针 + 宽/闭合/色 8）
void canvasStrokePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c2.strokeGrab", false, "GN_GrabFrame 返回空");
        return;
    }
    const int cx[3] = {20, 220, 420};
    const int cy[3] = {300, 470, 640};
    const char *capName[3] = {"butt", "round", "square"};
    const char *joinName[3] = {"miter", "round", "bevel"};
    char name[64], buf[96];
    for (int ci = 0; ci < 3; ++ci) {
        for (int ji = 0; ji < 3; ++ji) {
            const int x0 = cx[ji], y0 = cy[ci];
            const unsigned char *q;
            // capP：起点前 4px → square/round 有色，butt 背景
            q = px(rgba, w, x0 + 16, y0 + 30);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.capP", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 16, y0 + 30, sum3(q));
            report(name, ci == 0 ? sum3(q) < 60 : sum3(q) > 500, buf);
            // capQ：起点斜外 9.19px → 仅 square 有色（round 半径 8 不及）
            q = px(rgba, w, x0 + 13, y0 + 23);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.capQ", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 13, y0 + 23, sum3(q));
            report(name, ci == 2 ? sum3(q) > 500 : sum3(q) < 60, buf);
            // joinJ：miter 尖内、round 半径外 → 仅 miter 有色
            q = px(rgba, w, x0 + 106, y0 + 23);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.joinJ", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 106, y0 + 23, sum3(q));
            report(name, ji == 0 ? sum3(q) > 500 : sum3(q) < 60, buf);
            // joinK：round 半径内、bevel 斜边外 → miter/round 有色，bevel 背景
            q = px(rgba, w, x0 + 105, y0 + 25);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.joinK", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 105, y0 + 25, sum3(q));
            report(name, ji == 2 ? sum3(q) < 60 : sum3(q) > 500, buf);
            // segOn：水平段内部 → 全组合有色（段 quad 绕向/剔除回归）
            q = px(rgba, w, x0 + 60, y0 + 30);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.segOn", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 60, y0 + 30, sum3(q));
            report(name, sum3(q) > 500, buf);
            // endP：末端外 4px → square/round 有色，butt 背景（末端 cap 绕向回归）
            q = px(rgba, w, x0 + 100, y0 + 114);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.endP", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 100, y0 + 114, sum3(q));
            report(name, ci == 0 ? sum3(q) < 60 : sum3(q) > 500, buf);
        }
    }
    const unsigned char *q;
    q = px(rgba, w, 170, 810);
    report("d2d.canvas.c2.widthPosOn", sum3(q) > 400, "S(3,3) 线落屏幕 x60..180");
    q = px(rgba, w, 30, 810);
    report("d2d.canvas.c2.widthPosOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 120, 811);
    report("d2d.canvas.c2.widthScreenOn", sum3(q) > 400, "宽 6 屏幕 hw3 覆盖 y811");
    q = px(rgba, w, 120, 816);
    report("d2d.canvas.c2.widthScreenOff", sum3(q) < 60, "y816 在宽 6 外（宽若随矩阵缩放则在此内）");
    q = px(rgba, w, 280, 780);
    report("d2d.canvas.c2.closedEdge", sum3(q) > 400, "闭合环顶边有色");
    q = px(rgba, w, 280, 810);
    report("d2d.canvas.c2.closedHollow", sum3(q) < 60, "环中心背景");
    q = px(rgba, w, 238, 778);
    report("d2d.canvas.c2.closedCorner", sum3(q) > 400, "闭合环 miter 角补几何有色");
    q = px(rgba, w, 440, 790);
    std::snprintf(buf, sizeof(buf), "(440,790)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c2.strokeColor", q[2] > 228 && q[0] > 105 && q[0] < 135, buf);
    GN_GrabFrameFree(rgba);
}
