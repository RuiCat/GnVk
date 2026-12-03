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
//
// harness 拆分（move-only 重组）：本文件=harness 核心（globals 定义 + 渲染驱动 AppDisplay2D +
// onFrame 帧调度 + main）；逐阶段站点在 sites_golden.cpp（帧2）/ sites_c0.cpp（帧0/1）/
// sites_c1.cpp（帧0/3）/ sites_c2.cpp（帧0/4/5），共享声明见 draw2dCheck.h。
// 执行顺序与渲染内容与拆分前单文件版逐字一致（帧2 golden 基线 sha256 diff=0 为验收判据）。
#include "draw2dCheck.h"
#include "GN_2Dlayer.h"

#include <cstdio>
#include <cstdlib>

int gWidth = 640;
int gHeight = 1400; // P7 可分离混合行扩展（原 1320）
int gFailures = 0;
int gPass = 0;

void report(const char *name, bool ok, const char *detail) {
    std::printf("[%s] %-26s %s\n", ok ? "PASS" : "FAIL", name, detail ? detail : "");
    if (ok) ++gPass; else ++gFailures;
}

GNg::sIMAGE gTex; // 8×8 纯红纹理（纹理采样站点）
bool gTexReady = false;
GNg::sIMAGE gChecker; // 8×8 棋盘 REPEAT wrap（平铺站点）
bool gCheckerReady = false;
GNg::sIMAGE gEdge; // 16×16 左白右黑（模糊边缘站点）
bool gEdgeReady = false;
// P6：路径动画 + 状态机（跨帧存活）
GNg::cPATH_ANIM2D gPathAnim;
bool gPathReady = false;
GNg::cFRAME_RC gSmIdle, gSmRun;
GNg::cANIM_STATE_MACHINE2D gSm;
GN3d::sANIM_PARAMS gSmParams;
uint16_t gSmIdleId = 0xffff, gSmRunId = 0xffff;
bool gSmReady = false;

// ── canvas-c0-c7 C0：画布骨架站点（additive；只在帧0/帧1 运行，golden 基线帧=帧2 逐字节不变）──
GNg::sIMAGE gCanvasRt;   // 离屏画布目标 48×48（帧1 像素站点）
bool gCanvasRtReady = false;
GNg::sIMAGE gGuardRt;    // 漏 End 守卫站点用离屏目标 32×32（帧0）
bool gGuardRtReady = false;
int gCanvasFrame = 0;    // AppDisplay2D 调用计数（=帧号）

const unsigned char *px(const unsigned char *rgba, int w, int x, int y) {
    return rgba + ((size_t)y * w + x) * 4u;
}
int sum3(const unsigned char *p) { return (int)p[0] + p[1] + p[2]; }

// 帧调度：各独立像素帧走对应阶段断言；帧2=golden 基线帧（98 旧站点+全帧 sha256，sites_golden.cpp）。
static void onFrame(int index) {
    if (index == 11) { canvasScenePixelCheck(); return; } // C7 场景钩子独立像素帧（帧11；golden 基线帧=帧2 不受影响）
    if (index == 10) { canvasLayerPixelCheck(); return; } // C6 离屏层独立像素帧（帧10；golden 基线帧=帧2 不受影响）
    if (index == 9) { canvasImageTextPixelCheck(); return; } // C5 图像/文本独立像素帧（帧9；golden 基线帧=帧2 不受影响）
    if (index == 8) { canvasC4bPixelCheck(); return; } // C4b 剪裁/合成独立像素帧（帧8；golden 基线帧=帧2 不受影响）
    if (index == 7) { canvasC4aPixelCheck(); return; } // C4a 库扩展独立像素帧（帧7；golden 基线帧=帧2 不受影响）
    if (index == 6) { canvasStylePixelCheck(); return; } // C3 样式独立像素帧（帧6；golden 基线帧=帧2 不受影响）
    if (index == 5) { canvasStrokePixelCheck(); return; } // C2 描边独立像素帧（帧5；golden 基线帧=帧2 不受影响）
    if (index == 4) { canvasPathFillPixelCheck(); return; } // C2 填充独立像素帧（帧4；golden 基线帧=帧2 不受影响）
    if (index == 3) { canvasStatePixelCheck(); return; } // C1 独立像素帧（帧3；golden 基线帧=帧2 不受影响）
    if (index == 1) { canvasPixelCheck(); return; } // C0 画布像素站点（独立帧1，golden 基线帧=帧2 不受影响）
    if (index != 2) return;
    goldenFrameSites(); // 帧2：98 旧站点 + 全帧 sha256 基线（原 onFrame 内联体逐字移入 sites_golden.cpp）
}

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

    // 行6：点 / 圆 / 弧 / 环（P1 图元）
    GNg::Draw2DPoint(30, 360, 8, 0xFFE06030u);
    GNg::Draw2DCircle(90, 370, 25, 0xFF30E060u);
    GNg::Draw2DArc(170, 370, 25, 0, 180, 8, 0xFF6030E0u);
    GNg::Draw2DRing(250, 370, 12, 22, 0xFFE0E030u);

    // 行7：凸/凹多边形 + 三次贝塞尔
    GNg::sVEC2 tri3[3] = {GNg::sVEC2(30, 410), GNg::sVEC2(110, 410), GNg::sVEC2(70, 460)};
    GNg::Draw2DPolygon(tri3, 3, 0xFF30E0E0u);
    GNg::sVEC2 concave[6] = {GNg::sVEC2(140, 410), GNg::sVEC2(220, 410), GNg::sVEC2(220, 430),
                             GNg::sVEC2(160, 430), GNg::sVEC2(160, 460), GNg::sVEC2(140, 460)};
    GNg::Draw2DPolygon(concave, 6, 0xFFE030E0u);
    GNg::Draw2DBezier(GNg::sVEC2(260, 460), GNg::sVEC2(280, 410), GNg::sVEC2(320, 410),
                      GNg::sVEC2(340, 460), 6, 0xFF60E030u);

    // 行8：圆角矩形 + 二次贝塞尔
    GNg::Draw2DRoundRect(30, 480, 100, 50, 12, 0xFFE08030u);
    GNg::Draw2DBezierQuad(GNg::sVEC2(160, 530), GNg::sVEC2(200, 480), GNg::sVEC2(240, 530),
                          6, 0xFF3080E0u);

    // 行9：P2 传值变换（sMAT33 行向量口径；MultM33T(A,B)=先A后B）
    {
        GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
        GNg::ImageDraw(0, 20, 580, 40, 30, 0xFFE03030u, 0, 1, 0, 0, 0, 0, &mv);
        GNg::ImageDraw(0, 160, 580, 40, 30, 0xFF30E030u, 0, 1); // 旧 API
        GNg::sMAT33 id(true);
        GNg::ImageDraw(0, 220, 580, 40, 30, 0xFF30E030u, 0, 1, 0, 0, 0, 0, &id); // xf=单位阵
        // 绕 (320,600) 转 45°：M = T(-c)·R·T(c)
        GNg::sMAT33 tn, tp, rot, m;
        GNg::M33GetMove(&tn, -320.0f, -600.0f);
        GNg::M33GetMove(&tp, 320.0f, 600.0f);
        GNg::M33GetRot(&rot, 45.0f);
        m = tn; GNg::MultM33T(&m, &rot); GNg::MultM33T(&m, &tp);
        GNg::ImageDraw(0, 300, 580, 40, 40, 0xFFE0E030u, 0, 1, 0, 0, 0, 0, &m);
    }
    // 行10：缩放 / 复合顺序 / 椭圆 / 贝塞尔变换
    {
        GNg::sMAT33 sc; GNg::M33GetScale(&sc, 2.0f, 1.0f);
        GNg::ImageDraw(0, 20, 650, 30, 30, 0xFF30E0E0u, 0, 1, 0, 0, 0, 0, &sc);
        GNg::sMAT33 mv; GNg::M33GetMove(&mv, 30.0f, 0.0f);
        GNg::sMAT33 st = sc; GNg::MultM33T(&st, &mv); // 先缩放后平移
        GNg::ImageDraw(0, 140, 650, 20, 20, 0xFFE030E0u, 0, 1, 0, 0, 0, 0, &st);
        GNg::sMAT33 ts = mv; GNg::MultM33T(&ts, &sc); // 先平移后缩放
        GNg::ImageDraw(0, 140, 680, 20, 20, 0xFFE08030u, 0, 1, 0, 0, 0, 0, &ts);
        // 绕 (450,600) S(2,1)：圆 → 椭圆
        GNg::sMAT33 tn, tp, m;
        GNg::M33GetMove(&tn, -450.0f, -600.0f);
        GNg::M33GetMove(&tp, 450.0f, 600.0f);
        m = tn; GNg::MultM33T(&m, &sc); GNg::MultM33T(&m, &tp);
        GNg::Draw2DCircle(450, 600, 20, 0xFF60E030u, 1, 0, &m);
        GNg::sMAT33 bm; GNg::M33GetMove(&bm, 0.0f, -10.0f);
        GNg::Draw2DBezier(GNg::sVEC2(520, 700), GNg::sVEC2(540, 650), GNg::sVEC2(580, 650),
                          GNg::sVEC2(600, 700), 6, 0xFF3080E0u, 1, &bm);
    }

    // 行11：P3 径向/线性渐变 + 图案平铺
    GNg::Draw2DRadialGradient(60, 760, 0, 25, 0xFFE03030u, 0xFF3030E0u);
    {
        GNg::sGRAD_STOP h3[3] = {{0.0f, 0xFFE03030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
        GNg::Draw2DLinearGradient(140, 735, 100, 40, h3, 3, false);
        GNg::sGRAD_STOP v2[2] = {{0.0f, 0xFFFFFFFFu}, {1.0f, 0xFF000000u}};
        GNg::Draw2DLinearGradient(260, 735, 40, 60, v2, 2, true);
    }
    if (!gCheckerReady) {
        // 8×8 棋盘（4px 格）：TL/BR 白、TR/BL 黑；REPEAT wrap 供平铺
        unsigned char cd[8 * 8 * 4];
        for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
            bool white = ((x < 4) == (y < 4));
            unsigned char v = white ? 0xE0 : 0x20;
            int i = (y * 8 + x) * 4;
            cd[i] = v; cd[i + 1] = v; cd[i + 2] = v; cd[i + 3] = 0xFF;
        }
        // ImageLoadFromMem 要 PNG 编码；裸 RGBA 走 CreateEmptyToData+DataFill，
        // wrap 字段在创建前设 REPEAT（sampler 创建时读取）
        gChecker.vkWrapU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        gChecker.vkWrapV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        gChecker.CreateEmptyToData(8, 8, 1, GNg::CR_RGBA, 1, false, false);
        gChecker.DataFill(cd, GNg::CR_RGBA, 8, 8, 0, 0, nullptr, false);
        gCheckerReady = true;
    }
    GNg::Draw2DTile(&gChecker, 330, 735, 80, 40, 5.0f, 2.5f); // 16px 周期

    // 行12：内盘径向（innerR=10 内纯黄，10..25 黄→紫）
    GNg::Draw2DRadialGradient(60, 830, 10, 25, 0xFFE0E030u, 0xFF8030E0u);

    // P6：路径动画标记（直线样条 (400,830)→(500,830)，100ms，每帧 16ms）
    if (!gPathReady) {
        GNg::sVEC2 pp[2] = {GNg::sVEC2(400, 830), GNg::sVEC2(500, 830)};
        gPathAnim.Init(pp, 2, 100.0f);
        gPathReady = true;
    }
    gPathAnim.UpdateRun(16);
    {
        GNg::sVEC2 pos;
        if (gPathAnim.PosGet(pos)) GNg::Draw2DCircle(pos.x, pos.y, 6, 0xFF30E0E0u);
    }
    // P6：状态机驱动绘制决策（idle 绿 / run 红；第 2 帧起参数置 1 触发切换）
    if (!gSmReady) {
        gSmIdle.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        gSmRun.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        gSmIdleId = gSm.AddState("idle", &gSmIdle, true);
        gSmRunId = gSm.AddState("run", &gSmRun, true);
        gSm.AddTransition(gSmIdleId, gSmRunId, 1, GN3d::eANIM_CMP_GT, 0.5f);
        gSm.SetInitial(gSmIdleId);
        gSm.Start();
        gSmReady = true;
    }
    gSmParams.Set(1, 1.0f);
    gSm.Update(16, gSmParams);
    {
        unsigned int c = (gSm.CurrentState() == gSmRunId) ? 0xFFE03030u : 0xFF30E030u;
        GNg::ImageDraw(0, 540, 820, 40, 40, c, 0, 1);
    }

    // 行13：P4 stencil 剪裁（每段 push→画→pop，验证恢复）
    GNg::ClipPath2DPushCircle(60, 920, 25);
    GNg::ImageDraw(0, 20, 880, 80, 80, 0xFF30E060u, 0, 1);
    GNg::ClipPath2DPop();
    GNg::ImageDraw(0, 140, 880, 40, 40, 0xFFE03030u, 0, 1); // pop 后应可见
    GNg::ClipPath2DPushRoundRect(200, 880, 80, 60, 15);
    GNg::ImageDraw(0, 195, 875, 90, 70, 0xFFE08030u, 0, 1);
    GNg::ClipPath2DPop();
    {
        GNg::sVEC2 tri[3] = {GNg::sVEC2(320, 880), GNg::sVEC2(400, 880), GNg::sVEC2(360, 940)};
        GNg::ClipPath2DPush(tri, 3);
        GNg::ImageDraw(0, 315, 875, 90, 70, 0xFF30E0E0u, 0, 1);
        GNg::ClipPath2DPop();
    }
    // 行14：嵌套求交（A∩B）→ pop 恢复 A → 重画验证
    GNg::ClipPath2DPushCircle(480, 990, 30);
    GNg::ClipPath2DPushCircle(510, 990, 30);
    GNg::ImageDraw(0, 440, 950, 120, 80, 0xFFE0E030u, 0, 1);
    GNg::ClipPath2DPop(); // 剩 A 层
    GNg::ImageDraw(0, 440, 1000, 60, 30, 0xFFE030E0u, 0, 1); // A-only 区 (465,1015) 应可见
    GNg::ClipPath2DPop();

    // 行15：P5 BeginRender 三参（isnew LOAD/CLEAR + msaa resolve）
    {
        static GNg::sIMAGE rtA, rtM4, rtM1;
        if (!rtA.vkImage) rtA.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
        rtA.BeginRender(0, false, true);
        GNg::ImageDraw(0, 0, 0, 32, 32, 0xFFE03030u, 0, 1);
        rtA.EndRender();
        rtA.BeginRender(0, false, false); // LOAD：应保留红
        rtA.EndRender();
        GNg::ImageDraw(&rtA, 20, 1060, 32, 32, 0xFFFFFFFFu, 0, 1);
        rtA.BeginRender(0, false, true); // CLEAR：透明
        rtA.EndRender();
        GNg::ImageDraw(&rtA, 80, 1060, 32, 32, 0xFFFFFFFFu, 0, 1);
        // msaa：三角形 (0,0),(64,0),(0,64)，边缘 x+y=64 恰过像素中心 (32.5,31.5)
        if (!rtM4.vkImage) rtM4.CreateEmptyToData(64, 64, 1, GNg::CR_RGBA, 1, false, false);
        if (!rtM1.vkImage) rtM1.CreateEmptyToData(64, 64, 1, GNg::CR_RGBA, 1, false, false);
        float vt[8] = {0, 0, 64, 0, 0, 64, 0, 64};
        rtM4.BeginRender(4, false, true);
        GNg::ImageDraw4P(0, vt, 0xFF30E030u, 0, 1, 0, 0, 1, 1);
        rtM4.EndRender();
        GNg::ImageDraw(&rtM4, 160, 1060, 64, 64, 0xFFFFFFFFu, 0, 1);
        rtM1.BeginRender(1, false, true);
        GNg::ImageDraw4P(0, vt, 0xFF30E030u, 0, 1, 0, 0, 1, 1);
        rtM1.EndRender();
        GNg::ImageDraw(&rtM1, 260, 1060, 64, 64, 0xFFFFFFFFu, 0, 1);
    }
    // 行15/16：图层合成（mix → 层序交换 → 隐藏层）
    {
        static GNg::cLAYER2D lay1, lay2;
        static GNg::cLAYER2D_STACK stack;
        static bool layReady = false;
        if (!layReady) {
            lay1.Begin(40, 40); GNg::ImageDraw(0, 0, 0, 40, 40, 0xFFE03030u, 0, 1); lay1.End();
            lay2.Begin(40, 40); GNg::ImageDraw(0, 0, 0, 40, 40, 0xFF30E030u, 0, 1); lay2.End();
            lay2.aOpacity = 0.5f;
            stack.Add(&lay1); stack.Add(&lay2);
            layReady = true;
        }
        // 每帧归一化层序与可见性（静态对象跨帧残留会污染下一帧）
        if (stack.At(0) != &lay1) stack.MoveOrder(0, 1);
        lay2.aVisible = true;
        lay1.aX = 400; lay1.aY = 1060; lay2.aX = 400; lay2.aY = 1060;
        stack.DrawComposite(); // mix：[红,绿0.5] → 混合
        stack.MoveOrder(1, 0); // → [绿0.5,红]
        lay1.aX = 500; lay2.aX = 500;
        stack.DrawComposite(); // 不透明红在上
        lay2.aVisible = false;
        lay1.aX = 560; lay1.aY = 1120; lay2.aX = 560; lay2.aY = 1120;
        stack.DrawComposite(); // 隐藏层不参与
    }

    // 行17：P7 screen/darken 混合 + TextDraw（默认字体回退）
    GNg::ImageDraw(0, 20, 1220, 40, 40, 0xFF808080u, 0, 1);
    GNg::ImageDraw(0, 20, 1220, 40, 40, 0xFF808080u, 0, 9);  // screen
    GNg::ImageDraw(0, 80, 1220, 40, 40, 0xFFC0C0C0u, 0, 1);
    GNg::ImageDraw(0, 80, 1220, 40, 40, 0xFF606060u, 0, 6);  // darken
    GNg::TextDraw(nullptr, "TXT", 160, 1220, 80, 30);

    // P7 DitherBlur：左白右黑边缘图，blur=4 模糊边缘；平灰 dither=1 抖动
    if (!gEdgeReady) {
        unsigned char ed[16 * 16 * 4];
        for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
            unsigned char v = (x < 8) ? 0xFF : 0x00;
            int i = (y * 16 + x) * 4;
            ed[i] = v; ed[i+1] = v; ed[i+2] = v; ed[i+3] = 0xFF;
        }
        gEdge.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
        gEdge.DataFill(ed, GNg::CR_RGBA, 16, 16, 0, 0, nullptr, false);
        gEdgeReady = true;
    }
    GNg::ImageDrawDitherBlur(&gEdge, 300, 1220, 32, 32, 0xFFFFFFFFu, 0, 1, 4, 0.0f);
    GNg::ImageDrawDitherBlur(nullptr, 360, 1220, 32, 32, 0xFF808080u, 0, 1, 0, 1.0f);

    // 行18：6 种可分离混合（反馈环）base 0x40 + overlay 0xC0
    {
        int sx[6] = {20, 80, 140, 200, 260, 320};
        unsigned short modes[6] = {3, 12, 13, 4, 7, 10}; // soft hard dodge screen burn excl
        for (int i = 0; i < 6; ++i) {
            GNg::ImageDraw(0, sx[i], 1290, 40, 40, 0xFF404040u, 0, 1);
            GNg::ImageDraw(0, sx[i], 1290, 40, 40, 0xFFC0C0C0u, 0, modes[i]);
        }
    }

    // ── canvas-c0-c7 C0 画布骨架站点（additive）：只在帧0/帧1 运行；帧2=golden 基线帧逐字节不变 ──
    if (gCanvasFrame == 0) canvasGuardSites();
    else if (gCanvasFrame == 1) canvasPixelSites();
    ++gCanvasFrame;

    // ── canvas-c0-c7 C1 站点调度（additive，c0 上行零改动）：gCanvasFrame 已自增，
    //    ==1 即刚完成帧0 调度（行为站点），==4 即帧3（C1 独立像素帧，与 c0 帧1 无关）──
    if (gCanvasFrame == 1) canvasStateSites();
    if (gCanvasFrame == 4) canvasStatePixelSites();

    // ── canvas-c0-c7 C2 站点调度（additive，c0/c1 上行零改动）：==1 帧0 行为站点，
    //    ==5 帧4 填充像素帧，==6 帧5 描边像素帧（gCanvasFrame 已自增）──
    if (gCanvasFrame == 1) canvasPathSites();
    if (gCanvasFrame == 5) canvasPathFillPixelSites();
    if (gCanvasFrame == 6) canvasStrokePixelSites();

    // ── canvas-c0-c7 C3 站点调度（additive，c0/c1/c2 上行零改动）：==1 帧0 样式行为站点，
    //    ==7 帧6 样式像素帧（gCanvasFrame 已自增）──
    if (gCanvasFrame == 1) canvasStyleSites();
    if (gCanvasFrame == 7) canvasStylePixelSites();

    // ── canvas-c0-c7 C4a 站点调度（additive）：==1 帧0 行为站点，==8 帧7 独立像素帧 ──
    if (gCanvasFrame == 1) canvasClipSites();
    if (gCanvasFrame == 8) canvasC4aPixelSites();

    // ── canvas-c0-c7 C4b 站点调度（additive）：==1 帧0 行为站点，==9 帧8 独立像素帧 ──
    if (gCanvasFrame == 1) canvasC4bSites();
    if (gCanvasFrame == 9) canvasC4bPixelSites();

    // ── canvas-c0-c7 C5 站点调度（additive）：==1 帧0 行为站点，==10 帧9 独立像素帧 ──
    if (gCanvasFrame == 1) canvasImageTextSites();
    if (gCanvasFrame == 10) canvasImageTextPixelSites();

    // ── canvas-c0-c7 C6 站点调度（additive）：==1 帧0 离屏层行为站点，==11 帧10 独立像素帧 ──
    if (gCanvasFrame == 1) canvasLayerSites();
    if (gCanvasFrame == 11) canvasLayerPixelSites();

    // ── canvas-c0-c7 C7 站点调度（additive）：==1 帧0 场景钩子行为站点，==12 帧11 独立像素帧 ──
    if (gCanvasFrame == 1) canvasSceneSites();
    if (gCanvasFrame == 12) canvasScenePixelSites();
} // AppDisplay2D

} // extern "C"

int main(int argc, char **argv) {
    if (argc > 1) gWidth = std::atoi(argv[1]);
    if (argc > 2) gHeight = std::atoi(argv[2]);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    const bool ok = GN_StartRunHeadless((short)gWidth, (short)gHeight, 12, onFrame); // C7 新独立像素帧11（帧0..10 路径不变；帧数行为唯一既有行改动）
    if (!ok) report("d2d.init", false, "GN_StartRunHeadless 初始化失败");
    std::printf("---- DRAW2D CHECK SUMMARY: pass=%d fail=%d ----\n", gPass, gFailures);
    return gFailures == 0 ? 0 : 1;
}
