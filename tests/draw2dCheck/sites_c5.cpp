// tests/draw2dCheck/sites_c5.cpp — canvas-c0-c7 C5 图像/文本站点（帧0 行为 / 帧9 独立像素帧）
//
// 职责：断言 C5 图像/文本契约（K1/C20）：
//   ① CanvasDrawImage 复用库 ImageDraw xf 重载：源像素矩形→UV、矩阵传值、globalAlpha 折入
//      color alpha、blend 走既有参数；纹理源=源图（M-known-defects-60）。
//   ② CanvasDrawImage9Square 复用库 9 宫格：单位阵直通库实现、非 9 图回退单幅、尺寸不足守卫。
//   ③ CanvasFillText 复用 cTEXT_ART::OutText 既有字库 quad 热路径；与直接 OutText 同参同像素
//      （默认左上对齐/单位阵，parity 用逐字节 memcmp）。
//   ④ CanvasStrokeText=8 向 1px 叠画（膨胀字形近似，如实登记口径；不叠中心填充）。
//   ⑤ 文本字体/对齐进状态栈：CanvasSetFont/CanvasSetTextAlign + Save/Restore；锚点过矩阵
//      （OutText 无 xf 重载，字形本身不旋转/缩放，如实登记）。
// 帧 1..8 渲染路径零改动，golden 基线帧=帧2 逐字节不变（全帧 sha256 diff=0 由 sites_golden 锁定）。
#include "draw2dCheck.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

// sRECT 是 left/top/right/bottom 口径；站点用 (x,y,w,h) 书写更直观。
GNg::sRECT rect(int x, int y, int w, int h) { return GNg::sRECT(x, y, x + w, y + h); }

GNg::sIMAGE gNine; // 24×24 3×3 九宫格图集（帧0 建、帧1 首上传完成、帧9 使用）
bool gNineReady = false;

// 建九宫格图集：3×3 每格 8×8 纯色（0 红 / 1 绿 / 4 深灰作文本村度 / 8 灰）。
// 帧0 在 2D pass 内 DataFill 走延迟上传队列，帧1 首落盘；因此帧9 前必须已就绪。
void ensureNineSlice() {
    if (gNineReady) return;
    const unsigned int tile[9] = {0xFFE02020u, 0xFF20E020u, 0xFF2020E0u,
                                  0xFFE0E020u, 0xFF303030u, 0xFF20E0E0u,
                                  0xFFE020E0u, 0xFFE08020u, 0xFF808080u};
    unsigned char data[24 * 24 * 4];
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x) {
            const unsigned int c = tile[(y / 8) * 3 + x / 8];
            const int i = (y * 24 + x) * 4;
            data[i + 0] = (unsigned char)((c >> 16) & 0xFFu);
            data[i + 1] = (unsigned char)((c >> 8) & 0xFFu);
            data[i + 2] = (unsigned char)(c & 0xFFu);
            data[i + 3] = (unsigned char)((c >> 24) & 0xFFu);
        }
    gNine.CreateEmptyToData(24, 24, 1, GNg::CR_RGBA, 1, false, false);
    gNine.DataFill(data, GNg::CR_RGBA, 24, 24, 0, 0, nullptr, false);
    gNine.texnum = 9; // 库 9 宫格图口径（3×3 帧图集）
    gNineReady = true;
}

} // namespace

// ── 帧0 行为站点（状态/守卫断言；不依赖像素）──
void canvasImageTextSites() {
    ensureNineSlice();
    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin()) {
        report("d2d.canvas.c5.begin", false, "CanvasBegin 失败");
        return;
    }
    report("d2d.canvas.c5.begin", true, "屏幕画布会话开始");
    char buf[192];
    GNg::sRECT dst = rect(0, 0, 32, 32);

    // 1) 图像守卫：空图 / 退化目标 / 源矩形越界后空集
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasImageGuardViolations();
        canvas.CanvasDrawImage(nullptr, nullptr, &dst);
        GNg::sRECT zero(0, 0, 0, 0);
        canvas.CanvasDrawImage(&gTex, nullptr, &zero);
        GNg::sRECT srcOut(100, 100, 120, 120);
        canvas.CanvasDrawImage(&gTex, &srcOut, &dst);
        std::snprintf(buf, sizeof(buf), "守卫 +%u",
                      GNg::cCANVAS2D::CanvasImageGuardViolations() - g);
        report("d2d.canvas.c5.imageGuards",
               GNg::cCANVAS2D::CanvasImageGuardViolations() == g + 3, buf);
    }
    // 2) 源矩形越界钳制后合法绘制（不计数）
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasImageGuardViolations();
        GNg::sRECT srcBig(-4, -4, 100, 100);
        GNg::sRECT dstOk = rect(0, 0, 32, 32);
        canvas.CanvasDrawImage(&gTex, &srcBig, &dstOk);
        canvas.CanvasDrawImage(&gNine, nullptr, &dstOk); // 多帧图集默认第 0 帧（库 texID=0 口径）
        report("d2d.canvas.c5.imageClamp",
               GNg::cCANVAS2D::CanvasImageGuardViolations() == g,
               "越界源矩形钳制 + 多帧图集默认第 0 帧（不计数）");
    }
    // 3) 9 宫格守卫：空图 / 目标小于 2 倍图尺寸；非 9 图按库口径回退单幅
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasImageGuardViolations();
        GNg::sRECT small = rect(0, 0, 40, 40);
        canvas.CanvasDrawImage9Square(&gNine, &small);
        canvas.CanvasDrawImage9Square(nullptr, &small);
        std::snprintf(buf, sizeof(buf), "守卫 +%u",
                      GNg::cCANVAS2D::CanvasImageGuardViolations() - g);
        report("d2d.canvas.c5.image9Guards",
               GNg::cCANVAS2D::CanvasImageGuardViolations() == g + 2, buf);
        const unsigned int g2 = GNg::cCANVAS2D::CanvasImageGuardViolations();
        GNg::sRECT ok = rect(0, 0, 64, 64);
        canvas.CanvasDrawImage9Square(&gTex, &ok); // gTex texnum=1 → 库单幅回退
        report("d2d.canvas.c5.image9Fallback",
               GNg::cCANVAS2D::CanvasImageGuardViolations() == g2,
               "非 9 宫格图回退单幅（不计数）");
        // 非单位矩阵：库 9Square 无 xf 重载 → 画布按库同序 slice 逐片 ImageDraw xf 扩展路径
        const unsigned int g3 = GNg::cCANVAS2D::CanvasImageGuardViolations();
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 16.0f, 0.0f);
        canvas.CanvasSetTransform(&mv);
        GNg::sRECT xfDst = rect(0, 0, 64, 64);
        canvas.CanvasDrawImage9Square(&gNine, &xfDst, 0);
        canvas.CanvasSetTransform(nullptr);
        report("d2d.canvas.c5.image9Xf",
               GNg::cCANVAS2D::CanvasImageGuardViolations() == g3,
               "非单位阵走 slice+xf 扩展路径（不计数）");
    }
    // 4) 字体状态：默认 nullptr / 显式引擎字体 / Save-Restore 逐位还原
    {
        canvas.CanvasSetFont(nullptr);
        const bool defaultFont = canvas.CanvasState().aFont == nullptr;
        canvas.CanvasSetFont(&GN::RunRec.aFont);
        const bool setFont = canvas.CanvasState().aFont == (void *)&GN::RunRec.aFont;
        canvas.CanvasSave();
        canvas.CanvasSetFont(nullptr);
        canvas.CanvasRestore();
        const bool restored = canvas.CanvasState().aFont == (void *)&GN::RunRec.aFont;
        report("d2d.canvas.c5.fontState", defaultFont && setFont && restored,
               "默认/显式字体 + Save-Restore 还原");
    }
    // 5) 未 Init 字体拒绝（保持原字体 + 守卫计数）
    {
        GNg::cTEXT_ART uninit;
        const unsigned int g = GNg::cCANVAS2D::CanvasTextGuardViolations();
        canvas.CanvasSetFont(&uninit);
        std::snprintf(buf, sizeof(buf), "守卫 +%u 字体保持=%d",
                      GNg::cCANVAS2D::CanvasTextGuardViolations() - g,
                      (int)(canvas.CanvasState().aFont == (void *)&GN::RunRec.aFont));
        report("d2d.canvas.c5.fontReject",
               GNg::cCANVAS2D::CanvasTextGuardViolations() == g + 1 &&
                   canvas.CanvasState().aFont == (void *)&GN::RunRec.aFont,
               buf);
    }
    // 6) 对齐状态：设值 / Save-Restore / 越界拒绝（保持原值 + 计数）
    {
        canvas.CanvasSetTextAlign(GNg::eCANVAS_TEXT_CENTER_MIDDLE);
        const bool set4 = canvas.CanvasState().aTextAlign == 4;
        canvas.CanvasSave();
        canvas.CanvasSetTextAlign(GNg::eCANVAS_TEXT_LEFT_TOP);
        canvas.CanvasRestore();
        const bool restored = canvas.CanvasState().aTextAlign == 4;
        report("d2d.canvas.c5.textAlignSet", set4 && restored,
               "对齐进状态 + Save-Restore 还原");
        const unsigned int g = GNg::cCANVAS2D::CanvasTextGuardViolations();
        canvas.CanvasSetTextAlign((GNg::eCANVAS_TEXT_ALIGN)9);
        canvas.CanvasSetTextAlign((GNg::eCANVAS_TEXT_ALIGN)-1);
        std::snprintf(buf, sizeof(buf), "守卫 +%u 保持=%d",
                      GNg::cCANVAS2D::CanvasTextGuardViolations() - g,
                      (int)(canvas.CanvasState().aTextAlign == 4));
        report("d2d.canvas.c5.textAlignReject",
               GNg::cCANVAS2D::CanvasTextGuardViolations() == g + 2 &&
                   canvas.CanvasState().aTextAlign == 4,
               buf);
        canvas.CanvasSetTextAlign(GNg::eCANVAS_TEXT_LEFT_TOP);
    }
    // 7) 文本守卫：空指针拒绝；空串 no-op（不计守卫）
    {
        const unsigned int g = GNg::cCANVAS2D::CanvasTextGuardViolations();
        canvas.CanvasFillText(nullptr, 0, 0);
        canvas.CanvasStrokeText(nullptr, 0, 0);
        canvas.CanvasFillText("", 0, 0);
        std::snprintf(buf, sizeof(buf), "守卫 +%u",
                      GNg::cCANVAS2D::CanvasTextGuardViolations() - g);
        report("d2d.canvas.c5.textGuards",
               GNg::cCANVAS2D::CanvasTextGuardViolations() == g + 2, buf);
    }
    // 8) 合法文本绘制（帧0 只验证不崩、状态不变；像素断言在帧9）
    canvas.CanvasSetFont(&GN::RunRec.aFont);
    canvas.CanvasFillText("C5", 0, 0);
    canvas.CanvasSetStrokeColor(0xFFE08020u);
    canvas.CanvasStrokeText("C5", 32, 0);
    report("d2d.canvas.c5.textDraw", canvas.CanvasActive(),
           "Fill/Stroke 文本合法路径可调用");

    canvas.CanvasEnd();
    report("d2d.canvas.c5.end", !canvas.CanvasActive(), "屏幕画布会话结束");
}

// ── 帧9 独立像素帧：绘制 ──
void canvasImageTextPixelSites() {
    ensureNineSlice();
    GNg::cCANVAS2D canvas;
    if (!canvas.CanvasBegin()) {
        report("d2d.canvas.c5.pxBegin", false, "帧9 CanvasBegin 失败");
        return;
    }

    // P1 源矩形：棋盘左上 4×4=白(0xE0) / 右上 4×4=黑(0x20)
    {
        GNg::sRECT srcWhite(0, 0, 4, 4), srcBlack(4, 0, 8, 4);
        GNg::sRECT dstWhite = rect(20, 1050, 64, 64), dstBlack = rect(100, 1050, 64, 64);
        canvas.CanvasDrawImage(&gChecker, &srcWhite, &dstWhite);
        canvas.CanvasDrawImage(&gChecker, &srcBlack, &dstBlack);
        // 图集帧内源矩形：24×24 3×3 图集的中间帧 (8,8)-(16,16) → 第 4 帧深灰
        GNg::sRECT srcAtlas(8, 8, 16, 16);
        GNg::sRECT dstAtlas = rect(180, 1050, 64, 64);
        canvas.CanvasDrawImage(&gNine, &srcAtlas, &dstAtlas);
    }
    // P2 图像矩阵传值：平移 (60,0) → 红图出现在 80..128
    {
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 60.0f, 0.0f);
        canvas.CanvasSetTransform(&mv);
        GNg::sRECT dst = rect(20, 1120, 48, 48);
        canvas.CanvasDrawImage(&gTex, nullptr, &dst);
        canvas.CanvasSetTransform(nullptr);
    }
    // P3 globalAlpha 折入 color：基底 0x40 + 0.5 alpha 红图（结果介于两者）
    GNg::ImageDraw(0, 250, 1120, 80, 48, 0xFF404040u, 0, 1);
    canvas.CanvasSetGlobalAlpha(0.5f);
    {
        GNg::sRECT dst = rect(250, 1120, 80, 48);
        canvas.CanvasDrawImage(&gTex, nullptr, &dst);
    }
    canvas.CanvasSetGlobalAlpha(1.0f);
    // P4 blend 透传：基底 + BRIGHT 加法红图（红通道饱和）
    GNg::ImageDraw(0, 360, 1120, 80, 48, 0xFF404040u, 0, 1);
    canvas.CanvasSetBlend(GNg::eBLEND_BRIGHT);
    {
        GNg::sRECT dst = rect(360, 1120, 80, 48);
        canvas.CanvasDrawImage(&gTex, nullptr, &dst);
    }
    canvas.CanvasSetBlend(GNg::eBLEND_NORMAL);

    // P5 九宫格（单位阵 → 库 ImageDraw9Square 直通）
    {
        GNg::sRECT dst = rect(20, 1190, 120, 90);
        canvas.CanvasDrawImage9Square(&gNine, &dst, 0);
    }
    // P6 图文混排：九宫格按钮 + 居中文本（对齐量包围盒、深灰中格保村度）
    canvas.CanvasSave();
    {
        GNg::sRECT dst = rect(320, 1190, 220, 80);
        canvas.CanvasDrawImage9Square(&gNine, &dst, 0);
    }
    canvas.CanvasSetFont(&GN::RunRec.aFont);
    canvas.CanvasSetTextAlign(GNg::eCANVAS_TEXT_CENTER_MIDDLE);
    canvas.CanvasFillText("BTN", 430, 1230);
    canvas.CanvasRestore();

    // P7 文本锚点过矩阵：MOV 由 x=20 平移到 60（字形本身不缩放，如实登记）
    {
        GNg::sMAT33 mv;
        GNg::M33GetMove(&mv, 40.0f, 0.0f);
        canvas.CanvasSetTransform(&mv);
        canvas.CanvasFillText("MOV", 20, 1295);
        canvas.CanvasSetTransform(nullptr);
    }
    // P8 Fill/Stroke 文本：填充白 / 描边橙（8 向 1px 叠画近似）
    canvas.CanvasSetFont(&GN::RunRec.aFont);
    canvas.CanvasFillText("FILL", 20, 1330);
    canvas.CanvasSetStrokeColor(0xFFE08020u);
    canvas.CanvasStrokeText("STROKE", 150, 1330);
    // P9 FillText 与直接 OutText 同参同像素（默认左上/单位阵；两区域逐字节比对）
    canvas.CanvasFillText("PAR", 20, 1365);
    GN::RunRec.aFont.OutText((char *)"PAR", 0, 300, 1365, 0, 0, 0xFFFFFFFFu, 1);

    canvas.CanvasEnd();
}

// ── 帧9 独立像素帧：grab 断言 ──
void canvasImageTextPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c5.px.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[192];
    // P1 源矩形采样：白区亮、黑区中灰（0x20 线性→sRGB≈99，非背景 0）
    {
        const int white = sum3(px(rgba, w, 40, 1080));
        const int black = sum3(px(rgba, w, 120, 1080));
        std::snprintf(buf, sizeof(buf), "源矩形 白=%d 黑=%d", white, black);
        report("d2d.canvas.c5.px.imageSrc", white > 600 && black > 200 && black < 420, buf);
        const int atlas = sum3(px(rgba, w, 200, 1080));
        std::snprintf(buf, sizeof(buf), "图集中间帧=%d", atlas);
        report("d2d.canvas.c5.px.imageAtlas", atlas > 300 && atlas < 430, buf);
    }
    // P2 矩阵：平移后位置有红、原位背景
    {
        const int on = sum3(px(rgba, w, 100, 1140));
        const int off = sum3(px(rgba, w, 40, 1140));
        std::snprintf(buf, sizeof(buf), "xf 平移后=%d 原位=%d", on, off);
        report("d2d.canvas.c5.px.imageXf", on > 350 && off < 60, buf);
    }
    // P3 globalAlpha：红通道介于基底(≈137)与满红(≈241)之间
    {
        const unsigned char *p = px(rgba, w, 290, 1140);
        std::snprintf(buf, sizeof(buf), "alpha 红=%d g=%d", p[0], p[1]);
        report("d2d.canvas.c5.px.imageAlpha", p[0] > 175 && p[0] < 225 && p[1] < 160, buf);
    }
    // P4 blend BRIGHT：红通道饱和（加法 0xE0+0x40 → clamp 白）
    {
        const unsigned char *p = px(rgba, w, 400, 1140);
        std::snprintf(buf, sizeof(buf), "BRIGHT 红=%d g=%d", p[0], p[1]);
        report("d2d.canvas.c5.px.imageBlend", p[0] > 240, buf);
    }
    // P5 九宫格：左上红 / 上边绿 / 中间深灰 / 右下灰（tile 采样）
    {
        const unsigned char *c = px(rgba, w, 30, 1200);
        std::snprintf(buf, sizeof(buf), "九宫格角 r=%d g=%d", c[0], c[1]);
        report("d2d.canvas.c5.px.nineCorner", c[0] > 200 && c[1] < 160, buf);
        const unsigned char *e = px(rgba, w, 80, 1200);
        std::snprintf(buf, sizeof(buf), "九宫格边 r=%d g=%d", e[0], e[1]);
        report("d2d.canvas.c5.px.nineEdge", e[1] > 200 && e[0] < 160, buf);
        const int m = sum3(px(rgba, w, 80, 1235));
        std::snprintf(buf, sizeof(buf), "九宫格中=%d", m);
        report("d2d.canvas.c5.px.nineMiddle", m > 300 && m < 430, buf);
        const int br = sum3(px(rgba, w, 128, 1268));
        std::snprintf(buf, sizeof(buf), "九宫格右下=%d", br);
        report("d2d.canvas.c5.px.nineBottomRight", br > 500 && br < 640, buf);
    }
    // P6 图文混排：按钮中格内白字存在（深灰底 0x30 + 白字）
    {
        long lit = 0;
        for (int y = 1218; y < 1242 && y < h; ++y)
            for (int x = 395; x < 465 && x < w; ++x)
                if (sum3(px(rgba, w, x, y)) > 600) ++lit;
        std::snprintf(buf, sizeof(buf), "混排文本亮像素=%ld", lit);
        report("d2d.canvas.c5.px.mixedText", lit > 20, buf);
    }
    // P7 文本锚点过矩阵：平移到 60 后有字、原位无字
    {
        long on = 0, off = 0;
        for (int y = 1290; y < 1318 && y < h; ++y)
            for (int x = 60; x < 125 && x < w; ++x)
                if (sum3(px(rgba, w, x, y)) > 600) ++on;
        for (int y = 1290; y < 1318 && y < h; ++y)
            for (int x = 20; x < 56 && x < w; ++x)
                if (sum3(px(rgba, w, x, y)) > 600) ++off;
        std::snprintf(buf, sizeof(buf), "xf 文本 移位=%ld 原位=%ld", on, off);
        report("d2d.canvas.c5.px.textXf", on > 10 && off == 0, buf);
    }
    // P8 填充/描边文本：都有字；描边区橙色调（8 向叠画近似口径）
    {
        long fillLit = 0, strokeLit = 0, orange = 0;
        for (int y = 1326; y < 1354 && y < h; ++y)
            for (int x = 20; x < 120 && x < w; ++x)
                if (sum3(px(rgba, w, x, y)) > 600) ++fillLit;
        for (int y = 1326; y < 1354 && y < h; ++y)
            for (int x = 150; x < 260 && x < w; ++x) {
                const unsigned char *p = px(rgba, w, x, y);
                if (sum3(p) > 300) ++strokeLit;
                if (p[0] > 200 && p[1] > 140 && p[2] < 160) ++orange;
            }
        std::snprintf(buf, sizeof(buf), "填充亮=%ld 描边亮=%ld 橙=%ld", fillLit, strokeLit,
                      orange);
        report("d2d.canvas.c5.px.fillText", fillLit > 10, buf);
        report("d2d.canvas.c5.px.strokeText", strokeLit > 10 && orange > 10, buf);
    }
    // P9 FillText vs OutText parity：同字同参两区域逐字节一致（diff=0）
    {
        int diff = 0, total = 0;
        for (int y = 1365; y < 1395 && y < h; ++y)
            for (int x = 0; x < 140 && 20 + x < w && 300 + x < w; ++x) {
                const unsigned char *a = px(rgba, w, 20 + x, y);
                const unsigned char *b = px(rgba, w, 300 + x, y);
                ++total;
                if (std::memcmp(a, b, 4) != 0) ++diff;
            }
        std::snprintf(buf, sizeof(buf), "parity diff=%d/%d", diff, total);
        report("d2d.canvas.c5.px.fillParity", diff == 0 && total > 0, buf);
    }
    GN_GrabFrameFree(rgba);
}