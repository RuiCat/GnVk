// tests/draw2dCheck/draw2dCheck.h — draw2dCheck 共享 harness 头（harness 拆分，move-only 重组）
//
// 职责：声明 main.cpp（harness 核心：globals 定义 + 渲染驱动 AppDisplay2D + onFrame 帧调度 + main）
// 与 sites_*.cpp（逐阶段站点）共享的 harness 全局量、report/px/sum3 助手与各站点函数。
// 本头只声明不定义，不新增任何行为；定义落 main.cpp（全局量/助手）与各 sites_*.cpp（站点函数）。
// 站点纪律：帧2=golden 基线帧（逐字节不变）；c0 帧0/1、c1 帧0/3、c2 帧0/4/5 各自独立帧。
#ifndef DRAW2D_CHECK_H
#define DRAW2D_CHECK_H

#include <GN.h>
#include "GN_2Dpath.h"
#include "GN_AnimStateMachine2D.h"

#include <cstdint>

// ── harness 全局量（定义在 main.cpp）──
extern int gWidth;
extern int gHeight; // P7 可分离混合行扩展（原 1320）
extern int gFailures;
extern int gPass;

extern GNg::sIMAGE gTex; // 8×8 纯红纹理（纹理采样站点）
extern bool gTexReady;
extern GNg::sIMAGE gChecker; // 8×8 棋盘 REPEAT wrap（平铺站点）
extern bool gCheckerReady;
extern GNg::sIMAGE gEdge; // 16×16 左白右黑（模糊边缘站点）
extern bool gEdgeReady;
// P6：路径动画 + 状态机（跨帧存活）
extern GNg::cPATH_ANIM2D gPathAnim;
extern bool gPathReady;
extern GNg::cFRAME_RC gSmIdle, gSmRun;
extern GNg::cANIM_STATE_MACHINE2D gSm;
extern GN3d::sANIM_PARAMS gSmParams;
extern uint16_t gSmIdleId, gSmRunId;
extern bool gSmReady;

// ── canvas-c0-c7 C0：画布骨架站点（additive；只在帧0/帧1 运行，golden 基线帧=帧2 逐字节不变）──
extern GNg::sIMAGE gCanvasRt;   // 离屏画布目标 48×48（帧1 像素站点）
extern bool gCanvasRtReady;
extern GNg::sIMAGE gGuardRt;    // 漏 End 守卫站点用离屏目标 32×32（帧0）
extern bool gGuardRtReady;
extern int gCanvasFrame;    // AppDisplay2D 调用计数（=帧号）

// ── harness 助手（定义在 main.cpp）──
// 报告一个站点结果并累计 pass/fail（进程退出码=失败站点数）。
void report(const char *name, bool ok, const char *detail);
// 取回读帧 (x,y) 处 RGBA 像素指针。
const unsigned char *px(const unsigned char *rgba, int w, int x, int y);
// 像素前三通道和（亮度粗判据）。
int sum3(const unsigned char *p);

// ── 帧调度：逐阶段站点函数（定义在 sites_*.cpp，由 main.cpp 的 onFrame/AppDisplay2D 按帧号调用）──
void goldenFrameSites();         // 帧2：98 旧站点 + 全帧 sha256 基线（sites_golden.cpp）
void canvasGuardSites();         // C0 帧0 行为站点（sites_c0.cpp）
void canvasPixelSites();         // C0 帧1 像素站点绘制（sites_c0.cpp）
void canvasPixelCheck();         // C0 帧1 独立 grab 断言（sites_c0.cpp）
void canvasStateSites();         // C1 帧0 行为站点（sites_c1.cpp）
void canvasStatePixelSites();    // C1 帧3 像素站点绘制（sites_c1.cpp）
void canvasStatePixelCheck();    // C1 帧3 独立 grab 断言（sites_c1.cpp）
void canvasPathSites();          // C2 帧0 行为站点（sites_c2.cpp）
void canvasPathFillPixelSites(); // C2 帧4 填充像素站点绘制（sites_c2.cpp）
void canvasPathFillPixelCheck(); // C2 帧4 独立 grab 断言（sites_c2.cpp）
void canvasStrokePixelSites();   // C2 帧5 描边像素站点绘制（sites_c2.cpp）
void canvasStrokePixelCheck();   // C2 帧5 独立 grab 断言（sites_c2.cpp）
void canvasStyleSites();         // C3 帧0 样式行为站点（sites_c3.cpp）
void canvasStylePixelSites();    // C3 帧6 样式像素站点绘制（sites_c3.cpp）
void canvasStylePixelCheck();    // C3 帧6 独立 grab 断言（sites_c3.cpp）
void canvasClipSites();          // C4a 帧0 行为站点（sites_c4a.cpp）
void canvasC4aPixelSites();      // C4a 帧7 像素站点绘制（sites_c4a.cpp）
void canvasC4aPixelCheck();      // C4a 帧7 独立 grab 断言（sites_c4a.cpp）
void canvasC4bSites();           // C4b 帧0 剪裁/合成行为站点（sites_c4b.cpp）
void canvasC4bPixelSites();      // C4b 帧8 像素站点绘制（sites_c4b.cpp）
void canvasC4bPixelCheck();      // C4b 帧8 独立 grab 断言（sites_c4b.cpp）
void canvasImageTextSites();     // C5 帧0 图像/文本行为站点（sites_c5.cpp）
void canvasImageTextPixelSites();// C5 帧9 像素站点绘制（sites_c5.cpp）
void canvasImageTextPixelCheck();// C5 帧9 独立 grab 断言（sites_c5.cpp）
void canvasLayerSites();         // C6 帧0 离屏↔cLAYER2D 行为站点（sites_c6.cpp）
void canvasLayerPixelSites();    // C6 帧10 像素站点绘制（sites_c6.cpp）
void canvasLayerPixelCheck();    // C6 帧10 独立 grab 断言（sites_c6.cpp）
void canvasSceneSites();         // C7 帧0 场景画布扩展钩子行为站点（sites_c7.cpp）
void canvasScenePixelSites();    // C7 帧11 像素站点绘制（sites_c7.cpp）
void canvasScenePixelCheck();    // C7 帧11 独立 grab 断言（sites_c7.cpp）

#endif // DRAW2D_CHECK_H
