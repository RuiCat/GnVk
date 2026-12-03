#ifndef CANVAS_SHOWCASE_H
#define CANVAS_SHOWCASE_H
// canvas-showcase — canvas-c0-c7 C7 演示（examples/ 业务层，只 include 公共头 <GN.h>）。
//
// 职责：headless 渲染 6 段时间线（路径/渐变/剪裁/合成/离屏层/动画），每段 2s、720p、30fps；
// 画面内容由「保留式 cOBJ2D + cOBJ2D_CANVAS_DRAW 扩展」在场景绘制遍历中经 C7 钩子用画布
// 绘制（K3/U4），动画段由库 P6（cPATH_ANIM2D 样条+缓动、SampleSpline2D、EaseValue）驱动。
// 画布本身不带时间轴：时间由本演示的帧号推导后作参数传入（C7 边界）。
// 逐帧 PNG 由 main.cpp 的 GN_StartRunHeadless frame_proc + GN_GrabFrame 抓取，ffmpeg 编码
// 由外部命令完成（见 tests/README.md 的复算命令）。
#include <GN.h>

namespace showcase {

constexpr int VIEW_W = 1280; // 720p 输出
constexpr int VIEW_H = 720;
constexpr int FPS = 30;
constexpr int SEGMENT_COUNT = 6;
constexpr int SEGMENT_FRAMES = 60;                        // 每段 2s × 30fps
constexpr int FRAME_COUNT = SEGMENT_COUNT * SEGMENT_FRAMES; // 360 帧 / 12s

// 单帧上下文（时间轴归演示，不归画布；段内时间=段内秒，全局时间=全局秒）。
struct sFrameContext {
    int aFrame = 0;
    int aSegment = 0;
    float aSegmentTime = 0.0f; // 0..SEGMENT_FRAMES/FPS
    float aGlobalTime = 0.0f;  // 0..FRAME_COUNT/FPS
};

// 段分发（6 段各在自己文件实现，showcaseHook.cpp 按 ctx.aSegment 分发）。
void drawSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx);
// 段5 离屏层：屏幕画布会话之前把内容画进 cLAYER2D（内部开关画布层会话）。
void prepareLayers(const sFrameContext &ctx);
// 演示帧入口：构建保留式场景 + 驱动 C7 钩子（AppDisplay2D 每帧调用一次）。
void frameDraw(int frameIndex);

} // namespace showcase
#endif // CANVAS_SHOWCASE_H
