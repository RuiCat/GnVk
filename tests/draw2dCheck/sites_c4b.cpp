// tests/draw2dCheck/sites_c4b.cpp — canvas-c0-c7 C4b 剪裁/合成站点（帧0 行为 / 帧8 独立像素帧）
//
// 职责：断言 C4b 画布剪裁/合成契约（C16/C17/C19/C25）：
//   ① CanvasClipRect 压全局 scissor 栈（嵌套求交）、空集/退化拒绝+守卫计数、Save/Restore 回收；
//   ② 与 UI 直接调 ScissorRectSetup 交错：Save/Restore 不误弹 UI 的层、深度还原；
//   ③ CanvasClipPath 消费 C4a ClipPath2DPushEx（nonzero/evenodd 孔洞）、RT/离屏会话如实降级；
//   ④ CanvasSetGlobalAlpha（NaN/越界钳制）/ CanvasSetBlend（15 值全收、越界→NORMAL+计数）；
//   ⑤ Save/Restore 管 stencil 位平面 + RT 往返清空后按存几何重推（C19）+ scissor 栈还原；
//   ⑥ blend×context 组合（clip×blend / RT×blend / xf×feedback / feedback+clip）与 C25 栈外
//      alphaDirection/alphaColorKey 归属登记站点。
// 帧 1..7 渲染路径零改动，golden 基线帧=帧2 逐字节不变（全帧 sha256 diff=0 由 sites_golden 锁定）。
#include "draw2dCheck.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {

// 圆路径（屏幕/局部坐标一致；PathArc 0..360 自闭合）。
GNg::cPATH2D makeCirclePath(float cx, float cy, float r) {
    GNg::cPATH2D path;
    path.PathArc(cx, cy, r, 0.0f, 360.0f, false);
    return path;
}

// 建 32×32 离屏 RT：底色 + 叠加色按 blend 混合（原始库路径；RT 上下文组合站点用）。
GNg::sIMAGE *buildRt32(GNg::sIMAGE &rt, unsigned int baseColor, unsigned int overlayColor,
                       unsigned short blend) {
    if (!rt.vkImage) rt.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
    rt.BeginRender(0, false, true);
    GNg::ImageDraw(0, 0, 0, 32, 32, baseColor, 0, 1);
    GNg::ImageDraw(0, 0, 0, 32, 32, overlayColor, 0, blend);
    rt.EndRender();
    return &rt;
}

} // namespace

// ── 帧0 行为站点（纯 CPU/剪裁状态断言；不依赖像素）──
void canvasC4bSites() {
    // 0) 离屏画布会话（RT 无 stencil 附件）：ClipPath 如实降级（K1 错误语义）
    static GNg::sIMAGE rt24;
    if (!rt24.vkImage) rt24.CreateEmptyToData(24, 24, 1, GNg::CR_RGBA, 1, false, false);
    {
        GNg::cCANVAS2D off;
        const bool offBegin = off.CanvasBegin(&rt24);
        report("d2d.canvas.c4b.offBegin", offBegin, "离屏画布会话（RT 目标）");
        if (offBegin) {
            GNg::cPATH2D sq; sq.PathRect(2, 2, 20, 20);
            const unsigned int g = GNg::cCANVAS2D::CanvasClipGuardViolations();
            const bool ok = off.CanvasClipPath(sq);
            report("d2d.canvas.c4b.clipPathOffscreen",
                   !ok && GNg::cCANVAS2D::CanvasClipGuardViolations() == g + 1 &&
                       off.CanvasClipLayerCount() == 0,
                   "离屏会话无 stencil：false + 守卫计数 + 无记录");
            report("d2d.canvas.c4b.offEnd", off.CanvasEnd(), "离屏画布 End");
        }
    }

    // 1) 屏幕画布会话
    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin()) {
        report("d2d.canvas.c4b.begin", false, "CanvasBegin 失败");
        return;
    }
    report("d2d.canvas.c4b.begin", true, "屏幕画布会话开始");
    const int base = canvas.CanvasScissorDepth();
    char buf[160];
    std::snprintf(buf, sizeof(buf), "帧0 全局 scissor 基深=%d", base);
    report("d2d.canvas.c4b.baseDepth", base == 0, buf);

    // 2) ClipRect：嵌套求交（压 2 层）+ 空集/退化拒绝 + Save/Restore 回收
    canvas.CanvasSave();
    const bool r1 = canvas.CanvasClipRect(10, 10, 40, 30);
    const bool r2 = canvas.CanvasClipRect(20, 15, 40, 30); // 与上层求交 (20,15)-(50,40)
    std::snprintf(buf, sizeof(buf), "push=%d/%d depth=%d base=%d", (int)r1, (int)r2,
                  canvas.CanvasScissorDepth(), base);
    report("d2d.canvas.c4b.clipRectNested", r1 && r2 && canvas.CanvasScissorDepth() == base + 2, buf);
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasClipGuardViolations();
        const bool empty = canvas.CanvasClipRect(300, 300, 10, 10); // 与当前交集为空
        const bool zero = canvas.CanvasClipRect(0, 0, 0, 10);      // 退化矩形
        const bool neg = canvas.CanvasClipRect(0, 0, -5, 10);      // 负宽
        std::snprintf(buf, sizeof(buf), "empty=%d zero=%d neg=%d guard=%u", (int)empty,
                      (int)zero, (int)neg, GNg::cCANVAS2D::CanvasClipGuardViolations());
        report("d2d.canvas.c4b.clipRectReject",
               !empty && !zero && !neg &&
                   GNg::cCANVAS2D::CanvasClipGuardViolations() == g + 3,
               buf);
    }
    report("d2d.canvas.c4b.clipRectDepthKept", canvas.CanvasScissorDepth() == base + 2,
           "拒绝不改变全局栈深");
    canvas.CanvasRestore();
    std::snprintf(buf, sizeof(buf), "Restore 后深度=%d base=%d", canvas.CanvasScissorDepth(), base);
    report("d2d.canvas.c4b.clipRectRestore", canvas.CanvasScissorDepth() == base, buf);

    // 3) 与 UI 交错：UI push/pop 成对 → Restore 只弹画布自己的层，深度还原
    canvas.CanvasSave();
    canvas.CanvasClipRect(10, 10, 40, 30);
    GNg::ViewCur->ScissorRectSetup(5, 5, 50, 50); // 模拟 UI 直接调用（§5.4e 同栈）
    GNg::ViewCur->ScissorRectRemove();
    canvas.CanvasRestore();
    report("d2d.canvas.c4b.uiInterleave", canvas.CanvasScissorDepth() == base,
           "UI push/pop 配对时 Restore 深度还原");

    // 4) UI 层留在画布层之上：Restore 不误弹 UI 的 push（登记；随后手工清理）
    canvas.CanvasSave();
    canvas.CanvasClipRect(10, 10, 40, 30);
    GNg::ViewCur->ScissorRectSetup(5, 5, 50, 50); // UI 层未弹
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasClipGuardViolations();
        canvas.CanvasRestore();
        std::snprintf(buf, sizeof(buf), "Restore 后深度=%d（期望 base+2=%d）guard=%u",
                      canvas.CanvasScissorDepth(), base + 2,
                      GNg::cCANVAS2D::CanvasClipGuardViolations());
        report("d2d.canvas.c4b.uiNoMisPop",
               canvas.CanvasScissorDepth() == base + 2 &&
                   GNg::cCANVAS2D::CanvasClipGuardViolations() > g,
               buf);
    }
    GNg::ViewCur->ScissorRectRemove(); // 清 UI 层
    GNg::ViewCur->ScissorRectRemove(); // 清画布层（记录已放弃，手工回收保持栈平衡）
    report("d2d.canvas.c4b.uiCleanup", canvas.CanvasScissorDepth() == base,
           "UI 交错站点后栈深回到基深");

    // 5) ClipPath：nonzero/evenodd 推入与层数、非法 rule/空路径拒绝、Save/Restore 弹层
    canvas.CanvasSave();
    GNg::cPATH2D box; box.PathRect(0, 0, 40, 40);
    const bool cp = canvas.CanvasClipPath(box, GNg::eCANVAS_FILL_NONZERO);
    report("d2d.canvas.c4b.clipPathPush",
           cp && canvas.CanvasClipLayerCount() == 1 && GNg::ClipPath2DActive(),
           "nonzero 路径剪裁 push 成功、层数 1");
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasClipGuardViolations();
        const bool badRule = canvas.CanvasClipPath(box, (GNg::eCANVAS_FILL_RULE)2);
        GNg::cPATH2D emptyPath;
        const bool empty = canvas.CanvasClipPath(emptyPath, GNg::eCANVAS_FILL_EVENODD);
        std::snprintf(buf, sizeof(buf), "badRule=%d empty=%d guard=%u", (int)badRule,
                      (int)empty, GNg::cCANVAS2D::CanvasClipGuardViolations());
        report("d2d.canvas.c4b.clipPathReject",
               !badRule && !empty && GNg::cCANVAS2D::CanvasClipGuardViolations() == g + 2 &&
                   canvas.CanvasClipLayerCount() == 1,
               buf);
    }
    GNg::cPATH2D box2; box2.PathRect(10, 10, 20, 20);
    const bool cp2 = canvas.CanvasClipPath(box2, GNg::eCANVAS_FILL_EVENODD);
    report("d2d.canvas.c4b.clipPathLayer2", cp2 && canvas.CanvasClipLayerCount() == 2,
           "第二层 evenodd push、层数 2");
    canvas.CanvasRestore();
    report("d2d.canvas.c4b.clipPathRestore",
           canvas.CanvasClipLayerCount() == 0 && !GNg::ClipPath2DActive(),
           "Restore 弹回 Save 时层数 0");

    // 6) 合成态：globalAlpha 钳制（NaN/越界）+ blend 15 值全收 + 越界钳到 NORMAL
    canvas.CanvasSetGlobalAlpha(std::nanf(""));
    const bool nanAlpha = canvas.CanvasState().aGlobalAlpha == 0.0f;
    canvas.CanvasSetGlobalAlpha(2.5f);
    const bool hiAlpha = canvas.CanvasState().aGlobalAlpha == 1.0f;
    canvas.CanvasSetGlobalAlpha(-0.5f);
    const bool loAlpha = canvas.CanvasState().aGlobalAlpha == 0.0f;
    canvas.CanvasSetGlobalAlpha(1.0f);
    report("d2d.canvas.c4b.alphaClamp", nanAlpha && hiAlpha && loAlpha,
           "NaN→0、>1→1、<0→0");
    bool allBlend = true;
    for (int i = 0; i <= 14; ++i) {
        canvas.CanvasSetBlend((GNg::eBLEND_MODE)i);
        allBlend = allBlend && canvas.CanvasState().aBlend == (unsigned short)i;
    }
    report("d2d.canvas.c4b.blend15", allBlend, "15 个 eBLEND 值逐值收下");
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasClipGuardViolations();
        canvas.CanvasSetBlend((GNg::eBLEND_MODE)15);
        const bool hi = canvas.CanvasState().aBlend == (unsigned short)GNg::eBLEND_NORMAL;
        canvas.CanvasSetBlend((GNg::eBLEND_MODE)-1);
        const bool lo = canvas.CanvasState().aBlend == (unsigned short)GNg::eBLEND_NORMAL;
        std::snprintf(buf, sizeof(buf), "15→%d -1→%d guard+%u", (int)hi, (int)lo,
                      GNg::cCANVAS2D::CanvasClipGuardViolations() - g);
        report("d2d.canvas.c4b.blendClamp",
               hi && lo && GNg::cCANVAS2D::CanvasClipGuardViolations() == g + 2, buf);
    }
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);

    // 7) RT 往返清 stencil：Save 快照/几何重推行为（像素断言在帧8 的 P6）
    {
        canvas.CanvasSave(); // save0：层 0
        GNg::cPATH2D a = makeCirclePath(60, 60, 20);
        const bool pa = canvas.CanvasClipPath(a, GNg::eCANVAS_FILL_NONZERO); // 层 1
        canvas.CanvasSave(); // save1：快照层 1
        static GNg::sIMAGE rt16;
        if (!rt16.vkImage) rt16.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
        rt16.BeginRender(0, false, true); // 模拟引擎 RT 往返：EndRTRenderPass 清 stencil
        GNg::ImageDraw(0, 0, 0, 16, 16, 0xFF404040u, 0, 1);
        rt16.EndRender();
        const bool lost = !GNg::ClipPath2DActive();
        canvas.CanvasRestore(); // 目标层 1：按存几何重推 A，不弹
        report("d2d.canvas.c4b.rtStencilRepush",
               pa && lost && GNg::ClipPath2DActive() && canvas.CanvasClipLayerCount() == 1,
               "RT 清 stencil 后 Restore 按存几何重推画布层");
        canvas.CanvasRestore(); // 目标层 0：弹 A
        report("d2d.canvas.c4b.rtStencilClean",
               canvas.CanvasClipLayerCount() == 0 && !GNg::ClipPath2DActive(),
               "重推层随 Save/Restore 回收");
    }

    canvas.CanvasEnd();
    report("d2d.canvas.c4b.end", !canvas.CanvasActive(), "屏幕画布会话结束");
}

// ── 帧8 独立像素帧：绘制 ──
void canvasC4bPixelSites() {
    // P14 预绘：RT×blend（screen 生效 / feedback 在 RT 退 NORMAL 登记对照；C16 组合站点）。
    // 原始库路径建 RT（c4a 同口径）；画布离屏会话的 CanvasFillRect 会把目标当纹理采样
    // （c1 既有行为，c4b 不改——避免在 RT 会话里用画布纯色绘制）。
    static GNg::sIMAGE rtScreen, rtNormal, rtFeedback, rtFeedbackNormal;
    buildRt32(rtScreen, 0xFF808080u, 0xFF808080u, 9);            // screen
    buildRt32(rtNormal, 0xFF808080u, 0xFF808080u, 1);            // NORMAL 对照
    buildRt32(rtFeedback, 0xFF404040u, 0xFFC0C0C0u, 3);          // soft-light（RT 退 NORMAL）
    buildRt32(rtFeedbackNormal, 0xFF404040u, 0xFFC0C0C0u, 1);    // 同参 NORMAL 对照
    GNg::ImageDraw(&rtScreen, 20, 1090, 32, 32, 0xFFFFFFFFu, 0, 1);
    GNg::ImageDraw(&rtNormal, 56, 1090, 32, 32, 0xFFFFFFFFu, 0, 1);
    GNg::ImageDraw(&rtFeedback, 100, 1090, 32, 32, 0xFFFFFFFFu, 0, 1);
    GNg::ImageDraw(&rtFeedbackNormal, 136, 1090, 32, 32, 0xFFFFFFFFu, 0, 1);

    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin()) { report("d2d.canvas.c4b.pxBegin", false, "帧8 CanvasBegin 失败"); return; }
    const unsigned int dark = 0xFF202020u;
    const unsigned int base = 0xFF404040u;
    const unsigned int mid = 0xFF606060u;
    const unsigned int bright = 0xFFE0E0E0u;

    // P1：ClipRect 内外（左半裁剪，右半不画）
    GNg::ImageDraw(0, 380, 1130, 140, 60, dark, 0, 1);
    canvas.CanvasSave();
    canvas.CanvasClipRect(380, 1130, 70, 60);
    canvas.CanvasFillRect(380, 1130, 140, 60, bright);
    canvas.CanvasRestore();

    // P2：嵌套求交（x∈[420,480]）
    GNg::ImageDraw(0, 380, 1200, 140, 60, dark, 0, 1);
    canvas.CanvasSave();
    canvas.CanvasClipRect(380, 1200, 100, 60);
    canvas.CanvasClipRect(420, 1200, 100, 60);
    canvas.CanvasFillRect(380, 1200, 140, 60, bright);
    canvas.CanvasRestore();

    // P3：globalAlpha 叠加（0.5 亮灰盖暗灰）
    GNg::ImageDraw(0, 540, 1130, 80, 60, base, 0, 1);
    canvas.CanvasSetGlobalAlpha(0.5f);
    canvas.CanvasFillRect(540, 1130, 80, 60, bright);
    canvas.CanvasSetGlobalAlpha(1.0f);

    // P4：ClipPath 圆内/外（nonzero）
    GNg::ImageDraw(0, 380, 1270, 140, 70, dark, 0, 1);
    canvas.CanvasSave();
    canvas.CanvasClipPath(makeCirclePath(450, 1305, 25), GNg::eCANVAS_FILL_NONZERO);
    canvas.CanvasFillRect(380, 1270, 140, 70, bright);
    canvas.CanvasRestore();

    // P5：ClipPath evenodd 孔洞（外方 - 内方）
    GNg::ImageDraw(0, 20, 1340, 200, 50, dark, 0, 1);
    canvas.CanvasSave();
    {
        GNg::cPATH2D holes;
        holes.PathRect(20, 1340, 200, 50);
        holes.PathRect(90, 1355, 60, 20);
        canvas.CanvasClipPath(holes, GNg::eCANVAS_FILL_EVENODD);
    }
    canvas.CanvasFillRect(20, 1340, 200, 50, bright);
    canvas.CanvasRestore();

    // P6：跨 RT Save/Restore 重推 stencil（A 在 Save 前、B 在 Save 后；RT 清空后 Restore
    //     应恢复 A）：左圆可见、右圆（B）不可见、圆间隙暗
    GNg::ImageDraw(0, 240, 1340, 180, 50, dark, 0, 1);
    canvas.CanvasSave();                                       // save0（层 0）
    canvas.CanvasClipPath(makeCirclePath(270, 1365, 20));      // A 层（层 1）
    canvas.CanvasSave();                                       // save1（层 1）
    canvas.CanvasClipPath(makeCirclePath(380, 1365, 20));      // B 层（层 2）
    {
        static GNg::sIMAGE rtRt;
        if (!rtRt.vkImage) rtRt.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
        rtRt.BeginRender(0, false, true); // RT 往返 → ClipPath2DReset 清 stencil
        GNg::ImageDraw(0, 0, 0, 16, 16, 0xFF303030u, 0, 1);
        rtRt.EndRender();
    }
    canvas.CanvasRestore();                                    // 重推 A、弹 B
    canvas.CanvasFillRect(240, 1340, 180, 50, bright);
    canvas.CanvasRestore();                                    // 弹 A

    // P7：跨 RT scissor 栈还原（save0 内左半、save1 内上半；RT 复位后端 scissor 后
    //     Restore 应恢复为左半 → 左下半可见、右半不可见）
    GNg::ImageDraw(0, 440, 1340, 180, 50, dark, 0, 1);
    canvas.CanvasSave();                                       // save0
    canvas.CanvasClipRect(440, 1340, 90, 50);
    canvas.CanvasSave();                                       // save1
    canvas.CanvasClipRect(440, 1340, 180, 25);
    {
        static GNg::sIMAGE rtRt2;
        if (!rtRt2.vkImage) rtRt2.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
        rtRt2.BeginRender(0, false, true);
        GNg::ImageDraw(0, 0, 0, 16, 16, 0xFF303030u, 0, 1);
        rtRt2.EndRender();
    }
    canvas.CanvasRestore();                                    // 弹上半、强制回填左半
    canvas.CanvasFillRect(440, 1340, 180, 50, bright);
    canvas.CanvasRestore();                                    // 弹左半

    // P8：clip×blend（左半 clip + BRIGHT 加法；右半保持基底）
    GNg::ImageDraw(0, 20, 1130, 140, 60, base, 0, 1);
    canvas.CanvasSave();
    canvas.CanvasClipRect(20, 1130, 70, 60);
    canvas.CanvasSetBlend(GNg::eBLEND_BRIGHT);
    canvas.CanvasFillRect(20, 1130, 140, 60, bright);
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);
    canvas.CanvasRestore();

    // P9：xf×feedback（soft-light 反馈混合 + 平移 60 → 混合结果右移）
    GNg::ImageDraw(0, 180, 1130, 120, 60, mid, 0, 1);
    canvas.CanvasSetBlend(GNg::eBLEND_SOFT_LIGHT);
    {
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 60.0f, 0.0f);
        canvas.CanvasSetTransform(&mv);
    }
    canvas.CanvasFillRect(180, 1130, 60, 60, bright);
    canvas.CanvasSetTransform(nullptr);
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);

    // P10：feedback+clip stencil（圆内 soft-light 混合、圆外保持基底）
    GNg::ImageDraw(0, 320, 1200, 60, 60, mid, 0, 1);
    canvas.CanvasSave();
    canvas.CanvasClipPath(makeCirclePath(350, 1230, 20));
    canvas.CanvasSetBlend(GNg::eBLEND_SOFT_LIGHT);
    canvas.CanvasFillRect(320, 1200, 60, 60, bright);
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);
    canvas.CanvasRestore();

    // P11：ClipPath nonzero 孔洞（外方 + 反向内方）
    GNg::ImageDraw(0, 540, 1270, 80, 70, dark, 0, 1);
    canvas.CanvasSave();
    {
        GNg::cPATH2D nzHole;
        nzHole.PathRect(540, 1270, 80, 70);
        nzHole.PathMoveTo(560, 1285);
        nzHole.PathLineTo(560, 1300);
        nzHole.PathLineTo(600, 1300);
        nzHole.PathLineTo(600, 1285);
        nzHole.PathClose();
        canvas.CanvasClipPath(nzHole, GNg::eCANVAS_FILL_NONZERO);
    }
    canvas.CanvasFillRect(540, 1270, 80, 70, bright);
    canvas.CanvasRestore();

    // P12：C25 栈外 alphaDirection（1=左透明）作用于画布纯色绘制
    GNg::ImageDraw(0, 20, 1200, 140, 55, dark, 0, 1);
    GNg::Draw2DAlphaDirectionSet(1);
    canvas.CanvasFillRect(20, 1200, 140, 55, bright);
    GNg::Draw2DAlphaDirectionSet(0);

    // P13：C25 alphaColorKey（无读取方）不影响画布纯色绘制：两块同色结果一致
    canvas.CanvasFillRect(305, 1130, 55, 25, 0xFFE0A020u);
    GNg::SetAlphaColorKey(0xFF00FF00u);
    canvas.CanvasFillRect(305, 1160, 55, 25, 0xFFE0A020u);
    GNg::SetAlphaColorKey(0u);

    canvas.CanvasEnd();
}

// ── 帧8 独立像素帧：grab 断言 ──
void canvasC4bPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c4b.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[192];
    // P1：ClipRect 内外
    const int p1in = sum3(px(rgba, w, 400, 1160));
    const int p1out = sum3(px(rgba, w, 500, 1160));
    std::snprintf(buf, sizeof(buf), "clipRect 内=%d 外=%d", p1in, p1out);
    report("d2d.canvas.c4b.px.clipRect", p1in > 600 && p1out < 400, buf);
    // P2：嵌套求交
    const int p2in = sum3(px(rgba, w, 450, 1230));
    const int p2left = sum3(px(rgba, w, 400, 1230));
    const int p2right = sum3(px(rgba, w, 500, 1230));
    std::snprintf(buf, sizeof(buf), "嵌套 内=%d 左外=%d 右外=%d", p2in, p2left, p2right);
    report("d2d.canvas.c4b.px.clipNested", p2in > 600 && p2left < 400 && p2right < 400, buf);
    // P3：alpha 叠加介于基底与满色之间
    const int p3baseSum = 3 * 137; // 0x40 写入 sRGB 目标后的编码值（约）
    const int p3 = sum3(px(rgba, w, 580, 1160));
    std::snprintf(buf, sizeof(buf), "alpha 叠加=%d 基底约=%d", p3, p3baseSum);
    report("d2d.canvas.c4b.px.alpha", p3 > p3baseSum + 60 && p3 < 3 * 240 - 60, buf);
    // P4：ClipPath 圆内/外
    const int p4in = sum3(px(rgba, w, 450, 1305));
    const int p4out = sum3(px(rgba, w, 390, 1278));
    std::snprintf(buf, sizeof(buf), "clipPath 圆内=%d 圆外=%d", p4in, p4out);
    report("d2d.canvas.c4b.px.clipPath", p4in > 600 && p4out < 400, buf);
    // P5：evenodd 孔洞（环亮/孔暗）
    const int p5ring = sum3(px(rgba, w, 40, 1365));
    const int p5hole = sum3(px(rgba, w, 120, 1365));
    std::snprintf(buf, sizeof(buf), "evenodd 环=%d 孔=%d", p5ring, p5hole);
    report("d2d.canvas.c4b.px.evenoddHoles", p5ring > 600 && p5hole < 400, buf);
    // P6：跨 RT 重推 stencil（A 可见 / B 不可见 / 间隙不可见）
    const int p6a = sum3(px(rgba, w, 270, 1365));
    const int p6b = sum3(px(rgba, w, 380, 1365));
    const int p6gap = sum3(px(rgba, w, 320, 1365));
    std::snprintf(buf, sizeof(buf), "RT 重推 A=%d B=%d 间隙=%d", p6a, p6b, p6gap);
    report("d2d.canvas.c4b.px.rtStencil", p6a > 600 && p6b < 400 && p6gap < 400, buf);
    // P7：跨 RT scissor 还原（左半包括下半可见、右半不可见）
    const int p7lb = sum3(px(rgba, w, 460, 1375));
    const int p7lt = sum3(px(rgba, w, 460, 1350));
    const int p7r = sum3(px(rgba, w, 560, 1375));
    std::snprintf(buf, sizeof(buf), "RT scissor 左下=%d 左上=%d 右=%d", p7lb, p7lt, p7r);
    report("d2d.canvas.c4b.px.rtScissor", p7lb > 600 && p7lt > 600 && p7r < 400, buf);
    // P8：clip×blend（左半提亮、右半基底）
    const int p8in = sum3(px(rgba, w, 40, 1160));
    const int p8out = sum3(px(rgba, w, 120, 1160));
    std::snprintf(buf, sizeof(buf), "clip×blend 左=%d 右=%d", p8in, p8out);
    report("d2d.canvas.c4b.px.clipBlend", p8in > p8out + 100, buf);
    // P9：xf×feedback（平移后区域混合、原位仍是基底）
    const int p9base = sum3(px(rgba, w, 200, 1160));
    const int p9moved = sum3(px(rgba, w, 270, 1160));
    std::snprintf(buf, sizeof(buf), "xf×feedback 移位=%d 原位=%d", p9moved, p9base);
    report("d2d.canvas.c4b.px.xfFeedback", p9moved > p9base + 30, buf);
    // P10：feedback+clip stencil（圆内混合、圆外基底）
    const int p10in = sum3(px(rgba, w, 350, 1230));
    const int p10out = sum3(px(rgba, w, 325, 1205));
    std::snprintf(buf, sizeof(buf), "feedback+clip 内=%d 外=%d", p10in, p10out);
    report("d2d.canvas.c4b.px.feedbackClip", p10in > p10out + 30, buf);
    // P11：nonzero 孔洞（环亮/孔暗）
    const int p11ring = sum3(px(rgba, w, 550, 1275));
    const int p11hole = sum3(px(rgba, w, 580, 1292));
    std::snprintf(buf, sizeof(buf), "nonzero 环=%d 孔=%d", p11ring, p11hole);
    report("d2d.canvas.c4b.px.nonzeroHole", p11ring > 600 && p11hole < 400, buf);
    // P12：alphaDirection 方向性 alpha（左透明→基底、右不透明→亮）
    const int p12left = sum3(px(rgba, w, 24, 1227));
    const int p12right = sum3(px(rgba, w, 152, 1227));
    std::snprintf(buf, sizeof(buf), "alphaDirection 左=%d 右=%d", p12left, p12right);
    report("d2d.canvas.c4b.px.alphaDirection", p12right > p12left + 200, buf);
    // P13：alphaColorKey 无读取方（两同色块一致）
    const int p13a = sum3(px(rgba, w, 320, 1140));
    const int p13b = sum3(px(rgba, w, 320, 1170));
    std::snprintf(buf, sizeof(buf), "alphaColorKey 对照=%d 设键后=%d", p13a, p13b);
    report("d2d.canvas.c4b.px.alphaColorKey", std::abs(p13a - p13b) <= 6 && p13a > 300, buf);
    // P14：RT×blend（screen 提亮 vs NORMAL）+ feedback 在 RT 退 NORMAL（c4a 登记对照相等）
    const int p14screen = sum3(px(rgba, w, 30, 1106));
    const int p14normal = sum3(px(rgba, w, 66, 1106));
    std::snprintf(buf, sizeof(buf), "RT screen=%d NORMAL=%d", p14screen, p14normal);
    report("d2d.canvas.c4b.px.rtBlend", p14screen > p14normal + 60, buf);
    const int p14fb = sum3(px(rgba, w, 110, 1106));
    const int p14fbNormal = sum3(px(rgba, w, 146, 1106));
    std::snprintf(buf, sizeof(buf), "RT feedback=%d 同参 NORMAL=%d", p14fb, p14fbNormal);
    report("d2d.canvas.c4b.px.rtFeedbackDegrade", std::abs(p14fb - p14fbNormal) <= 6, buf);
    GN_GrabFrameFree(rgba);
}
