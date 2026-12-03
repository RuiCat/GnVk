#ifndef _GN_2DLAYER_H_
#define _GN_2DLAYER_H_
// GN_2Dlayer.h — 2D 图层合成（2D_LIBRARY_PLAN P5，L2）。
//
// cLAYER2D = 离屏目标（sIMAGE RT）+ 不透明度 + 混合 + 可见性 + 位置；
// Begin/End 包裹离屏绘制（走 BeginRender，isnew=true 清空），Draw 把层纹理按
// opacity/blend 画进当前 2D pass。cLAYER2D_STACK 按序合成（层序可移动）。
// 纯 CPU 编排 + 既有 2D API，零 GN_Vk 直引。
#include "containers/baseTypes.h"
#include "GN_ImageTypes.h" // sIMAGE

#include <vector>

namespace GNg {

class GN_API cLAYER2D {
  public:
    sIMAGE aTarget;      // 离屏目标（拥有）
    float aOpacity;      // 0..1（Draw 时乘入颜色 alpha）
    unsigned short aBlend; // eBLEND_MODE
    bool aVisible;
    int aX, aY;          // 合成到主帧的位置
    cLAYER2D();
    //开始离屏绘制(宽, 高, msaa 采样 1/2/4)返回是否成功；目标按需创建
    bool Begin(int w, int h, int msaa = 1);
    void End(); //结束离屏绘制（切回主 pass）
    void Draw(); //把本层画进当前 pass（不可见/未初始化时 no-op）
    bool Ready() const; //目标已创建
};

class GN_API cLAYER2D_STACK {
  public:
    void Add(cLAYER2D *layer);    //追加（非拥有，生命周期归调用方）
    void Remove(cLAYER2D *layer);
    bool MoveOrder(int from, int to); //层序移动（越界拒绝）
    int Count() const;
    cLAYER2D *At(int i);
    void DrawComposite(); //按序画可见层
  private:
    std::vector<cLAYER2D *> aLayers;
};

}; // namespace GNg
#endif // _GN_2DLAYER_H_
