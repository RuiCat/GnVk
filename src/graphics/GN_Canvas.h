#ifndef _GN_CANVAS_H_
#define _GN_CANVAS_H_
// GN_Canvas.h — 2D 立即模式画布骨架（canvas-c0-c7 C0，L2）。
//
// cCANVAS2D = 既有 2D 公共面（GN_2Ddraw.h）之上的画布会话：CanvasBegin 校验活跃 2D
// pass 并可选切入离屏目标（sIMAGE::BeginRender）；CanvasEnd 离屏还原 activeRT/clip/
// 管线缓存（sIMAGE::EndRender，P5）、屏幕 no-op；CanvasClear 以 NULL 混合整幅覆盖当前目标。
// sCANVAS_SCOPE = RAII 守卫（构造 Begin 析构 End，参照 sFRAME_3D_SCOPE）。
// sCANVAS_STATE = 状态栈值快照（K4/C21 预留 style/clip/font/lineWidth/cap/join，C1+ 消费）。
// 边界：纯 CPU 编排 + 既有 2D API，零 GN_Vk 直引；路径/样式/状态栈逻辑归 C1+。
// always-on 守卫（D2/D8）：漏 End / 嵌套 Begin 在 release 构建同样生效，不依赖 GN_DEBUG。
#include "containers/baseTypes.h" // GN_API
#include "GN_ImageTypes.h"        // sIMAGE（含 RenderTargetGet 活跃 RT 查询）
#include "GN_2Dmath.h"            // sMAT33 / sRECT
#include "GN_2Dtype.h"            // eBLEND_MODE（C1 CanvasSetBlend，additive）
#include "GN_2Ddraw.h"             // sGRAD_STOP（C3 样式色标，additive）
#include "GN_CanvasPath.h"         // cPATH2D / eCANVAS_FILL_RULE（C2 路径填充/描边，additive）

namespace GNg {

// ── C3 渐变/图案样式（canvas-c0-c7 C3，K1；additive，c0/c1/c2 行零改动）──
// 样式类型（15-interface-draft sCANVAS_STYLE）：纯色 / 线性多色标 / 径向多色标 / 图案平铺。
// 消费库 P3：Draw2DLinearGradient（多色标线性条带）、ImageDraw4PColor（任意四顶点+逐顶点色，
// 径向环带基元）、Draw2DTile（平铺，需图像 wrap=REPEAT）。零 GN_Vk 直引。
enum eCANVAS_STYLE_TYPE {
    eCANVAS_STYLE_SOLID = 0,   // 纯色：既有 quad 顶点色
    eCANVAS_STYLE_LINEAR = 1,  // 线性多色标：库条带（轴对齐）/ 画布侧色标条带（任意方向）
    eCANVAS_STYLE_RADIAL = 2,  // 径向多色标：画布侧环带细分（库双色版不够，C20/G-C）
    eCANVAS_STYLE_PATTERN = 3  // 图案平铺：图像 + 周期（repeat=REPEAT / no-repeat=单幅拉伸）
};

// 样式值对象（可复用可比较，值语义）：按值拷入状态、绘制时按值传给底层（Q5）。
// 色标容量固定 STOP_MAX；非单调色标 / 色标不足 / 缺图案图像 / 径向半径非法由
// CanvasSetFillStyle/SetStrokeStyle 拒绝（C20 退化语义：GN_LogErr + 守卫计数，不静默画错）。
struct GN_API sCANVAS_STYLE {
    static constexpr int STOP_MAX = 8;         // 色标数组容量（超出拒绝）
    unsigned char aType = eCANVAS_STYLE_SOLID; // eCANVAS_STYLE_TYPE
    unsigned int aColor = 0xFFFFFFFFu;         // 纯色色值 / 图案调制色（0xAARRGGBB）
    sGRAD_STOP aStops[STOP_MAX] = {};          // 色标（pos 单调不减；linear/radial ≥2 有效）
    int aStopCount = 0;                        // 有效色标数（0=未设）
    sIMAGE *aImage = nullptr;                  // 图案图像（非拥有；wrap=REPEAT 才平铺）
    float aTileW = 0.0f;                       // 平铺周期（局部单位；<=0 取图像宽/高）
    float aTileH = 0.0f;
    bool aRepeat = true;                       // true=按周期平铺；false=单幅拉伸（UV 0..1）
    float aAngle = 0.0f;                       // 线性方向角（度；0=+x 水平，90=+y 垂直）
    float aCenterX = 0.5f;                     // 径向圆心（相对绘制矩形/路径包围盒的比例）
    float aCenterY = 0.5f;
    float aInnerR = 0.0f;                      // 径向内半径（局部单位；内盘纯色）
    float aOuterR = 80.0f;                     // 径向外半径（局部单位）
    int aSegments = 0;                         // 径向分段（0=按外半径自动，钳制 8..128）

    // 值对象比较：字段逐一比较（float 用 !(a==b) 使 NaN 判不等；锁 Save/Restore 逐位还原）。
    bool operator==(const sCANVAS_STYLE &o) const {
        if (aType != o.aType || aColor != o.aColor || aStopCount != o.aStopCount ||
            aImage != o.aImage || aRepeat != o.aRepeat || aSegments != o.aSegments) return false;
        if (!(aTileW == o.aTileW) || !(aTileH == o.aTileH) || !(aAngle == o.aAngle) ||
            !(aCenterX == o.aCenterX) || !(aCenterY == o.aCenterY) ||
            !(aInnerR == o.aInnerR) || !(aOuterR == o.aOuterR)) return false;
        for (int i = 0; i < STOP_MAX; ++i)
            if (!(aStops[i].pos == o.aStops[i].pos) || aStops[i].color != o.aStops[i].color) return false;
        return true;
    }
    bool operator!=(const sCANVAS_STYLE &o) const { return !(*this == o); }
};

// 状态栈值快照（K4）：C1 Save/Restore 按值压/弹栈（Q5 状态按值传底层）。
// C0 只预留字段与默认值：style 为纯色占位（C3 接 sCANVAS_STYLE 值对象）；
// font 为 void* 占位（C5 接 cTEXT_ART，避免依赖 GN_USING_UTILITY_LIB 头）。
struct GN_API sCANVAS_STATE {
    sMAT33 aTransform = sMAT33(true);        // 当前仿射矩阵（默认单位阵）
    float aGlobalAlpha = 1.0f;               // 全局不透明度 0..1
    unsigned short aBlend = 1;               // eBLEND_MODE（默认 NORMAL）
    sRECT aClipRect = sRECT(0, 0, 0, 0);     // C4b 剪裁矩形预留
    bool aHasClip = false;                   // C4b 是否启用剪裁
    unsigned int aFillColor = 0xFFFFFFFFu;   // C3 填充样式预留（纯色占位）
    unsigned int aStrokeColor = 0xFFFFFFFFu; // C3 描边样式预留（纯色占位）
    void *aFont = nullptr;                   // C5 字体预留（cTEXT_ART*）
    float aLineWidth = 1.0f;                 // C2 描边宽度（屏幕像素，不随矩阵缩放）
    unsigned char aLineCap = 0;              // C2 端点样式预留（0=butt）
    unsigned char aLineJoin = 0;             // C2 拐角样式预留（0=miter）
    // C3 样式（append 保持 c0/c1/c2 既有字段布局前缀不变）：CanvasSetFillStyle/
    // SetStrokeStyle 按值写入；4 参 CanvasFillRect/CanvasStrokeRect 与 CanvasFillStyle 消费。
    sCANVAS_STYLE aFillStyle;   // 填充样式（默认纯色白）
    sCANVAS_STYLE aStrokeStyle; // 描边样式（默认纯色白）
};

// C2 共用：globalAlpha 折入颜色 alpha 字节（0xAARRGGBB，与 C1 canvasApplyAlpha 同口径；
// inline 共享零新增强导出。C1 既有匿名空间副本零改动，后续批可收敛）。
inline unsigned int canvasFoldAlpha(unsigned int color, float alpha) {
    const unsigned int srcA = (color >> 24) & 0xFFu;
    unsigned int a = (unsigned int)(srcA * alpha + 0.5f);
    if (a > 255u) a = 255u;
    return (color & 0x00FFFFFFu) | (a << 24);
}

// 画布会话（C0 骨架）：同一时刻进程内至多一个活跃画布（嵌套 Begin 拒绝，C18）。
class GN_API cCANVAS2D {
  public:
    // 状态栈深度上限（K4）：溢出 always-on 守卫拒绝、不 OOB（C1 Save 消费）
    static constexpr int STATE_STACK_MAX = 32;

    cCANVAS2D();
    // always-on 漏 End 守卫（D2/D8）：析构仍 active → GN_LogErr + 计数 + 强制 End 还原。
    // 不依赖 GN_DEBUG/NDEBUG；计数经 CanvasGuardViolations() 查询（验收断言用）。
    ~cCANVAS2D();
    cCANVAS2D(const cCANVAS2D &) = delete;
    cCANVAS2D &operator=(const cCANVAS2D &) = delete;

    //开始画布会话(目标图像；nullptr=屏幕当前 2D pass)。校验活跃 2D pass（ViewCur）；
    //target 非空走 sIMAGE::BeginRender(0,false,true) 离屏 CLEAR。嵌套 Begin 拒绝
    //（本画布已活跃 / 其它画布活跃 / 引擎已在 RT 趟，C18）：GN_LogErr + return false。
    bool CanvasBegin(sIMAGE *target = nullptr);
    //结束画布会话：离屏走 sIMAGE::EndRender 还原 activeRT/clip/管线缓存（P5）；
    //屏幕 no-op。未活跃时幂等 no-op 返回 false。
    bool CanvasEnd();
    //以 NULL 混合整幅覆盖当前目标为 color(0xAARRGGBB，与 ImageDraw 同口径)；未活跃告警 no-op。
    void CanvasClear(unsigned int color);
    bool CanvasActive() const;    // 会话是否活跃
    sIMAGE *CanvasTarget() const; // 当前目标（nullptr=屏幕；非拥有）
    // always-on 漏 End 守卫累计触发次数（进程级；验收断言用）
    static unsigned int CanvasGuardViolations();

    // ── C1 状态栈 + 纯色绘制（canvas-c0-c7 C1，K4；additive，c0 骨架零改动）──
    // 压当前状态按值入栈（含 C21 预留字段）。溢出（depth==STATE_STACK_MAX）always-on
    // 守卫：GN_LogErr + CanvasStateGuardViolations 计数 + return，不 OOB（C15/D2/D8）。
    void CanvasSave();
    // 弹栈逐位还原当前状态（嵌套 parity）；空栈 no-op+告警+计数。未活跃告警 no-op。
    void CanvasRestore();
    // 设当前矩阵（按值拷入状态，Q5；nullptr=单位阵，K1）。
    void CanvasSetTransform(const sMAT33 *xf);
    // 复合当前矩阵：MultM33T(当前,xf)=当前先 xf 后（GN_2Dmath.h:919）；nullptr=no-op。
    void CanvasTransform(const sMAT33 *xf);
    // 全局不透明度（钳制 0..1；绘制时折入颜色 alpha 字节，走既有 color 参数）。
    void CanvasSetGlobalAlpha(float alpha);
    // 混合模式（存储，绘制走既有 blendmode 参数；反馈环模式 xf 支持归 c4a/K2）。
    void CanvasSetBlend(eBLEND_MODE blend);
    // 描边宽度（屏幕像素，不随矩阵缩放；<=0 绘制 no-op）。
    void CanvasSetLineWidth(float width);
    // 端点样式（0=butt 1=round 2=square；C2 消费，C1 仅存储）。
    void CanvasSetLineCap(unsigned char cap);
    // 拐角样式（0=miter 1=round 2=bevel；C2 消费，C1 仅存储）。
    void CanvasSetLineJoin(unsigned char join);
    // 纯色矩形（0xAARRGGBB）：ImageDraw xf 重载（GN_2Ddraw.h:93），当前状态矩阵传值。
    void CanvasFillRect(int x, int y, int w, int h, unsigned int color);
    // 纯色矩形边框：四边走 Draw2DLine（居中、屏幕像素宽）；角部 joins 归 C2。
    void CanvasStrokeRect(int x, int y, int w, int h, unsigned int color);
    // 纯色直线：端点过当前状态矩阵（CPU 传值），宽屏幕像素；退化线段 no-op。
    void CanvasDrawLine(float x1, float y1, float x2, float y2, unsigned int color);
    // 当前状态只读视图（验收逐位比对用；引用有效期至下次状态变更）。
    const sCANVAS_STATE &CanvasState() const;
    // C1 状态守卫累计触发次数（溢出 Save + 空栈 Restore；进程级，验收断言用）。
    static unsigned int CanvasStateGuardViolations();

    // ── C2 路径填充/描边（canvas-c0-c7 C2，K1；additive，c0/c1 行零改动）──
    // 实现：GN_CanvasPath.h/GN_CanvasPath.cpp（cPATH2D 保留路径）、GN_CanvasFill.cpp
    //（带孔耳切填充，U3）、GN_CanvasStroke.cpp（垂直 quad 描边展开，9 组合 cap/join）。
    // 填充色（0xAARRGGBB；消费 C0 预留 aFillColor，C3 接 sCANVAS_STYLE 值对象）。
    void CanvasSetFillColor(unsigned int color);
    // 描边色（0xAARRGGBB；消费 C0 预留 aStrokeColor，C3 接 sCANVAS_STYLE）。
    void CanvasSetStrokeColor(unsigned int color);
    // 路径填充：nonzero/evenodd 按包含树分组（孔洞/岛）；无孔轮廓消费库 P1 Draw2DPolygon，
    // 有孔走 bridge edges 耳切（mapbox 公开算法移植）→ 既有批；矩阵/alpha/blend 按值传（Q5）。
    // 未活跃告警 no-op；空路径 no-op。部分重叠 evenodd XOR 边界见 GN_CanvasFill.cpp 头注。
    void CanvasFill(const cPATH2D &path, eCANVAS_FILL_RULE rule = eCANVAS_FILL_NONZERO);
    // 路径描边：线宽屏幕像素不随矩阵缩放；cap 0=butt 1=round 2=square ×
    // join 0=miter 1=round 2=bevel 全 9 组合；端点 CPU 过矩阵（Draw2DLine 无 xf 重载）。
    // 未活跃告警 no-op；lineWidth<=0 no-op。
    void CanvasStroke(const cPATH2D &path);

    // ── C3 渐变/图案样式（canvas-c0-c7 C3，K1；additive，c0/c1/c2 行零改动）──
    // 实现：GN_CanvasStyle.cpp。样式按值拷入状态（Q5），绘制时按值传底层；零新增后端路径。
    // 设填充/描边样式：nullptr=恢复默认纯色白；非法样式拒绝（GN_LogErr +
    // CanvasStyleGuardViolations 计数 + 保持原样式；C20：非单调色标/色标<2/缺图案图像/
    // 径向 innerR<0 或 outerR<=innerR/类型越界/非有限值）。设值同步 aFillColor/aStrokeColor
    // 代表色（solid=样式色，渐变=首色标，图案=调制色），C1/C2 显式 color 入口行为零变化。
    void CanvasSetFillStyle(const sCANVAS_STYLE *style);
    void CanvasSetStrokeStyle(const sCANVAS_STYLE *style);
    // 样式守卫累计触发次数（非法样式拒绝；进程级，验收断言用）。
    static unsigned int CanvasStyleGuardViolations();
    // 样式矩形填充（4 参重载，消费当前填充样式）：纯色=既有 quad 顶点色（与 C1 同路径）；
    // 线性=水平/垂直且矩阵轴对齐走库 Draw2DLinearGradient、任意方向/含旋转走画布侧色标
    // 条带（矩形按色标线裁剪，四顶点色精确）；径向=环带细分（环界对齐色标，innerR 内纯色盘，
    // 库双色版不够）；图案=轴对齐且 alpha=1 走库 Draw2DTile、否则 ImageDraw xf 同 UV 手法。
    // 零/负宽高 no-op；未活跃告警 no-op。
    void CanvasFillRect(int x, int y, int w, int h);
    // 样式矩形边框（4 参重载，消费当前描边样式）：4 条边带（宽=aLineWidth，居中于矩形边，
    // 角部由边带覆盖；与 C1 显式 color 版「四角 lw/2 缺口」口径不同，如实登记）。
    void CanvasStrokeRect(int x, int y, int w, int h);
    // 样式路径填充（消费当前填充样式）：纯色委托 C2 CanvasFill（aFillColor 已同步）；
    // 线性/径向/图案走画布侧扫描带（1px 带 × 跨度四顶点色/UV）→ 既有批。空路径 no-op。
    void CanvasFillStyle(const cPATH2D &path, eCANVAS_FILL_RULE rule = eCANVAS_FILL_NONZERO);

  private:
    sIMAGE *aTarget; // 当前目标（nullptr=屏幕；非拥有，生命周期归调用方）
    bool aActive;    // 会话活跃标记
    // C1 状态栈预留（K4/C21）：Save/Restore 由 C1 在 GN_CanvasState.cpp 实现；
    // 溢出守卫（always-on return）随 C1 落地，C0 只预留存储与深度。
    sCANVAS_STATE aStateStack[STATE_STACK_MAX];
    int aStateDepth;
    sCANVAS_STATE aState; // C1 当前状态（Save 压栈 / Restore 弹回；K4/Q5 画布自有）
};

// RAII 画布守卫（参照 sFRAME_3D_SCOPE）：构造 CanvasBegin、析构 CanvasEnd。
// Begin 被拒绝（嵌套/无活跃 pass）时析构不 End（不误关外层会话）。
struct GN_API sCANVAS_SCOPE {
    cCANVAS2D &aCanvas;
    bool aStarted;
    sCANVAS_SCOPE(cCANVAS2D &canvas, sIMAGE *target = nullptr);
    ~sCANVAS_SCOPE();
    sCANVAS_SCOPE(const sCANVAS_SCOPE &) = delete;
    sCANVAS_SCOPE &operator=(const sCANVAS_SCOPE &) = delete;
};

}; // namespace GNg
#endif // _GN_CANVAS_H_