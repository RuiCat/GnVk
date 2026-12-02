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
void scrollDraw8(int x, int y, int w, int h, unsigned int color, unsigned int zid,
                 unsigned int vid, bool has_focus) {
    (void)zid; (void)vid; (void)has_focus;
    GNg::ImageDraw(0, x, y, w, h, color, 0, 0, 0, 0, 0, 0);
}

// ── 组件实例（文件作用域，跨帧存活）──
GNu::cSLIDER gSlider;
GNu::cSELECT_CALL gSelect;
GNu::cSCROLL_LIST gScroll;
GNu::cUI_GROUP gGroup;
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
    // DA-1130-13 回归：文本前后的两个矩形都必须呈现（剪裁区不得泄漏到整帧）。
    const unsigned char *rp = rgba + ((size_t)320 * w + 40) * 4u;
    const unsigned char *gp = rgba + ((size_t)320 * w + 440) * 4u;
    report("ui.scissor.beforeText", rp[0] > 150 && rp[0] > rp[1] + 40, "文本前的红矩形未被剪裁泄漏吞掉");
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