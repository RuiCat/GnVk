#ifndef _GN_CANVASPATH_H_
#define _GN_CANVASPATH_H_
// GN_CanvasPath.h — 2D 画布保留路径 cPATH2D（canvas-c0-c7 C2，L2）。
//
// 路径记录（路径空间，不应用矩阵）：MoveTo/LineTo/ArcTo/Arc/Bezier/Quadratic/
// Rect/RoundRect/Ellipse/Close/Clear。弧/椭圆/圆角在记录时转三次贝塞尔段
//（≤90°/段，k=4/3·tan(Δ/4) 标准近似），仿射变换对控制点精确。
// PathTransform(const sMAT33*) 纯函数（Q5）：返回变换副本，原路径逐位不变。
// PathFlatten：曲线自适应细分，与库 P1（GN_2Dprims.cpp）同口径：弦距 <0.5px、深度 ≤12。
// 消费方：GN_CanvasFill.cpp（带孔耳切填充）/ GN_CanvasStroke.cpp（垂直 quad 描边展开），
// 实现见 GN_CanvasPath.cpp。零 GN_Vk 直引；角度单位=度，0°=+x，屏幕 y 向下（库 P1 口径）。
#include "containers/baseTypes.h" // GN_API
#include "GN_2Dmath.h"            // sVEC2 / sMAT33
#include <vector>

namespace GNg {

// 填充规则（C2）：nonzero=绕数非零填充，evenodd=奇偶填充。
// 孔洞/岛按包含树分组处理（完全包含判定）；部分重叠轮廓的 evenodd XOR 需排列拆分，
// 本批按并集填充（如实登记边界，见 GN_CanvasFill.cpp 头注）。
enum eCANVAS_FILL_RULE {
    eCANVAS_FILL_NONZERO = 0,
    eCANVAS_FILL_EVENODD = 1
};

// 保留路径（L2）：轮廓 = 起点 + 段序列（直线/三次）+ 闭合标志。
// 值语义：可拷贝；PathTransform 返回副本（纯函数，Q5）。
class GN_API cPATH2D {
  public:
    // 细分轮廓（PathFlatten 输出）：折线 + 闭合标志（闭合边隐含，末点不重复首点）。
    struct sFLAT_CONTOUR {
        std::vector<sVEC2> aPts;
        bool aClosed = false;
    };

    cPATH2D() = default;
    // 起新轮廓于 (x,y)（当前点=(x,y)）。
    void PathMoveTo(float x, float y);
    // 自当前点连线；无开放轮廓时自当前点起新轮廓（无任何轮廓→起于 (x,y)）。
    void PathLineTo(float x, float y);
    // 切线弧（canvas arcTo 语义）：当前点→拐角 (x1,y1)→(x2,y2)，半径 radius；
    // 终点=切点 T1（非拐角）；退化（重合/共线/radius<=0）→ LineTo(x1,y1)。
    void PathArcTo(float x1, float y1, float x2, float y2, float radius);
    // 圆弧（度，0°=+x，屏幕 y 向下）；有开放轮廓→先直线连到弧起点；radius<=0 no-op。
    // ccw=true 逆时针（屏幕）；|扫掠|>=360 视为整圆并闭合轮廓。
    void PathArc(float cx, float cy, float radius, float startDeg, float endDeg, bool ccw = false);
    // 三次贝塞尔（自当前点）；无开放轮廓→起新轮廓于第一控制点。
    void PathBezier(float c1x, float c1y, float c2x, float c2y, float x, float y);
    // 二次贝塞尔（自当前点，升三次存储）；无开放轮廓→起新轮廓于控制点。
    void PathQuadratic(float cx, float cy, float x, float y);
    // 闭合矩形轮廓（独立于当前轮廓；当前点=(x,y)）。
    void PathRect(float x, float y, float w, float h);
    // 闭合圆角矩形（radius 钳制 min(w,h)/2，库 Draw2DRoundRect 同口径；<=0.5 走矩形）。
    void PathRoundRect(float x, float y, float w, float h, float radius);
    // 椭圆弧（rotationDeg=椭圆旋转；start/end/ccw 同 PathArc）；rx/ry<=0 no-op。
    void PathEllipse(float cx, float cy, float rx, float ry,
                     float rotationDeg = 0.0f, float startDeg = 0.0f, float endDeg = 360.0f, bool ccw = false);
    // 闭合当前轮廓（当前点=轮廓起点；后续 LineTo 自该点起新轮廓）。
    void PathClose();
    // 清空全部轮廓。
    void PathClear();
    // 纯函数变换（Q5）：返回全部记录点过 xf 的副本；nullptr=恒等副本；原路径不变。
    cPATH2D PathTransform(const sMAT33 *xf) const;
    bool PathEmpty() const;      // 无轮廓
    int PathContourCount() const; // 记录轮廓数
    // 细分：各轮廓折线追加到 out（曲线 0.5px 弦距细分；连续重复点去除，单点轮廓保留）。
    void PathFlatten(std::vector<sFLAT_CONTOUR> &out) const;

  private:
    // 段：aKind=0 直线（终点 aP[0]）；aKind=1 三次（控制点 aP[0..1]，终点 aP[2]）。
    struct sSEG {
        unsigned char aKind;
        sVEC2 aP[3];
    };
    struct sCONTOUR {
        sVEC2 aStart;
        std::vector<sSEG> aSegs;
        bool aClosed;
    };
    std::vector<sCONTOUR> aContours;
    // 记录助手（GN_CanvasPath.cpp）
    sVEC2 pathCurPoint() const;
    bool pathHasOpen() const;
    void pathNewContour(float x, float y);
    void pathEnsureOpen(float x, float y);
    void pathAddLine(float x, float y);
    void pathAddCubic(const sVEC2 &c1, const sVEC2 &c2, const sVEC2 &p3);
    void pathAddArc(float cx, float cy, float r, float startDeg, float sweepDeg);
    void pathAddEllipseArc(float cx, float cy, float rx, float ry, float rotRad, float startDeg, float sweepDeg);
};

}; // namespace GNg
#endif // _GN_CANVASPATH_H_