#ifndef _GN_2DPATH_H_
#define _GN_2DPATH_H_
// GN_2Dpath.h — 2D 样条路径与路径动画（2D_LIBRARY_PLAN P6，L2）。
//
// 与 3D 样条构建器（GN_Gizmo）不复用：维度/依赖方向不同。本层纯 CPU 几何 + 时间驱动，
// 零渲染零 GN_Vk；位置输出由调用方应用到 cFRAME/cOBJ2D（如 frame.zFrame_ts.x/y）。
#include "containers/baseTypes.h"
#include "GN_2Dmath.h" // sVEC2
#include "GN_Linear.h" // eEASE_TYPE

namespace GNg {

enum eSPLINE2D_MODE {
    eSPLINE2D_CATMULL_ROM = 0, // 穿过所有控制点（均匀参数化）
    eSPLINE2D_BEZIER           // 三次贝塞尔链：count = 3k+1，段间共享端点
};

//样条采样(控制点, 点数, 归一化进度 0..1, 位置输出, 是否闭合, 模式)返回是否成功
//Catmull-Rom 端点用镜像虚拟点；闭合时首尾相连。t 钳制 [0,1]。
GN_API bool SampleSpline2D(const sVEC2 *pts, int count, float t, sVEC2 &out,
                           bool closed = false, eSPLINE2D_MODE mode = eSPLINE2D_CATMULL_ROM);

//路径动画器：样条 + 时长 + 缓动 + 循环；UpdateRun 推进，PosGet 取位置。
//纯 CPU；调用方每帧把位置应用到目标（cFRAME 的 zFrame_ts 或 cOBJ2D 的 x/y）。
class GN_API cPATH_ANIM2D {
  public:
    cPATH_ANIM2D();
    //初始化(控制点, 点数, 时长毫秒, 闭合, 缓动, 样条模式, 循环)返回是否成功
    bool Init(const sVEC2 *pts, int count, float durationMs, bool closed = false,
              eEASE_TYPE ease = eEASE_LINEAR, eSPLINE2D_MODE mode = eSPLINE2D_CATMULL_ROM,
              bool loop = false);
    void UpdateRun(float dtMs); //推进(帧间隔毫秒)；dt<=0 不推进
    bool PosGet(sVEC2 &out) const; //取当前位置（未初始化返回 false）
    float Progress() const; //缓动前归一化进度 0..1
    bool Done() const; //非循环已播完
    void Restart(); //回到起点
    void SetLoop(bool loop);
  private:
    sVEC2 *aPts;
    int aCount;
    float aDuration, aTime;
    bool aClosed, aLoop, aReady;
    eEASE_TYPE aEase;
    eSPLINE2D_MODE aMode;
};

}; // namespace GNg
#endif // _GN_2DPATH_H_
