// tests/draw2dCheck/sites_c6.cpp — canvas-c0-c7 C6 离屏↔cLAYER2D 站点（帧0 行为 / 帧10 独立像素帧）
//
// 职责：断言 C6 契约（K1/C19/C27/C28）：
//   ① 离屏画布=层绘制面：CanvasBeginLayer 走层 Begin（同一套 RT 机制），画布画入层 RT、
//      层 Draw/DrawComposite 合成回主帧；两层合成/层序交换/隐藏层/不污染主帧。
//   ② 累积路径：会话内多笔累积（重开 Begin 前内容保留）；重开 Begin=CLEAR 全量重绘。
//      C28 选择「每帧全量重绘」（cLAYER2D::Begin 恒 CLEAR，GN_2Dlayer.cpp:18）；不实现
//      isnew=false LOAD 增量（cLAYER2D 无该入口）；MSAA+LOAD 库层退化 CLEAR 已登记。
//   ③ 静态层跨帧保留=不重开 Begin；静态状态（可见性/层序/不透明度/位置）每帧归一化——
//      帧0 故意留残留，帧10 先断言残留存在、再归一化、再合成取证（跨帧残留污染下一帧）。
//   ④ MSAA 辅助图同帧多尺寸闩锁（C27，vkRenderTarget.cpp:102-104 销毁时机）：同尺寸放行、
//      变更拒绝（守卫计数）、CanvasLayerFrameReset 解锁、msaa=3 钳到单采样不占闩锁。
//   ⑤ 跨 RT Save/Restore：层 Begin/End 作为 RT 往返清 stencil、复位后端 scissor；画布屏幕
//      会话的 Save/Restore 按 c4b 账本重推 stencil 层并回填 scissor（C19，复用）。
// 帧 1..9 渲染路径零改动；golden 基线帧=帧2 逐字节不变（sites_golden.cpp 锁定）。
//
// 资源生命周期纪律：凡 Begin 过的 cLAYER2D 目标都必须是进程级静态对象——本帧录制的命令
// 引用其图像，函数返回时销毁会在帧提交执行时构成 UAF（lavapipe 段错误实测）。
#include "draw2dCheck.h"
#include "GN_2Dlayer.h"

#include <cstdio>

namespace {

// 站点用色（与 golden 行15/16 同口径，sRGB 编码后红 241/绿 241/蓝 241）。
const unsigned int C6_RED = 0xFFE03030u;
const unsigned int C6_GREEN = 0xFF30E030u;
const unsigned int C6_BLUE = 0xFF3030E0u;
const unsigned int C6_DARK = 0xFF202020u;
const unsigned int C6_BRIGHT = 0xFFE0E0E0u;

// 全部层目标为进程级静态（见文件头生命周期纪律）：帧0 行为站点用。
GNg::cLAYER2D sBasicLayer;
GNg::cLAYER2D sRawLayer;
GNg::cLAYER2D sRtNestedOther;
GNg::cLAYER2D sMsaaA;
GNg::cLAYER2D sMsaaB;
GNg::cLAYER2D sMsaaC;
GNg::cLAYER2D sMsaaClamp;
// 帧0 建、帧10 用的跨帧静态层（内容保留=不重开 Begin；静态状态留残留供归一化站点取证）。
GNg::cLAYER2D_STACK sStaticStack;
GNg::cLAYER2D sStaticLayer;
GNg::cLAYER2D sStaticDummy; // 未绘制（Ready()==false → Draw no-op），仅占层序制造残留
bool sStaticReady = false;
// 累积路径两层（帧0 绘制，帧10 合成断言）：sAccumLayer=会话内两笔累积；
// sReloadLayer=第二会话重开 Begin（CLEAR）后只剩最后一笔 → 全量重绘语义。
GNg::cLAYER2D sAccumLayer;
bool sAccumReady = false;
GNg::cLAYER2D sReloadLayer;
bool sReloadReady = false;
// 帧10 动态层/泄漏层/MSAA 层/RT 往返层（静态：命令引用其图像，须活到进程结束）。
GNg::cLAYER2D sDynA;
GNg::cLAYER2D sDynB;
GNg::cLAYER2D_STACK sDynStack;
GNg::cLAYER2D sLeakLayer;
GNg::cLAYER2D sMsaa4Layer;
GNg::cLAYER2D sMsaa1Layer;
GNg::cLAYER2D sTripLayer;

// 开一个层会话：BeginLayer → 整幅填 color → End；返回是否成功（null/非法尺寸/守卫拒绝=false）。
bool fillLayerSession(GNg::cLAYER2D &layer, int w, int h, int msaa, unsigned int color) {
    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBeginLayer(&layer, w, h, msaa)) return false;
    canvas.CanvasSetFillColor(color);
    canvas.CanvasFillRect(0, 0, w, h, color);
    canvas.CanvasEnd();
    return true;
}

// 层 RT 往返（非画布入口）：模拟引擎/图层 Begin→End 清 stencil 并把后端 scissor 复位全屏。
void layerRtTrip(GNg::cLAYER2D &layer) {
    if (!layer.Begin(16, 16, 1)) return;
    GNg::ImageDraw(0, 0, 0, 16, 16, C6_DARK, 0, 1);
    layer.End();
}

} // namespace

// ── 帧0 行为站点（不依赖像素）──────────────────────────────────────────────
void canvasLayerSites() {
    GNg::cCANVAS2D::CanvasLayerFrameReset(); // 帧边界归一化：解锁 MSAA 尺寸闩锁
    char buf[224];

    // 1) 入口守卫：空层 / 非法宽高 → false + 计数，且不创建层目标
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasLayerGuardViolations();
        GNg::cLAYER2D bad;
        GNg::cCANVAS2D probe;
        const bool nullLayer = probe.CanvasBeginLayer(nullptr, 16, 16, 1);
        const bool zeroW = probe.CanvasBeginLayer(&bad, 0, 16, 1);
        const bool zeroH = probe.CanvasBeginLayer(&bad, 16, 0, 1);
        const unsigned int d = GNg::cCANVAS2D::CanvasLayerGuardViolations() - g;
        std::snprintf(buf, sizeof(buf), "null=%d w0=%d h0=%d guard+%u", (int)nullLayer,
                      (int)zeroW, (int)zeroH, d);
        report("d2d.canvas.c6.beginGuards", !nullLayer && !zeroW && !zeroH && d == 3, buf);
        report("d2d.canvas.c6.layerInvalid", !bad.Ready(), "非法入口不创建层目标");
    }
    // 1b) 跨画布屏幕会话嵌套拒绝（C18，修 c6 升级①：CanvasAnySessionActive 查询暴露 sActiveCanvas）
    {
        GNg::cCANVAS2D screenA;
        GNg::cCANVAS2D layerB;
        GNg::cLAYER2D lb;
        const bool aBegan = screenA.CanvasBegin(nullptr);
        const unsigned int g = GNg::cCANVAS2D::CanvasLayerGuardViolations();
        const bool bRejected = !layerB.CanvasBeginLayer(&lb, 16, 16, 1);
        const unsigned int d = GNg::cCANVAS2D::CanvasLayerGuardViolations() - g;
        screenA.CanvasEnd();
        std::snprintf(buf, sizeof(buf), "A屏幕=%d B层拒绝=%d guard+%u", (int)aBegan, (int)bRejected, d);
        report("d2d.canvas.c6.screenSessionNested", aBegan && bRejected && d == 1, buf);
    }
    // 2) 合法层会话：目标/层访问器、嵌套 Begin 拒绝、End 还原主 pass
    {
        GNg::cCANVAS2D canvas;
        const bool begun = canvas.CanvasBeginLayer(&sBasicLayer, 24, 24, 1);
        const bool targetOk = begun && canvas.CanvasTarget() == &sBasicLayer.aTarget;
        const bool layerOk = begun && canvas.CanvasLayer() == &sBasicLayer;
        const bool nested = !canvas.CanvasBegin(nullptr);
        const bool ended = canvas.CanvasEnd();
        const bool restored = ended && GNg::sIMAGE::RenderTargetGet() == nullptr &&
                              canvas.CanvasTarget() == nullptr && canvas.CanvasLayer() == nullptr;
        std::snprintf(buf, sizeof(buf), "begin=%d target=%d layer=%d nested=%d end=%d",
                      (int)begun, (int)targetOk, (int)layerOk, (int)nested, (int)ended);
        report("d2d.canvas.c6.beginLayer", begun && targetOk && layerOk && nested && ended, buf);
        report("d2d.canvas.c6.endRestore", restored && sBasicLayer.Ready(),
               "End 还原主 pass（activeRT 空/目标空/层访问器空），层目标保留");
    }
    // 3) 引擎已在层 RT 趟：画布层入口拒绝（activeRT 非空）
    {
        const bool raw = sRawLayer.Begin(16, 16, 1);
        const unsigned int g = GNg::cCANVAS2D::CanvasLayerGuardViolations();
        GNg::cCANVAS2D canvas;
        const bool rejected = !canvas.CanvasBeginLayer(&sRtNestedOther, 16, 16, 1);
        const unsigned int d = GNg::cCANVAS2D::CanvasLayerGuardViolations() - g;
        sRawLayer.End();
        std::snprintf(buf, sizeof(buf), "raw=%d rejected=%d guard+%u", (int)raw, (int)rejected, d);
        report("d2d.canvas.c6.rtNested", raw && rejected && d == 1, buf);
    }
    // 4) MSAA 辅助图同帧多尺寸闩锁（C27）：同尺寸放行；变更拒绝；重置解锁；msaa=3 钳 1
    {
        GNg::cCANVAS2D::CanvasLayerFrameReset();
        const bool first = fillLayerSession(sMsaaA, 64, 64, 4, C6_GREEN);
        const bool secondSame = first && fillLayerSession(sMsaaB, 64, 64, 4, C6_BLUE);
        const bool locked = GNg::cCANVAS2D::CanvasLayerMsaaLockedSamples() == 4;
        const unsigned int g = GNg::cCANVAS2D::CanvasLayerGuardViolations();
        const bool diffRejected = !fillLayerSession(sMsaaC, 48, 48, 4, C6_RED);
        const unsigned int d = GNg::cCANVAS2D::CanvasLayerGuardViolations() - g;
        const bool stillLocked = GNg::cCANVAS2D::CanvasLayerMsaaLockedSamples() == 4;
        std::snprintf(buf, sizeof(buf), "first=%d same=%d diffRejected=%d guard+%u lock=%d",
                      (int)first, (int)secondSame, (int)diffRejected, d,
                      GNg::cCANVAS2D::CanvasLayerMsaaLockedSamples());
        report("d2d.canvas.c6.msaaSameSize", first && secondSame && locked, buf);
        report("d2d.canvas.c6.msaaSizeGuard", diffRejected && d == 1 && stillLocked,
               "同帧 64×64→48×48 变更被闩锁拒绝（避免 vkRenderTarget.cpp:102-104 提前销毁）");
        GNg::cCANVAS2D::CanvasLayerFrameReset();
        const bool unlocked = GNg::cCANVAS2D::CanvasLayerMsaaLockedSamples() == 0;
        const bool relock = unlocked && fillLayerSession(sMsaaB, 64, 64, 4, C6_BLUE);
        report("d2d.canvas.c6.msaaReset", unlocked && relock,
               "帧边界 CanvasLayerFrameReset 清闩锁后同尺寸可再开");
        GNg::cCANVAS2D::CanvasLayerFrameReset();
        const bool clamped = fillLayerSession(sMsaaClamp, 48, 48, 3, C6_GREEN) &&
                             GNg::cCANVAS2D::CanvasLayerMsaaLockedSamples() == 0;
        report("d2d.canvas.c6.msaaClamp", clamped, "msaa=3 经库/后端钳为单采样，不占闩锁");
    }
    // 5) 静态层：帧0 画一次（跨帧保留），并故意留下可见性/层序/不透明度残留
    if (!sStaticReady) {
        sStaticReady = fillLayerSession(sStaticLayer, 24, 24, 1, C6_GREEN);
        sStaticStack.Add(&sStaticLayer);
        sStaticStack.Add(&sStaticDummy);
        sStaticStack.MoveOrder(1, 0);   // 残留层序 [dummy, static]（非规范序）
        sStaticLayer.aVisible = false;  // 残留：隐藏（帧10 不归一化就不参与合成）
        sStaticLayer.aOpacity = 0.25f;  // 残留：半透明（归一化须复位 1.0）
    }
    std::snprintf(buf, sizeof(buf), "ready=%d visible=%d order0=%d", (int)sStaticLayer.Ready(),
                  (int)sStaticLayer.aVisible, (int)(sStaticStack.At(0) == &sStaticLayer));
    report("d2d.canvas.c6.staticSetup",
           sStaticLayer.Ready() && !sStaticLayer.aVisible && sStaticStack.At(0) != &sStaticLayer,
           buf);
    // 6) 累积路径：会话内两笔累积 / 重开 Begin（CLEAR）后只剩最后一笔（帧10 断言像素）
    {
        GNg::cCANVAS2D canvas;
        bool ok = canvas.CanvasBeginLayer(&sAccumLayer, 24, 24, 1);
        if (ok) {
            canvas.CanvasSetFillColor(C6_RED);
            canvas.CanvasFillRect(0, 0, 24, 24, C6_RED);
            canvas.CanvasSetFillColor(C6_GREEN);
            canvas.CanvasFillRect(0, 0, 12, 24, C6_GREEN);
            canvas.CanvasEnd();
        }
        sAccumReady = ok;
        bool r1 = canvas.CanvasBeginLayer(&sReloadLayer, 24, 24, 1);
        if (r1) {
            canvas.CanvasSetFillColor(C6_RED);
            canvas.CanvasFillRect(0, 0, 24, 24, C6_RED);
            canvas.CanvasEnd();
        }
        bool r2 = r1 && canvas.CanvasBeginLayer(&sReloadLayer, 24, 24, 1); // 重开=CLEAR
        if (r2) {
            canvas.CanvasSetFillColor(C6_GREEN);
            canvas.CanvasFillRect(0, 0, 8, 8, C6_GREEN);
            canvas.CanvasEnd();
        }
        sReloadReady = r2;
        std::snprintf(buf, sizeof(buf), "accum=%d reload=%d activeRT=%d", (int)sAccumReady,
                      (int)sReloadReady, (int)(GNg::sIMAGE::RenderTargetGet() != nullptr));
        report("d2d.canvas.c6.accumSetup", sAccumReady && sReloadReady &&
               GNg::sIMAGE::RenderTargetGet() == nullptr, buf);
    }
}

// ── 帧10 独立像素帧：绘制（动态层每帧重开 Begin 全量重绘，静态层用帧0 内容）──
void canvasLayerPixelSites() {
    GNg::cCANVAS2D::CanvasLayerFrameReset();
    char buf[224];

    // ① 两层合成/层序交换/隐藏层：动态层每帧 Begin 全量重绘（C28 选择）
    fillLayerSession(sDynA, 40, 40, 1, C6_RED);
    fillLayerSession(sDynB, 40, 40, 1, C6_GREEN);
    if (sDynStack.Count() == 0) {
        sDynStack.Add(&sDynA);
        sDynStack.Add(&sDynB);
    }
    sDynA.aVisible = true;
    sDynA.aOpacity = 1.0f;
    sDynB.aVisible = true;
    sDynB.aOpacity = 0.5f; // 绿 0.5 叠红 → 混合
    // 层序每帧归一化 [A,B]（不依赖上一帧残留）
    if (sDynStack.Count() == 2 && sDynStack.At(0) == &sDynB) sDynStack.MoveOrder(0, 1);
    sDynA.aX = 400; sDynA.aY = 1200;
    sDynB.aX = 400; sDynB.aY = 1200;
    sDynStack.DrawComposite();
    sDynStack.MoveOrder(1, 0); // [B(0.5 绿), A(红)] → 不透明红在上
    sDynA.aX = 460; sDynB.aX = 460;
    sDynStack.DrawComposite();
    sDynStack.MoveOrder(1, 0); // 恢复 [A,B]
    sDynB.aVisible = false;    // 隐藏层不参与合成
    sDynA.aX = 520; sDynB.aX = 520;
    sDynStack.DrawComposite();

    // ① 不污染主帧：画满一层但不合成；图层 RT 内容不得落到主帧（若泄漏会覆盖 0..31 区）
    fillLayerSession(sLeakLayer, 32, 32, 1, C6_BLUE);

    // ② 累积路径：sAccumLayer 会话内两笔累积 / sReloadLayer 重开 Begin 后仅剩最后一笔
    if (sAccumReady) {
        sAccumLayer.aVisible = true;
        sAccumLayer.aOpacity = 1.0f;
        sAccumLayer.aX = 400; sAccumLayer.aY = 1300;
        sAccumLayer.Draw();
    }
    if (sReloadReady) {
        sReloadLayer.aVisible = true;
        sReloadLayer.aOpacity = 1.0f;
        sReloadLayer.aX = 440; sReloadLayer.aY = 1300;
        sReloadLayer.Draw();
    }

    // ④ 静态层跨帧残留取证 + 每帧归一化后合成
    {
        const bool residue = !sStaticLayer.aVisible && sStaticLayer.aOpacity == 0.25f &&
                             sStaticStack.At(1) == &sStaticLayer;
        std::snprintf(buf, sizeof(buf), "visible=%d opacity=%.2f order0=%d",
                      (int)sStaticLayer.aVisible, (double)sStaticLayer.aOpacity,
                      (int)(sStaticStack.At(0) == &sStaticLayer));
        report("d2d.canvas.c6.staticResidue", residue,
               "帧0 留下的可见性/不透明度/层序残留仍在（不归一化会污染本帧）");
        sStaticLayer.aVisible = true;
        sStaticLayer.aOpacity = 1.0f;
        sStaticLayer.aX = 480; sStaticLayer.aY = 1300;
        if (sStaticStack.Count() == 2 && sStaticStack.At(1) == &sStaticLayer)
            sStaticStack.MoveOrder(1, 0); // 层序归一化 [static, dummy]
        const bool normalized = sStaticLayer.aVisible && sStaticLayer.aOpacity == 1.0f &&
                                sStaticStack.At(0) == &sStaticLayer;
        sStaticStack.DrawComposite();
        report("d2d.canvas.c6.staticNorm", normalized,
               "静态状态每帧显式重置（可见/不透明/层序）后才合成");
    }

    // ⑤ MSAA 层：4x 边缘部分覆盖 / 1x 硬边（同 golden 行15 三角形口径）
    {
        GNg::cPATH2D tri;
        tri.PathMoveTo(0.0f, 0.0f);
        tri.PathLineTo(64.0f, 0.0f);
        tri.PathLineTo(0.0f, 64.0f);
        tri.PathClose();
        GNg::cCANVAS2D canvas;
        if (canvas.CanvasBeginLayer(&sMsaa4Layer, 64, 64, 4)) {
            canvas.CanvasSetFillColor(C6_GREEN);
            canvas.CanvasFill(tri);
            canvas.CanvasEnd();
            sMsaa4Layer.aX = 400; sMsaa4Layer.aY = 1336;
            sMsaa4Layer.Draw();
        }
        if (canvas.CanvasBeginLayer(&sMsaa1Layer, 64, 64, 1)) {
            canvas.CanvasSetFillColor(C6_GREEN);
            canvas.CanvasFill(tri);
            canvas.CanvasEnd();
            sMsaa1Layer.aX = 480; sMsaa1Layer.aY = 1336;
            sMsaa1Layer.Draw();
        }
    }

    // ⑥ 跨 RT Save/Restore（C19）：层 Begin/End 作为 RT 往返清 stencil/复位 scissor；
    //    画布屏幕会话的 Restore 按 c4b 账本重推路径剪裁层并回填 scissor 栈顶。
    {
        GNg::cCANVAS2D screen;
        if (screen.CanvasBegin(nullptr)) {
            // stencil：Save→ClipPath 圆→Save→层 RT 往返→Restore 重推圆层→填充仍被圆裁剪
            GNg::ImageDraw(0, 20, 1340, 160, 40, C6_DARK, 0, 1);
            screen.CanvasSave(); // save0：层 0
            GNg::cPATH2D circle;
            circle.PathEllipse(100.0f, 1360.0f, 20.0f, 20.0f);
            const bool clipOk = screen.CanvasClipPath(circle); // 层 1
            screen.CanvasSave(); // save1：快照层 1
            layerRtTrip(sTripLayer);
            const bool stencilCleared = !GNg::ClipPath2DActive();
            screen.CanvasRestore(); // 重推层 1（目标 1，不弹）
            const bool repushed = GNg::ClipPath2DActive() && screen.CanvasClipLayerCount() == 1;
            screen.CanvasFillRect(20, 1340, 160, 40, C6_BRIGHT);
            screen.CanvasRestore(); // 弹层 1 回 0
            std::snprintf(buf, sizeof(buf), "clip=%d cleared=%d repushed=%d layers=%d",
                          (int)clipOk, (int)stencilCleared, (int)repushed,
                          screen.CanvasClipLayerCount());
            report("d2d.canvas.c6.rtStencilRepush", clipOk && stencilCleared && repushed, buf);
            // scissor：Save→ClipLeft→Save→ClipTop→层 RT 往返→Restore→外层左半回填
            GNg::ImageDraw(0, 200, 1340, 160, 40, C6_DARK, 0, 1);
            screen.CanvasSave();
            screen.CanvasClipRect(200, 1340, 80, 40);
            screen.CanvasSave();
            screen.CanvasClipRect(200, 1340, 160, 20);
            layerRtTrip(sTripLayer);
            screen.CanvasRestore(); // 弹内层、强制回填外层左半
            screen.CanvasFillRect(200, 1340, 160, 40, C6_BRIGHT);
            screen.CanvasRestore();
            std::snprintf(buf, sizeof(buf), "scissorDepth=%d", screen.CanvasScissorDepth());
            report("d2d.canvas.c6.rtScissorRefill", screen.CanvasScissorDepth() == 0, buf);
            screen.CanvasEnd();
        }
    }
}

// ── 帧10 独立像素帧：grab 断言 ──────────────────────────────────────────────
void canvasLayerPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c6.px.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[224];
    // ① 混合：红底层 + 绿 0.5 在上 → 双通道中间值（golden 行15 同口径）
    {
        const unsigned char *p = px(rgba, w, 420, 1220);
        std::snprintf(buf, sizeof(buf), "mix=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c6.px.mix", p[0] > 155 && p[0] < 230 && p[1] > 155 && p[1] < 230 &&
               p[2] < 150, buf);
    }
    // ① 层序交换：不透明红在上 → 红主导
    {
        const unsigned char *p = px(rgba, w, 480, 1220);
        std::snprintf(buf, sizeof(buf), "order=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c6.px.order", p[0] > 228 && p[1] < 145, buf);
    }
    // ① 隐藏层：绿层隐藏后只剩红（与混合区对照）
    {
        const unsigned char *p = px(rgba, w, 540, 1220);
        std::snprintf(buf, sizeof(buf), "hidden=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c6.px.hidden", p[0] > 228 && p[1] < 145, buf);
    }
    // ① 不污染主帧：未合成的蓝层不得覆盖主帧 0..31 区（(10,10) 背景 / (30,30) golden 红）
    {
        const int bg = sum3(px(rgba, w, 10, 10));
        const unsigned char *p = px(rgba, w, 30, 30);
        std::snprintf(buf, sizeof(buf), "bg(10,10)=%d golden(30,30)=(%d,%d,%d)", bg, p[0], p[1],
                      p[2]);
        report("d2d.canvas.c6.px.noPollute", bg < 60 && p[0] > 228 && p[1] > 105 && p[1] < 135,
               buf);
    }
    // ② 会话内累积：左绿右红两笔都在
    {
        const unsigned char *l = px(rgba, w, 406, 1312);
        const unsigned char *r = px(rgba, w, 418, 1312);
        std::snprintf(buf, sizeof(buf), "left=(%d,%d,%d) right=(%d,%d,%d)", l[0], l[1], l[2],
                      r[0], r[1], r[2]);
        report("d2d.canvas.c6.px.accumIn", l[1] > 228 && l[0] > 105 && l[0] < 135 && r[0] > 228 &&
               r[1] > 105 && r[1] < 135, buf);
    }
    // ② 重开 Begin=CLEAR：只剩第二会话绿块；旧红右半必须回背景（非 LOAD 增量）
    {
        const unsigned char *g = px(rgba, w, 444, 1304);
        const int stale = sum3(px(rgba, w, 456, 1312));
        std::snprintf(buf, sizeof(buf), "reload=(%d,%d,%d) staleRight=%d", g[0], g[1], g[2], stale);
        report("d2d.canvas.c6.px.accumRedraw", g[1] > 228 && stale < 60,
               "重开 Begin 清空旧内容（每帧全量重绘语义）");
    }
    // ④ 静态层：归一化后帧0 内容可见（绿）
    {
        const unsigned char *p = px(rgba, w, 492, 1312);
        std::snprintf(buf, sizeof(buf), "static=(%d,%d,%d)", p[0], p[1], p[2]);
        report("d2d.canvas.c6.px.staticComposite", p[1] > 228 && p[0] > 105 && p[0] < 135, buf);
    }
    // ⑤ MSAA 层：4x 边缘部分覆盖；1x 同位置硬边
    {
        const int edge = sum3(px(rgba, w, 432, 1367));
        const int hard = sum3(px(rgba, w, 512, 1367));
        std::snprintf(buf, sizeof(buf), "msaaEdge=%d msaaHard=%d", edge, hard);
        report("d2d.canvas.c6.px.msaaEdge", edge > 100 && edge < 430, buf);
        report("d2d.canvas.c6.px.msaaHard", hard < 60 || hard > 430, buf);
    }
    // ⑥ 跨 RT stencil 重推：圆内亮 / 圆外暗
    {
        const int in = sum3(px(rgba, w, 100, 1360));
        const int out = sum3(px(rgba, w, 40, 1350));
        std::snprintf(buf, sizeof(buf), "circleIn=%d circleOut=%d", in, out);
        report("d2d.canvas.c6.px.rtStencil", in > 600 && out < 400, buf);
    }
    // ⑥ 跨 RT scissor 回填：左半（上下）亮 / 右半暗
    {
        const int lb = sum3(px(rgba, w, 220, 1360));
        const int lt = sum3(px(rgba, w, 220, 1350));
        const int right = sum3(px(rgba, w, 320, 1360));
        std::snprintf(buf, sizeof(buf), "leftBottom=%d leftTop=%d right=%d", lb, lt, right);
        report("d2d.canvas.c6.px.rtScissor", lb > 600 && lt > 600 && right < 400, buf);
    }
    GN_GrabFrameFree(rgba);
}