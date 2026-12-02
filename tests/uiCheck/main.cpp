// tests/uiCheck/main.cpp — UI 组件验收（无窗口离屏 + 合成输入 + 像素回读）
//
// 与 tests/unit 的纯 CPU 单测互补：本程序在真实 2D 渲染帧里驱动 UI 组件
// （cSLIDER / cSELECT_CALL / cSCROLL_LIST / cUI_GROUP / 文本），注入合成鼠标状态，
// 断言「逻辑状态迁移 + 交互动作回调 + 绘制真的发生（像素非空）」。
// 走 GN_StartRunHeadless（lavapipe 软件 Vulkan 即可），不碰窗口系统。
//
// 用法: ./build-cmake/uiCheck    （退出码 = 失败站点数；0 = 全过）
#include <GN.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int gWidth = 640;
int gHeight = 400;
int gFailures = 0;
int gPass = 0;
int gFrame = 0;

void report(const char *name, bool ok, const char *detail) {
    std::printf("[%s] %-26s %s\n", ok ? "PASS" : "FAIL", name, detail ? detail : "");
    if (ok) ++gPass; else ++gFailures;
}

// ── UI 交互动作回调记录 ──
int gLastAction = 0;
int gActionCount = 0;
bool gSawAction2 = false;
void onUiAction(GNu::iUI_OBJECT *obj, int action) {
    (void)obj;
    gLastAction = action;
    ++gActionCount;
    if (action == 2) gSawAction2 = true;
}

// ── 选择联绘制回调（画一个实心矩形，证明绘制路径被走到）──
void selectDrawProc(short dx, short dy, short id, float hot, void *us_arg) {
    (void)id; (void)us_arg;
    unsigned int color = (hot > 0.5f) ? 0xFF00FF00u : 0xFF404040u;
    GNg::ImageDraw(0, dx, dy, 20, 20, color, 0, 0, 0, 0, 0, 0);
}

// ── 滚动列表绘制回调（9 参，带用户参数；记录被调用次数）──
int gScrollDrawCalls = 0;
int gScrollMarker = 0;
void scrollDraw9(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                 unsigned int vid, bool has_focus, void *us_arg) {
    (void)zid; (void)vid; (void)has_focus;
    ++gScrollDrawCalls;
    if (us_arg) *(int *)us_arg = 1;
    GNg::ImageDraw(0, x, y, w, h, color, 0, 0, 0, 0, 0, 0);
}
// 固定洋红填充：位置契约站点用，不依赖框架传入的区域底色（那些值会随弹出动画变化）
void scrollDrawSolid(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                     unsigned int vid, bool has_focus) {
    (void)color; (void)zid; (void)vid; (void)has_focus;
    GNg::ImageDraw(0, x, y, w, h, 0xFFE020E0u, 0, 0, 0, 0, 0, 0);
}
void scrollDraw8(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                 unsigned int vid, bool has_focus) {
    (void)zid; (void)vid; (void)has_focus;
    GNg::ImageDraw(0, x, y, w, h, color, 0, 0, 0, 0, 0, 0);
}

// ── 组件实例（文件作用域，跨帧存活）──
GNu::cSLIDER gSlider;
GNu::cSELECT_CALL gSelect;
GNu::cSCROLL_LIST gScroll;
GNu::cSCROLL_LIST gScrollPos; // F5 位置契约：位置只来自 InitStyleToData/SetPos，parent 不参与定位
bool gScrollPosDone = false;
GNu::cUI_GROUP gGroup;
GNg::sIMAGE gLazyDsImg; // F3 回归用：人为清掉描述符集，验证 2D 绘制会惰性补建而不是画成白块
bool gLazyDsDone = false;
bool gLogicDone = false;
bool gSelectDone = false;
bool gScrollDone = false;
bool gSliderDone = false;

// 纯逻辑站点（无需渲染帧）：滑满量读写 + 选择联初始化。
void runLogicSites() {
    gSlider.w = 100; gSlider.h = 20;
    gSlider.SetVolume(0.25f);
    float v = gSlider.GetVolume();
    report("ui.slider.volume", v > 0.24f && v < 0.26f, "SetVolume(0.25) 往返");
    gSlider.SetVolume(0.0f);
    report("ui.slider.zero", gSlider.GetVolume() < 0.001f, "SetVolume(0)");
    gSlider.SetVolume(1.0f);
    report("ui.slider.full", gSlider.GetVolume() > 0.999f, "SetVolume(1)");

    gSelect.Init(3);
    report("ui.select.init", gSelect.Count() == 3 && gSelect.aSelect == 0, "Init(3)");
}

// 构造一个覆盖组件的父层级（UI 组件 UpdateRun 需要 sUI_LEVEL 父链）。
void makeLevel(GNu::sUI_LEVEL &level, GNu::cUI_GROUP *node, short x, short y, short w, short h) {
    std::memset(&level, 0, sizeof(level));
    level.node = node;
    level.parent = nullptr;
    level.x = x; level.y = y; level.w = w; level.h = h; level.c = 0xFFFFFFFFu;
}

void onFrame(int index) {
    if (index != 2) return;
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("ui.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    long lit = 0;
    for (int y = 200; y < 240 && y < h; ++y) {
        for (int x = 200; x < 440 && x < w; ++x) {
            const unsigned char *p = rgba + ((size_t)y * w + x) * 4u;
            if ((int)p[0] + p[1] + p[2] > 60) ++lit;
        }
    }
    report("ui.text.pixels", lit > 20, "文本区域非空像素 > 20");
    // 选择联第 2 项矩形区 (40..60, 10..30)：选中项关注度收敛后绘制为绿色。
    const unsigned char *q = rgba + ((size_t)15 * w + 45) * 4u;
    report("ui.select.pixels", q[1] > 120 && q[0] < 150, "选中项绘制为绿色");
    // F5 回归：列表行在 (100,240) 处（白行），父组那边 (510,10) 必须是背景。
    const unsigned char *sp = rgba + ((size_t)250 * w + 110) * 4u;
    const unsigned char *sp2 = rgba + ((size_t)10 * w + 510) * 4u;
    char posbuf[160];
    std::snprintf(posbuf, sizeof(posbuf), "位于(110,250)处像素=(%d,%d,%d)，父组处=(%d,%d,%d)",
                  sp[0], sp[1], sp[2], sp2[0], sp2[1], sp2[2]);
    report("ui.scrolllist.posContract",
           sp[0] > 150 && sp[2] > 150 && sp[1] < 100 && (int)sp2[0] + sp2[1] + sp2[2] < 60,
           posbuf);
    // F6/A7 回归：超出列表下边界的行必须被剪裁掉（父组处也必须是背景）。
    const unsigned char *cp = rgba + ((size_t)290 * w + 110) * 4u;
    char clipbuf[128];
    std::snprintf(clipbuf, sizeof(clipbuf), "框外(110,290)像素=(%d,%d,%d)", cp[0], cp[1], cp[2]);
    report("ui.scrolllist.clip", (int)cp[0] + cp[1] + cp[2] < 60, clipbuf);
    // F3 回归：红图必须采样出红色（修复前是 defaultDS 白 → g/b 都很亮）。
    const unsigned char *lp = rgba + ((size_t)270 * w + 520) * 4u;
    char lbuf[96];
    std::snprintf(lbuf, sizeof(lbuf), "图(520,270)像素=(%d,%d,%d)", lp[0], lp[1], lp[2]);
    report("ui.image.lazyDS", lp[0] > 150 && lp[1] < 100 && lp[2] < 100, lbuf);
    // DA-1130-13 回归：文本前后的两个矩形都必须呈现（剪裁区不得泄漏到整帧）。
    const unsigned char *rp = rgba + ((size_t)320 * w + 40) * 4u;
    const unsigned char *gp = rgba + ((size_t)320 * w + 440) * 4u;
    char rbuf[128];
    std::snprintf(rbuf, sizeof(rbuf), "红矩形(40,320)像素=(%d,%d,%d) 绿=(%d,%d,%d)", rp[0], rp[1], rp[2], gp[0], gp[1], gp[2]);
    report("ui.scissor.beforeText", rp[0] > 150 && rp[0] > rp[1] + 40, rbuf);
    report("ui.scissor.afterText", gp[1] > 150 && gp[1] > gp[0] + 40, "文本后的绿矩形未被剪裁泄漏吞掉");
    GN_GrabFrameFree(rgba);
}

} // namespace

extern "C" {

GN_CALL void AppInit() {
    GNu::UiActionCall = onUiAction;
}
GN_CALL void AppUnInit() {}
GN_CALL void AppRun(uint nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(uint nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(uint nTime) {
    (void)nTime;
    if (!GNg::ViewCur) return;
    if (!gLogicDone) { runLogicSites(); gLogicDone = true; }

    // 先输出文本：初始化字体图集与 2D 默认纹理（真实应用 likewise 先备好字库），
    // 之后 UI 组件的 null-img ImageDraw 才能正确出像素。
    GN::RunRec.aFont.OutText("UI组件测试", 0, 200, 200, 240, 40, 0xFFFFFFFFu);

    // DA-1130-13 回归：图像→文本（设/撤剪裁区）→图像 必须三者都呈现。
    // 修复前文本收尾的 ScissorRectRemove 只置 dirty、帧末 flush 不落地，命令缓冲停在文本
    // 剪裁区，整帧后续图像被裁掉。这里红矩形在文本前、绿矩形在文本后，回读两者都应在。
    GNg::ImageDraw(0, 10, 300, 80, 40, 0xFFE03030u, 0, 0, 0, 0, 0, 0);
    GN::RunRec.aFont.OutText("clip", 0, 200, 300, 120, 30, 0xFFFFFFFFu);
    GNg::ImageDraw(0, 400, 300, 80, 40, 0xFF30E030u, 0, 0, 0, 0, 0, 0);

    {
        // 每帧都驱动选择联（首帧注入点击，后续帧 cp=false 保持选中并让关注度动画收敛），
        // 这样末帧回读时矩形仍在画面上。
        const short dx = 10, dy = 10, size = 20, dist = 30;
        GNg::ViewCur->mouseMX = dx + dist * 1 + size / 2;
        GNg::ViewCur->mouseMY = dy + size / 2;
        gSelect.UpdateRun(selectDrawProc, nullptr, /*cp=*/!gSelectDone, dx, dy, size, dist, false, 1.0f);
        if (!gSelectDone) {
            // 选中第2项会先发 action=2（选新），再发 action=-1（取消旧项0）——两条都收到才算对。
            report("ui.select.action", gSelect.aSelect == 1 && gSawAction2 && gActionCount >= 2,
                   "点击第2项 → aSelect=1 / 收到 action=2");
            gSelectDone = true;
        }
    }

    if (!gScrollDone) {
        gScroll.InitStyleToData(scrollDraw8, 0, 0, 100, 100, false, 10, 10, 3, 0xffffffff, 0);
        gScroll.SetZoningDrawCall(scrollDraw9, &gScrollMarker);
        GNu::sUI_LEVEL level;
        makeLevel(level, &gGroup, 200, 10, 120, 120);
        gScroll.UpdateRun(16, &level);
        report("ui.scrolllist.dispatch", gScrollDrawCalls > 0 && gScrollMarker == 1,
               "9参回调被调用且用户参数命中");
        gScrollDone = true;
    }

    // F3 回归（UI_REFACTOR_PLAN §3 A3）：有 vkImageView 但 vkDescriptorSet 为空的图，
    // 2D 绘制必须惰性补建描述符集、采样图片自身内容；修复前会退回 GN_Vk.defaultDS
    // （1×1 纯白）→ 整块实心白（「首笔可见字形成实心块」的同一机制）。
    if (!gLazyDsDone) {
        unsigned char px[8 * 8 * 4];
        for (int i = 0; i < 8 * 8; ++i) {
            px[i * 4 + 0] = 0xE0; px[i * 4 + 1] = 0x20; px[i * 4 + 2] = 0x20; px[i * 4 + 3] = 0xFF;
        }
        gLazyDsImg.CreateEmptyToData(8, 8, 1, GNg::CR_RGBA, 1, false, false);
        gLazyDsImg.DataFill(px, GNg::CR_RGBA, 8, 8, 0, 0, nullptr, false);
        gLazyDsImg.vkDescriptorSet = VK_NULL_HANDLE; // 模拟「集还没建/换图后悬垂」
        GNg::ImageDraw(&gLazyDsImg, 500, 250, 40, 40, 0xFFFFFFFFu, 0, 1, 0, 0, 0, 0);
        gLazyDsDone = true;
    }
    GNg::ImageDraw(&gLazyDsImg, 500, 250, 40, 40, 0xFFFFFFFFu, 0, 1, 0, 0, 0, 0);

    // F5/F6 回归：列表初始化在 (100,240)、父组摆在 (500,0)，4 项 × 20px 内容超 40px 视口。
    // 列表必须画在 (100,240)，不能被父组的坐标拽走（旧示例就是这么把列表画到原点的）。
    if (!gScrollPosDone) {
        gScrollPos.InitStyleToData(scrollDrawSolid, 100, 240, 60, 40, false, 60, 20, 4, 0xffffffff, 0);
        gScrollPosDone = true;
    }
    {
        GNu::sUI_LEVEL lv;
        makeLevel(lv, &gGroup, 500, 0, 60, 40);
        gScrollPos.UpdateRun(16, &lv);
    }

    if (!gSliderDone) {
        gSlider.x = 400; gSlider.y = 10; gSlider.w = 100; gSlider.h = 20;
        gSlider.SetVolume(0.5f);
        GNu::RecvInputUiObject = &gSlider;
        GN::Mouse[GM_LEFT] = 1;
        GN::Mouse1[GM_LEFT] = 1;
        GNg::ViewCur->mouseMX = 450;
        GNg::ViewCur->mouseMY = 20;
        GNu::sUI_LEVEL level;
        makeLevel(level, &gGroup, 0, 0, (short)gWidth, (short)gHeight);
        gSlider.UpdateRun(16, &level);
        report("ui.slider.press", gSlider.GetState() == 2, "按紧命中 → state=2");
        GN::Mouse[GM_LEFT] = 0;
        GN::Mouse1[GM_LEFT] = 0;
        GNu::RecvInputUiObject = nullptr;
        gSliderDone = true;
    }


    gGroup.x = 50; gGroup.y = 50; gGroup.w = 200; gGroup.h = 100; gGroup.c = 0xFFFFFFFFu;
    GNu::sUI_LEVEL glevel;
    makeLevel(glevel, &gGroup, 0, 0, (short)gWidth, (short)gHeight);
    gGroup.UpdateRun(16, &glevel);
    GNg::sDRAW_AREA2 area;
    std::memset(&area, 0, sizeof(area));
    gGroup.GetDrawArea(area, nullptr);
    if (gFrame == 0) {
        report("ui.group.area", area.w > 0 && area.h > 0, "组绘制区有效");
    }
    ++gFrame;
}

} // extern "C"

int main(int argc, char **argv) {
    if (argc > 1) gWidth = std::atoi(argv[1]);
    if (argc > 2) gHeight = std::atoi(argv[2]);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    const bool ok = GN_StartRunHeadless((short)gWidth, (short)gHeight, 3, onFrame);
    if (!ok) {
        report("ui.init", false, "GN_StartRunHeadless 初始化失败");
    }
    std::printf("---- UI CHECK SUMMARY: pass=%d fail=%d ----\n", gPass, gFailures);
    return gFailures == 0 ? 0 : 1;
}