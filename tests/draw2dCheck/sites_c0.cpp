// tests/draw2dCheck/sites_c0.cpp — canvas-c0-c7 C0 画布骨架站点（帧0/1；自 main.cpp 逐字移入）
//
// 职责：C0 守卫行为站点（帧0，纯 CPU 断言）+ 画布像素站点绘制（帧1）与独立 grab 断言。
// golden 基线帧=帧2 逐字节不变；帧1 非基线帧，整幅 Clear 不影响帧2。
#include "draw2dCheck.h"

#include <cstdio>

// ── C0 守卫站点（帧0 运行；行为断言，不依赖像素）──
void canvasGuardSites() {
    // 嵌套 Begin 拒绝（C18）：第二次 Begin 返回 false，外层仍活跃，End 正常
    GNg::cCANVAS2D outer;
    const bool first = outer.CanvasBegin(nullptr);
    const bool nested = outer.CanvasBegin(nullptr);
    const bool stillActive = outer.CanvasActive();
    const bool ended = outer.CanvasEnd();
    report("d2d.canvas.guard.nested", first && !nested && stillActive && ended,
           "第二次 Begin 拒绝且外层不受影响");
    // 漏 End always-on 守卫（D2/D8）：析构仍 active → GN_LogErr+计数+强制 End 还原
    const unsigned int before = GNg::cCANVAS2D::CanvasGuardViolations();
    {
        GNg::cCANVAS2D leak;
        if (!gGuardRtReady) {
            gGuardRt.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
            gGuardRtReady = true;
        }
        leak.CanvasBegin(&gGuardRt); // 故意不 End：析构守卫必须触发并还原离屏 pass
    }
    const unsigned int after = GNg::cCANVAS2D::CanvasGuardViolations();
    GNg::cCANVAS2D recover;
    const bool recoverOk = recover.CanvasBegin(nullptr); // 守卫强制 End 后引擎状态可继续用
    recover.CanvasEnd();
    char gbuf[96];
    std::snprintf(gbuf, sizeof(gbuf), "守卫计数 %u→%u，后续 Begin=%d", before, after, (int)recoverOk);
    report("d2d.canvas.guard.missEnd", after == before + 1 && recoverOk, gbuf);
    // sCANVAS_SCOPE RAII：构造 Begin 析构 End
    GNg::cCANVAS2D scoped;
    bool inScope = false;
    {
        GNg::sCANVAS_SCOPE scope(scoped);
        inScope = scoped.CanvasActive();
    }
    report("d2d.canvas.scope.raii", inScope && !scoped.CanvasActive(), "作用域内活跃，出作用域自动 End");
}

// ── C0 像素站点绘制（帧1 运行；帧1 非 golden 基线帧，整幅 Clear 不影响帧2）──
void canvasPixelSites() {
    // 屏幕画布：Begin(nullptr) → Clear 黑 → 画红矩形 → End（屏幕 End no-op）
    GNg::cCANVAS2D screen;
    screen.CanvasBegin(nullptr);
    GNg::ImageDraw(nullptr, 80, 650, 40, 40, 0xFF30E0E0u, 0, 1); // y≥600 预置青块：验证整幅 Clear 覆盖（修 ortho≠帧尺寸）
    screen.CanvasClear(0xFF000000u);
    GNg::ImageDraw(nullptr, 40, 200, 60, 40, 0xFFE03030u, 0, 1);
    screen.CanvasEnd();
    // 离屏画布：Begin(&rt) → Clear 黑 → 画绿方块 → End（EndRender 还原主 pass）→ 合成回屏幕
    if (!gCanvasRtReady) {
        gCanvasRt.CreateEmptyToData(48, 48, 1, GNg::CR_RGBA, 1, false, false);
        gCanvasRtReady = true;
    }
    GNg::cCANVAS2D off;
    off.CanvasBegin(&gCanvasRt);
    off.CanvasClear(0xFF000000u);
    off.CanvasFillRect(8, 8, 32, 32, 0xFF30E030u); // 回归 M-known-defects-60：离屏画布纯色须 nullptr 纹理源（原 aTarget 采样自身→黑）
    off.CanvasEnd();
    GNg::ImageDraw(&gCanvasRt, 300, 200, 48, 48, 0xFFFFFFFFu, 0, 1);
    // End 还原验证：离屏结束后再画屏幕矩形必须落在主帧（P5/G-F 口径）
    GNg::ImageDraw(nullptr, 400, 200, 40, 40, 0xFF3030E0u, 0, 1);
}

// ── C0 像素站点断言（帧1 独立 grab；不触碰帧2 的 golden 基线比对）──
void canvasPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char cbuf[96];
    const unsigned char *q = px(rgba, w, 70, 220);
    std::snprintf(cbuf, sizeof(cbuf), "(70,220)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.screen.draw", q[0] > 228 && q[1] > 105 && q[1] < 135, cbuf); // E0→241, 30→120
    q = px(rgba, w, 500, 600);
    report("d2d.canvas.screen.clear", sum3(q) < 60, "Clear 黑后矩形外为背景");
    q = px(rgba, w, 90, 665);
    report("d2d.canvas.screen.clearFullFrame", sum3(q) < 60, "整幅Clear覆盖y≥600（青块预置后清除，修ortho≠帧尺寸）");
    q = px(rgba, w, 324, 224);
    std::snprintf(cbuf, sizeof(cbuf), "(324,224)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.offscreen.draw", q[1] > 228 && q[0] > 105 && q[0] < 135, cbuf);
    q = px(rgba, w, 306, 206);
    report("d2d.canvas.offscreen.clear", sum3(q) < 60, "RT 黑边（绿方块外）");
    q = px(rgba, w, 420, 220);
    std::snprintf(cbuf, sizeof(cbuf), "(420,220)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.offscreen.restore", q[2] > 228 && q[0] > 105 && q[0] < 135, cbuf);
    GN_GrabFrameFree(rgba);
}
