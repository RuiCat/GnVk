// tests/draw2dCheck/sites_c4a.cpp — canvas-c0-c7 C4a 库扩展站点（帧0 行为 / 帧7 独立像素帧）
//
// 职责：断言论断四修复后的行为（L3 用户裁决 D3）：
//   ① 反馈混合（P7 可分离混合，blendmode 3/4/7/10/12/13）接 xf（CPU 过矩阵）；
//   ② 反馈混合在 ClipPath 激活时走 stencil 测试变体（不再绕过剪裁）；
//   ③ screen(9)/darken(6,8) 在 clip 与 RT 上下文不退 NORMAL；
//   ④ ClipPath2DPushEx 多轮廓 evenodd/孔洞（stencil INVERT）内外断言（含 nonzero 规范孔洞与
//      同向嵌套=填充的 nonzero 语义）。
// 帧 1..6 渲染路径零改动，golden 基线帧=帧2 逐字节不变（全帧 sha256 diff=0 由 sites_golden 锁定）。
#include "draw2dCheck.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

// ── 帧0 行为站点（纯 CPU/stencil 状态断言；不依赖像素）──
void canvasClipSites() {
    GNg::sVEC2 sq[4] = {GNg::sVEC2(20, 20), GNg::sVEC2(52, 20), GNg::sVEC2(52, 52), GNg::sVEC2(20, 52)};
    int ends[1] = {4};
    int badEnds[1] = {5};
    int gapEnds[2] = {4, 6};
    report("d2d.canvas.c4a.pushExNull", GNg::ClipPath2DPushEx(nullptr, 4, ends, 1, 1) == false,
           "空 pts 返回 false");
    report("d2d.canvas.c4a.pushExCount", GNg::ClipPath2DPushEx(sq, 2, ends, 1, 1) == false,
           "count<3 返回 false");
    report("d2d.canvas.c4a.pushExEnds", GNg::ClipPath2DPushEx(sq, 4, badEnds, 1, 1) == false,
           "轮廓末点越界返回 false");
    report("d2d.canvas.c4a.pushExGap", GNg::ClipPath2DPushEx(sq, 4, gapEnds, 2, 1) == false,
           "轮廓未恰好覆盖 pts 返回 false");
    report("d2d.canvas.c4a.pushExRule", GNg::ClipPath2DPushEx(sq, 4, ends, 1, 2) == false,
           "非法 rule 返回 false");
    // 合法单轮廓 evenodd push/pop
    const bool ok = GNg::ClipPath2DPushEx(sq, 4, ends, 1, 1);
    report("d2d.canvas.c4a.pushExOk", ok && GNg::ClipPath2DActive(), "合法 evenodd push 成功且活跃");
    GNg::ClipPath2DPop();
    report("d2d.canvas.c4a.pushExPop", !GNg::ClipPath2DActive(), "pop 后 clip 不活跃");
    // ≤8 层上限：前 8 层成功，第 9 层 false（不静默越界）
    bool allOk = true;
    for (int i = 0; i < 8; ++i) allOk = GNg::ClipPath2DPushEx(sq, 4, ends, 1, 1) && allOk;
    const bool ninth = GNg::ClipPath2DPushEx(sq, 4, ends, 1, 1);
    for (int i = 0; i < 8; ++i) GNg::ClipPath2DPop();
    report("d2d.canvas.c4a.pushEx8", allOk && !ninth && !GNg::ClipPath2DActive(),
           "8 层成功、第 9 层返回 false、pop 清空");
    // RT 趟无 stencil 附件：如实返回 false（与旧 ClipPath2DPush 口径一致）
    static GNg::sIMAGE rt16;
    if (!rt16.vkImage) rt16.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
    rt16.BeginRender(0, false, true);
    const bool rtPush = GNg::ClipPath2DPushEx(sq, 4, ends, 1, 1);
    rt16.EndRender();
    report("d2d.canvas.c4a.pushExRt", !rtPush, "RT 趟无 stencil 返回 false");
}

// ── 帧7 独立像素帧：绘制 ──
namespace {

// 建一块 32×32 RT，用 base+overlay 混合画满，返回 RT 句柄。
GNg::sIMAGE *c4aBuildRt(GNg::sIMAGE &rt, unsigned int baseColor, unsigned int overlayColor,
                       unsigned short blend) {
    if (!rt.vkImage) rt.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
    rt.BeginRender(0, false, true);
    GNg::ImageDraw(0, 0, 0, 32, 32, baseColor, 0, 1);
    GNg::ImageDraw(0, 0, 0, 32, 32, overlayColor, 0, blend);
    rt.EndRender();
    return &rt;
}

} // namespace

void canvasC4aPixelSites() {
    const unsigned int baseGray = 0xFF606060u;
    const unsigned int midGray = 0xFF808080u;
    const unsigned int highGray = 0xFFC0C0C0u;
    // A：反馈混合 + xf（对照 rect / 被变换 rect / 反馈叠加）
    GNg::ImageDraw(0, 20, 20, 60, 60, baseGray, 0, 1);   // 对照
    GNg::ImageDraw(0, 100, 20, 60, 60, baseGray, 0, 1);  // 基底（反馈应落到 +60 后）
    {
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 60.0f, 0.0f);
        GNg::ImageDraw(0, 100, 20, 60, 60, highGray, 0, 3, 0, 0, 0, 0, &mv); // soft-light + xf
    }
    // B：反馈混合 + ClipPath（圆内应混合，圆外保持基底）
    GNg::ImageDraw(0, 200, 20, 100, 60, baseGray, 0, 1);
    GNg::ClipPath2DPushCircle(250, 50, 25);
    GNg::ImageDraw(0, 200, 20, 100, 60, highGray, 0, 3);
    GNg::ClipPath2DPop();
    // C：screen(9) + clip（圆内 screen 提亮；圆外基底）；midGray 对照 rect 在 (580,20)
    GNg::ImageDraw(0, 580, 20, 40, 40, midGray, 0, 1);
    GNg::ImageDraw(0, 320, 20, 60, 60, midGray, 0, 1);
    GNg::ClipPath2DPushCircle(350, 50, 25);
    GNg::ImageDraw(0, 320, 20, 60, 60, midGray, 0, 9);
    GNg::ClipPath2DPop();
    // D：darken(6) + clip（深色 min 保持 0x60；若退 NORMAL 会变亮 0xC0）
    GNg::ImageDraw(0, 400, 20, 60, 60, baseGray, 0, 1);
    GNg::ClipPath2DPushCircle(430, 50, 25);
    GNg::ImageDraw(0, 400, 20, 60, 60, highGray, 0, 6);
    GNg::ClipPath2DPop();
    // E：evenodd/孔洞（外方 + 内方孔；外=30..130 x 1220..1320，孔=60..100 x 1250..1290）
    {
        GNg::sVEC2 evenoddPts[8] = {GNg::sVEC2(30, 1220), GNg::sVEC2(130, 1220), GNg::sVEC2(130, 1320), GNg::sVEC2(30, 1320),
                                    GNg::sVEC2(60, 1250), GNg::sVEC2(100, 1250), GNg::sVEC2(100, 1290), GNg::sVEC2(60, 1290)};
        int ends[2] = {4, 8};
        GNg::ClipPath2DPushEx(evenoddPts, 8, ends, 2, 1);
        GNg::ImageDraw(0, 10, 1200, 140, 140, 0xFF30E060u, 0, 1);
        GNg::ClipPath2DPop();
    }
    // F：nonzero 规范孔（内方反向绕向；外 +1 内 -1 → 绕数和 0 → 孔）
    {
        GNg::sVEC2 nzPts[8] = {GNg::sVEC2(180, 1220), GNg::sVEC2(280, 1220), GNg::sVEC2(280, 1320), GNg::sVEC2(180, 1320),
                               GNg::sVEC2(210, 1250), GNg::sVEC2(210, 1290), GNg::sVEC2(270, 1290), GNg::sVEC2(270, 1250)};
        int ends[2] = {4, 8};
        GNg::ClipPath2DPushEx(nzPts, 8, ends, 2, 0);
        GNg::ImageDraw(0, 160, 1200, 140, 140, 0xFF30E060u, 0, 1);
        GNg::ClipPath2DPop();
    }
    // G：nonzero 同向嵌套（内外同绕向 → 绕数和 2 → 填充，无孔）
    {
        GNg::sVEC2 nzPts[8] = {GNg::sVEC2(340, 1220), GNg::sVEC2(440, 1220), GNg::sVEC2(440, 1320), GNg::sVEC2(340, 1320),
                               GNg::sVEC2(370, 1250), GNg::sVEC2(430, 1250), GNg::sVEC2(430, 1290), GNg::sVEC2(370, 1290)};
        int ends[2] = {4, 8};
        GNg::ClipPath2DPushEx(nzPts, 8, ends, 2, 0);
        GNg::ImageDraw(0, 320, 1200, 140, 140, 0xFF30E060u, 0, 1);
        GNg::ClipPath2DPop();
    }
    // H：RT 上下文 screen(9)/darken(6,8)（与同参数 NORMAL 对照，退 NORMAL 时两者相等）
    {
        static GNg::sIMAGE rtScreen, rtNormal, rtDarken, rtDarkenNormal;
        c4aBuildRt(rtScreen, midGray, midGray, 9);
        c4aBuildRt(rtNormal, midGray, midGray, 1);
        c4aBuildRt(rtDarken, baseGray, highGray, 6);
        c4aBuildRt(rtDarkenNormal, baseGray, highGray, 1);
        GNg::ImageDraw(&rtScreen, 480, 20, 32, 32, 0xFFFFFFFFu, 0, 1);
        GNg::ImageDraw(&rtNormal, 520, 20, 32, 32, 0xFFFFFFFFu, 0, 1);
        GNg::ImageDraw(&rtDarken, 480, 70, 32, 32, 0xFFFFFFFFu, 0, 1);
        GNg::ImageDraw(&rtDarkenNormal, 520, 70, 32, 32, 0xFFFFFFFFu, 0, 1);
    }
}

// ── 帧7 独立像素帧：grab 断言 ──
void canvasC4aPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c4a.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[128];
    const unsigned char *q;
    const int control = sum3(px(rgba, w, 50, 50)); // 对照 rect（纯基底灰）
    // ① 反馈 + xf：变换后位置有混合、原位置仍是基底
    q = px(rgba, w, 190, 50);
    const int xfMoved = sum3(q);
    std::snprintf(buf, sizeof(buf), "变换后(190,50) sum=%d 对照=%d", xfMoved, control);
    report("d2d.canvas.c4a.feedbackXfMoved", xfMoved > control + 30, buf);
    q = px(rgba, w, 120, 50);
    const int xfBase = sum3(q);
    std::snprintf(buf, sizeof(buf), "原位置(120,50) sum=%d 对照=%d", xfBase, control);
    report("d2d.canvas.c4a.feedbackXfBase", std::abs(xfBase - control) <= 6, buf);
    // ② 反馈 + clip：圆内混合、圆外保持基底（未走 stencil 时圆外也会混合）
    q = px(rgba, w, 250, 50);
    const int clipIn = sum3(q);
    q = px(rgba, w, 210, 30);
    const int clipOut = sum3(q);
    std::snprintf(buf, sizeof(buf), "圆内=%d 圆外=%d 对照=%d", clipIn, clipOut, control);
    report("d2d.canvas.c4a.feedbackClip", clipIn > clipOut + 30 && std::abs(clipOut - control) <= 6, buf);
    // ③ screen(9) + clip：圆内 screen 提亮，圆外保持基底（对照 = 同色 midGray rect）
    const int midControl = sum3(px(rgba, w, 600, 40));
    q = px(rgba, w, 350, 50);
    const int scIn = sum3(q);
    q = px(rgba, w, 330, 30);
    const int scOut = sum3(q);
    std::snprintf(buf, sizeof(buf), "screen 圆内=%d 圆外=%d 对照=%d", scIn, scOut, midControl);
    report("d2d.canvas.c4a.screenClip", scIn > scOut + 60 && std::abs(scOut - midControl) <= 6, buf);
    // ④ darken(6) + clip：min 保持基底（退 NORMAL 会替换为高灰、变亮）
    q = px(rgba, w, 430, 50);
    const int dkIn = sum3(q);
    q = px(rgba, w, 410, 30);
    const int dkOut = sum3(q);
    std::snprintf(buf, sizeof(buf), "darken 圆内=%d 圆外=%d 对照=%d", dkIn, dkOut, control);
    report("d2d.canvas.c4a.darkenClip", std::abs(dkIn - dkOut) <= 8 && dkIn < control + 30, buf);
    // ⑤ evenodd 孔洞：外圈内实、孔内背景、外圈外背景
    q = px(rgba, w, 40, 1240);
    const int eoIn = sum3(q);
    q = px(rgba, w, 80, 1270);
    const int eoHole = sum3(q);
    q = px(rgba, w, 150, 1240);
    const int eoOut = sum3(q);
    std::snprintf(buf, sizeof(buf), "实=%d 孔=%d 外=%d", eoIn, eoHole, eoOut);
    report("d2d.canvas.c4a.evenoddHoles", eoIn > 300 && eoHole < 60 && eoOut < 60, buf);
    // ⑥ nonzero 规范孔（内反向）：孔内背景
    q = px(rgba, w, 190, 1240);
    const int nzIn = sum3(q);
    q = px(rgba, w, 230, 1270);
    const int nzHole = sum3(q);
    std::snprintf(buf, sizeof(buf), "nonzero 实=%d 孔=%d", nzIn, nzHole);
    report("d2d.canvas.c4a.nonzeroHole", nzIn > 300 && nzHole < 60, buf);
    // ⑦ nonzero 同向嵌套：绕数和 2 → 填充（无孔）
    q = px(rgba, w, 400, 1270);
    const int nzFill = sum3(q);
    std::snprintf(buf, sizeof(buf), "nonzero 同向嵌套中心 sum=%d", nzFill);
    report("d2d.canvas.c4a.nonzeroSameWinding", nzFill > 300, buf);
    // ⑧ RT screen/darken 与 NORMAL 对照（退 NORMAL 时两组相等）
    q = px(rgba, w, 496, 36);
    const int rtScreen = sum3(q);
    q = px(rgba, w, 536, 36);
    const int rtNormal = sum3(q);
    std::snprintf(buf, sizeof(buf), "RT screen=%d NORMAL=%d", rtScreen, rtNormal);
    report("d2d.canvas.c4a.rtScreen", rtScreen > rtNormal + 40, buf);
    q = px(rgba, w, 496, 86);
    const int rtDarken = sum3(q);
    q = px(rgba, w, 536, 86);
    const int rtDarkNormal = sum3(q);
    std::snprintf(buf, sizeof(buf), "RT darken=%d NORMAL=%d", rtDarken, rtDarkNormal);
    report("d2d.canvas.c4a.rtDarken", rtDarken < rtDarkNormal - 40, buf);
    GN_GrabFrameFree(rgba);
}
