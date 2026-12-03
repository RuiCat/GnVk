// GN_CanvasState.cpp — 画布状态栈 + 纯色绘制（canvas-c0-c7 C1，L2）。
//
// K4：CanvasSave/CanvasRestore 按值压/弹 sCANVAS_STATE（transform/globalAlpha/blend/
// clip/fill/stroke/font/lineWidth/cap/join，含 C21 预留字段）；状态画布自有（Q5），
// 绘制时按值传既有 2D 公共面，不做引擎全局栈。
// always-on 守卫（C15/D2/D8，不依赖 GN_DEBUG）：栈溢出 Save / 空栈 Restore =
// GN_LogErr + CanvasStateGuardViolations() 计数 + return，不 OOB、不 abort。
// 纯色绘制消费 P2 xf 重载（GN_2Ddraw.h:93）与 Draw2DLine 带色重载（GN_2D.h:170）：
// 矩阵传值、globalAlpha 折入颜色 alpha 字节、blend 走既有 blendmode 参数；零新增后端路径。
// 线宽=屏幕像素不随矩阵缩放（GN_2Ddraw.h:92 口径）；Draw2DLine 无 xf 重载 → 端点 CPU
// 过矩阵（如实登记）。已知边界：可分离混合（3/4/7/10/12/13）走反馈环，xf 支持归 c4a（K2），
// 本阶段 blend 如实透传、不静默改路径。会话开始栈深归零由 c0 CanvasBegin 负责；
// 当前状态 aState 跨会话保留（c0 骨架零改动，登记不修）。
#include "GN_Canvas.h"
#include "GN_2Ddraw.h" // ImageDraw xf 重载（P2 传值）
#include "GN_2D.h"     // Draw2DLine 带色 sVEC2 重载
#include "GN_File.h"   // GN_LogErr

namespace GNg {

namespace {
// C1 状态守卫计数（溢出 Save + 空栈 Restore；进程级，验收断言用）。
unsigned int sStateGuardViolations = 0;

// globalAlpha 折入颜色 alpha 字节（0xAARRGGBB，与 ImageDraw 同口径）：
// 复用既有 color 参数传 alpha，零新增后端路径。四舍五入、钳制 0..255。
unsigned int canvasApplyAlpha(unsigned int color, float alpha) {
    const unsigned int srcA = (color >> 24) & 0xFFu;
    unsigned int a = (unsigned int)(srcA * alpha + 0.5f);
    if (a > 255u) a = 255u;
    return (color & 0x00FFFFFFu) | (a << 24);
}
} // namespace

// ── 状态栈（K4：按值压/弹，逐位还原）──────────────────────────────

void cCANVAS2D::CanvasSave() {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasSave: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (aStateDepth >= STATE_STACK_MAX) {
        ++sStateGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasSave: 状态栈溢出拒绝（depth=%d 上限=%d，守卫 #%u）",
                  aStateDepth, STATE_STACK_MAX, sStateGuardViolations);
        return;
    }
    aStateStack[aStateDepth++] = aState; // 按值压栈（含 C21 预留字段）
    canvasClipOnSave(); // C4b additive 钩子：记录 scissor 栈深/画布路径层数（C19）
}

void cCANVAS2D::CanvasRestore() {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasRestore: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (aStateDepth <= 0) {
        ++sStateGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasRestore: 空栈 no-op+告警（守卫 #%u）", sStateGuardViolations);
        return;
    }
    aState = aStateStack[--aStateDepth]; // 弹栈逐位还原（嵌套 parity）
    canvasClipOnRestore(); // C4b additive 钩子：回收画布 scissor/重推 RT 后 stencil（C19）
}

const sCANVAS_STATE &cCANVAS2D::CanvasState() const { return aState; }
unsigned int cCANVAS2D::CanvasStateGuardViolations() { return sStateGuardViolations; }

// ── 状态设值（Q5：只改画布自有状态，绘制时按值传底层）─────────────

void cCANVAS2D::CanvasSetTransform(const sMAT33 *xf) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetTransform: 画布未活跃"); return; }
    aState.aTransform = xf ? *xf : sMAT33(true); // nullptr=单位阵（K1）
}

void cCANVAS2D::CanvasTransform(const sMAT33 *xf) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasTransform: 画布未活跃"); return; }
    if (!xf) return; // nullptr=复合单位阵=no-op
    MultM33T(&aState.aTransform, xf); // 当前先 xf 后（GN_2Dmath.h:919，2D 仿射 Z 列 001）
}

void cCANVAS2D::CanvasSetGlobalAlpha(float alpha) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetGlobalAlpha: 画布未活跃"); return; }
    if (!(alpha >= 0.0f)) alpha = 0.0f; // 负数/NaN 钳制 0
    if (alpha > 1.0f) alpha = 1.0f;
    aState.aGlobalAlpha = alpha;
}

void cCANVAS2D::CanvasSetBlend(eBLEND_MODE blend) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetBlend: 画布未活跃"); return; }
    blend = canvasBlendClamp(blend); // C4b additive：0..14 钳制，越界→NORMAL+守卫计数（C20/C25）
    aState.aBlend = (unsigned short)blend; // 绘制透传；反馈环模式 xf 归 c4a（K2）
}

void cCANVAS2D::CanvasSetLineWidth(float width) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetLineWidth: 画布未活跃"); return; }
    aState.aLineWidth = width; // 屏幕像素；<=0 绘制 no-op
}

void cCANVAS2D::CanvasSetLineCap(unsigned char cap) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetLineCap: 画布未活跃"); return; }
    aState.aLineCap = cap; // C2 消费（0=butt 1=round 2=square）
}

void cCANVAS2D::CanvasSetLineJoin(unsigned char join) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasSetLineJoin: 画布未活跃"); return; }
    aState.aLineJoin = join; // C2 消费（0=miter 1=round 2=bevel）
}

// ── 纯色绘制（矩阵传值；globalAlpha/blend 走既有参数）─────────────

void cCANVAS2D::CanvasFillRect(int x, int y, int w, int h, unsigned int color) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasFillRect: 画布未活跃"); return; }
    if (w <= 0 || h <= 0) return; // 退化矩形 no-op（底层同口径）
    // 纯色填充纹理源=nullptr（修 M-known-defects-60：原误传 aTarget，离屏会话采样目标自身→黑）；
    // 绘制目的地由当前活跃 RT 决定（BeginRender），与 ImageDraw 首参=纹理源口径一致。
    ImageDraw(nullptr, x, y, w, h, canvasApplyAlpha(color, aState.aGlobalAlpha),
              0, aState.aBlend, 0.0f, 0.0f, 0.0f, 0.0f, &aState.aTransform);
}

void cCANVAS2D::CanvasDrawLine(float x1, float y1, float x2, float y2, unsigned int color) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasDrawLine: 画布未活跃"); return; }
    if (aState.aLineWidth <= 0.0f) return;
    // Draw2DLine 无 xf 重载：端点 CPU 过当前状态矩阵（传值），线宽保持屏幕像素
    // （GN_2Ddraw.h:92 口径）；零新增后端路径。
    sVEC2 p1(x1, y1), p2(x2, y2);
    M33TransformCoord(&p1, &aState.aTransform);
    M33TransformCoord(&p2, &aState.aTransform);
    const float dx = p2.x - p1.x, dy = p2.y - p1.y;
    if (dx * dx + dy * dy < 1e-12f) return; // 退化线段守卫（底层 sVEC2 版无 len 守卫，防 NaN 批）
    int lineW = (int)(aState.aLineWidth + 0.5f);
    if (lineW < 1) lineW = 1;
    Draw2DLine(nullptr, &p1, &p2, lineW, 0.5f,
               canvasApplyAlpha(color, aState.aGlobalAlpha), 0, aState.aBlend); // 纹理源 nullptr（修 M-known-defects-60）
}

void cCANVAS2D::CanvasStrokeRect(int x, int y, int w, int h, unsigned int color) {
    if (!aActive) { GN_LogErr("cCANVAS2D::CanvasStrokeRect: 画布未活跃"); return; }
    if (w <= 0 || h <= 0 || aState.aLineWidth <= 0.0f) return;
    // 四边走 CanvasDrawLine 路径（居中、屏幕像素宽）；角部 joins 归 C2（aLineJoin 预留），
    // 本阶段四角有 lw/2 缺口（如实登记，不静默补角）。
    const float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h;
    CanvasDrawLine(fx, fy, fx + fw, fy, color);
    CanvasDrawLine(fx + fw, fy, fx + fw, fy + fh, color);
    CanvasDrawLine(fx + fw, fy + fh, fx, fy + fh, color);
    CanvasDrawLine(fx, fy + fh, fx, fy, color);
}

} // namespace GNg
