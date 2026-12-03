// tests/draw2dCheck/main.cpp — 2D 绘制面 golden 验收（2D_LIBRARY_PLAN Phase 0）
//
// 与 uiCheck 互补：不驱动 UI 控件，直接调 GNg 2D 公共面画标准图案 → 像素回读断言。
// 职责：锁住现有 2D 绘制行为（纯色/纹理/四角渐变/粗线段/边框/旋转/嵌套剪裁/6 种混合/文本），
// 后续任何批处理/着色器/画布改动必须先过这里的 parity——与 gpuCheck golden 化（D4）同口径。
// 走 GN_StartRunHeadless（lavapipe 软件 Vulkan），不碰窗口系统。
//
// 色彩口径：离屏目标是 sRGB 格式（format=50），传入颜色按线性解释、写入时 sRGB 编码
// （0xE0→241、0x30→120、0x80→188…）。断言阈值按 sRGB 传递函数校准，锁的是编码后行为。
//
// 用法: ./build-cmake/draw2dCheck    （退出码 = 失败站点数；0 = 全过）
#include <GN.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int gWidth = 640;
int gHeight = 400;
int gFailures = 0;
int gPass = 0;

void report(const char *name, bool ok, const char *detail) {
    std::printf("[%s] %-26s %s\n", ok ? "PASS" : "FAIL", name, detail ? detail : "");
    if (ok) ++gPass; else ++gFailures;
}

GNg::sIMAGE gTex; // 8×8 纯红纹理（纹理采样站点）
bool gTexReady = false;

const unsigned char *px(const unsigned char *rgba, int w, int x, int y) {
    return rgba + ((size_t)y * w + x) * 4u;
}
int sum3(const unsigned char *p) { return (int)p[0] + p[1] + p[2]; }

void onFrame(int index) {
    if (index != 2) return;
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[160];

    // ── 纯色 quad ──
    const unsigned char *q = px(rgba, w, 50, 40);
    std::snprintf(buf, sizeof(buf), "(50,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.quad.solid", q[0] > 228 && q[0] < 252 && q[1] > 105 && q[1] < 135, buf); // E0→241, 30→120

    // ── 纹理采样（8×8 红图放大到 40×40）──
    q = px(rgba, w, 120, 40);
    std::snprintf(buf, sizeof(buf), "(120,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.image.sample", q[0] > 150 && q[1] < 100 && q[2] < 100, buf);

    // ── 四角渐变：两个三角形 (TL,TR,BR)+(TL,BR,BL)，中心在对角线上 = (c0+c2)/2 ──
    // c0=红(TL) c1=绿(TR) c2=蓝(BR) c3=白(BL) → 中心≈(127,0,127)。锁的是当前插值行为。
    q = px(rgba, w, 200, 40);
    std::snprintf(buf, sizeof(buf), "中心(200,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.grad.center", q[0] > 160 && q[0] < 212 && q[1] < 50 && q[2] > 160 && q[2] < 212, buf); // 线性0.5→sRGB≈188；像素中心略偏对角线带少量白角分量
    q = px(rgba, w, 236, 24);
    report("d2d.grad.cornerTR", q[1] > q[0] + 40 && q[1] > q[2] + 40, "近 TR 角绿主导");
    q = px(rgba, w, 164, 56);
    report("d2d.grad.cornerBL", q[0] > 150 && q[1] > 150 && q[2] > 150, "近 BL 角白");

    // ── 粗线段（水平，宽 8，中心对齐）──
    q = px(rgba, w, 70, 100);
    report("d2d.line.thick", sum3(q) > 500, "线上像素亮");
    q = px(rgba, w, 70, 90);
    report("d2d.line.thickOut", sum3(q) < 60, "线外 10px 处为背景");

    // ── 矩形边框（lw=4）──
    q = px(rgba, w, 152, 100);
    report("d2d.frame.edge", q[1] > 228 && q[0] > 100 && q[0] < 140, "左边框内像素绿（E0→241,30→120）");
    q = px(rgba, w, 190, 100);
    report("d2d.frame.center", sum3(q) < 60, "框中心为背景");

    // ── 旋转 45°（菱形）：中心有色，原角点位置无色 ──
    q = px(rgba, w, 280, 100);
    report("d2d.rot.center", q[0] > 228 && q[1] > 228 && q[2] > 100 && q[2] < 140, "旋转中心黄（E0→241,30→120）");
    q = px(rgba, w, 262, 82);
    report("d2d.rot.cornerOut", sum3(q) < 60, "未旋转角点位置为背景");

    // ── 嵌套剪裁：外(20,140,100,50) ∩ 内(60,160,100,50) = (60,160)-(120,190) ──
    q = px(rgba, w, 80, 170);
    report("d2d.scissor.inside", q[0] > 150 && q[2] > 150 && q[1] < 120, "交集内洋红");
    q = px(rgba, w, 30, 150);
    report("d2d.scissor.outerOnly", sum3(q) < 60, "外框内/交集外被裁");
    q = px(rgba, w, 150, 170);
    report("d2d.scissor.outside", sum3(q) < 60, "外框外被裁");
    q = px(rgba, w, 220, 160);
    report("d2d.scissor.noLeak", q[1] > 228 && q[2] > 228 && q[0] > 100 && q[0] < 140, "撤剪裁后青矩形不被泄漏吞掉");

    // ── 混合模式（每格 40×40，底 + 叠加）──
    q = px(rgba, w, 40, 230);
    report("d2d.blend.null", q[0] > 228 && q[1] > 100 && q[1] < 140, "NULL(0) 直接覆盖为红");
    q = px(rgba, w, 100, 230);
    std::snprintf(buf, sizeof(buf), "(100,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.normal", q[0] > 170 && q[0] < 225 && q[1] > 170 && q[1] < 225, buf); // 线性混合 0.125×0.5+1×0.5≈0.56→sRGB≈199
    q = px(rgba, w, 160, 230);
    std::snprintf(buf, sizeof(buf), "(160,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.bright", q[0] > 160 && q[0] < 215, buf); // 线性加法 0.251×2≈0.50→sRGB≈188
    q = px(rgba, w, 220, 230);
    std::snprintf(buf, sizeof(buf), "(220,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.multiply", q[0] > 110 && q[0] < 165, buf); // 线性乘法 0.502²≈0.25→sRGB≈137
    q = px(rgba, w, 280, 230);
    std::snprintf(buf, sizeof(buf), "(280,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.blackmask", q[0] > 135 && q[0] < 195, buf); // 0.753×(1-0.502)≈0.375→sRGB≈165
    q = px(rgba, w, 340, 230);
    report("d2d.blend.dstAlphaMask", q[0] > 228 && q[1] > 100 && q[1] < 140, "DST_ALPHA_MASK(14)：离屏 dstA=1 → src 直通");

    // ── 文本（字库路径）──
    long lit = 0;
    for (int y = 280; y < 312 && y < h; ++y)
        for (int x = 20; x < 100 && x < w; ++x)
            if (sum3(px(rgba, w, x, y)) > 200) ++lit;
    std::snprintf(buf, sizeof(buf), "文本区亮像素=%ld", lit);
    report("d2d.text.pixels", lit > 20, buf);

    GN_GrabFrameFree(rgba);
}

} // namespace

extern "C" {

GN_CALL void AppInit() {}
GN_CALL void AppUnInit() {}
GN_CALL void AppRun(uint nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(uint nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(uint nTime) {
    (void)nTime;
    if (!GNg::ViewCur) return;

    // 字体先行（历史兼容，与 uiCheck 同口径）：初始化字体图集与 2D 默认纹理。
    GN::RunRec.aFont.OutText("warmup", 0, 480, 20, 120, 20, 0xFFFFFFFFu);

    if (!gTexReady) {
        unsigned char data[8 * 8 * 4];
        for (int i = 0; i < 8 * 8; ++i) {
            data[i * 4 + 0] = 0xE0; data[i * 4 + 1] = 0x20;
            data[i * 4 + 2] = 0x20; data[i * 4 + 3] = 0xFF;
        }
        gTex.CreateEmptyToData(8, 8, 1, GNg::CR_RGBA, 1, false, false);
        gTex.DataFill(data, GNg::CR_RGBA, 8, 8, 0, 0, nullptr, false);
        gTexReady = true;
    }

    // 行1：纯色 / 纹理 / 四角渐变
    GNg::ImageDraw(0, 20, 20, 60, 40, 0xFFE03030u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(&gTex, 100, 20, 40, 40, 0xFFFFFFFFu, 0, 1, 0, 0, 0, 0);
    GNg::ImageDraw4P(0, 160, 20, 80, 40, 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu, 1);

    // 行2：粗线段 / 边框 / 旋转
    GNg::Draw2DLine(0, 20, 100, 120, 100, 8, 0.5f, 0xFFFFFFFFu);
    GNg::LineFrame2dDraw(150, 80, 80, 40, 4, 0xFF30E030u, 1);
    GNg::ImageDrawRot(0, 260, 80, 40, 40, 45.0f, 0.5f, 0.5f, 0xFFE0E030u, 0);

    // 行3：嵌套剪裁（外 ∩ 内）+ 撤剪裁后无泄漏
    GNg::ViewCur->ScissorRectSetup(20, 140, 100, 50);
    GNg::ViewCur->ScissorRectSetup(60, 160, 100, 50, true);
    GNg::ImageDraw(0, 20, 140, 160, 80, 0xFFE020E0u, 0, 0, 0, 0, 0, 0);
    GNg::ViewCur->ScissorRectRemove();
    GNg::ViewCur->ScissorRectRemove();
    GNg::ImageDraw(0, 200, 140, 40, 40, 0xFF30E0E0u, 0, 0, 0, 0, 0, 0);

    // 行4：混合模式六格（底 + 叠加，同 rect）
    GNg::ImageDraw(0, 20, 210, 40, 40, 0xFF404040u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 20, 210, 40, 40, 0xFFE03030u, 0, 0, 0, 0, 0, 0); // NULL
    GNg::ImageDraw(0, 80, 210, 40, 40, 0xFF202020u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 80, 210, 40, 40, 0x80FFFFFFu, 0, 1, 0, 0, 0, 0); // NORMAL α=0.5
    GNg::ImageDraw(0, 140, 210, 40, 40, 0xFF404040u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 140, 210, 40, 40, 0xFF404040u, 0, 2, 0, 0, 0, 0); // BRIGHT 加法
    GNg::ImageDraw(0, 200, 210, 40, 40, 0xFF808080u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 200, 210, 40, 40, 0xFF808080u, 0, 11, 0, 0, 0, 0); // MODULATE 正片叠底
    GNg::ImageDraw(0, 260, 210, 40, 40, 0xFFC0C0C0u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 260, 210, 40, 40, 0x80000000u, 0, 5, 0, 0, 0, 0); // BLACK_MASK dst×(1-srcA)
    GNg::ImageDraw(0, 320, 210, 40, 40, 0xFF606060u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 320, 210, 40, 40, 0xFFE03030u, 0, 14, 0, 0, 0, 0); // DST_ALPHA_MASK src×dstA

    // 行5：文本
    GN::RunRec.aFont.OutText("2D golden", 0, 20, 280, 120, 30, 0xFFFFFFFFu);
}

} // extern "C"

int main(int argc, char **argv) {
    if (argc > 1) gWidth = std::atoi(argv[1]);
    if (argc > 2) gHeight = std::atoi(argv[2]);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    const bool ok = GN_StartRunHeadless((short)gWidth, (short)gHeight, 3, onFrame);
    if (!ok) report("d2d.init", false, "GN_StartRunHeadless 初始化失败");
    std::printf("---- DRAW2D CHECK SUMMARY: pass=%d fail=%d ----\n", gPass, gFailures);
    return gFailures == 0 ? 0 : 1;
}
