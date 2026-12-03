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

class cLAYER2D; // C6：层对象前置声明（完整定义在 GN_2Dlayer.h；层会话入口只持指针）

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

// 文本锚点对齐（C5，进状态栈）：水平×垂直 9 组合，0=左上（默认，与 OutText 直接调用一致）。
// CanvasSetTextAlign 只改画布状态，绘制时由 GN_CanvasText.cpp 量出文本包围盒后回退锚点。
enum eCANVAS_TEXT_ALIGN {
    eCANVAS_TEXT_LEFT_TOP = 0,     // 左对齐 / 顶部对齐（默认）
    eCANVAS_TEXT_CENTER_TOP = 1,   // 水平居中 / 顶部
    eCANVAS_TEXT_RIGHT_TOP = 2,    // 右对齐 / 顶部
    eCANVAS_TEXT_LEFT_MIDDLE = 3,  // 左 / 垂直居中
    eCANVAS_TEXT_CENTER_MIDDLE = 4,// 居中
    eCANVAS_TEXT_RIGHT_MIDDLE = 5, // 右 / 垂直居中
    eCANVAS_TEXT_LEFT_BOTTOM = 6,  // 左 / 底部
    eCANVAS_TEXT_CENTER_BOTTOM = 7,// 水平居中 / 底部
    eCANVAS_TEXT_RIGHT_BOTTOM = 8  // 右 / 底部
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
    // C5 文本对齐（append 保持 c0-c4b 既有字段布局前缀不变；0=左上=OutText 直接调用口径）。
    unsigned char aTextAlign = 0; // eCANVAS_TEXT_ALIGN
};

// C2 共用：globalAlpha 折入颜色 alpha 字节（0xAARRGGBB，与 C1 canvasApplyAlpha 同口径；
// inline 共享零新增强导出。C1 既有匿名空间副本零改动，后续批可收敛）。
inline unsigned int canvasFoldAlpha(unsigned int color, float alpha) {
    const unsigned int srcA = (color >> 24) & 0xFFu;
    unsigned int a = (unsigned int)(srcA * alpha + 0.5f);
    if (a > 255u) a = 255u;
    return (color & 0x00FFFFFFu) | (a << 24);
}

// C5 共用：当前矩阵是否精确单位阵（单位阵走库既有 9 宫格直通路径，非单位阵走画布
// slice+xf 扩展路径；图像/文本实现共用，inline 零新增导出）。
inline bool canvasTransformIsIdentity(const sMAT33 &m) {
    return m.m11 == 1.0f && m.m12 == 0.0f && m.m13 == 0.0f &&
           m.m21 == 0.0f && m.m22 == 1.0f && m.m23 == 0.0f &&
           m.m31 == 0.0f && m.m32 == 0.0f && m.m33 == 1.0f;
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

    // ── C4b 剪裁/合成（canvas-c0-c7 C4b，C16/C17/C19/C25；additive，c0-c3 行零改动）──
    // 实现：GN_CanvasClip.cpp。剪裁状态按 §5.4e 走全局归属，不做画布私有剪裁栈：
    // 矩形剪裁压「全局 scissor 嵌套栈」（ViewCur->ScissorRectSetup/Remove，与 UI 直接
    // 调用可互操作）；路径剪裁压库 stencil 位平面（ClipPath2DPushEx，C4a 修复）。
    // 新全局绘制态变更前封批（C25/DA-1202-02）由下层库负责：ScissorSetup→GN_VkSetScissor
    // 在批级 scissor 变化处封批，ClipPath2DPushEx 掩码趟先 FlushVertexBatch；画布不新增
    // 直接设状态的旁路。栈外全局态登记（C25）：alphaDirection 作用于画布纯色绘制
    //（ImageDraw 纯色方向性 alpha 渐变，见帧8站点）；alphaColorKey 无读取方（仅写入状态，
    // 画布行为不受影响）。两者均不入画布状态栈。
    // 矩形剪裁（目标像素空间，不随 aTransform）：压入全局 scissor 栈并与当前层求交（嵌套）。
    // 成功返回 true。w/h<=0、与当前顶层求交为空、栈深达 32（GN_2D.cpp 同口径）→
    // GN_LogErr + CanvasClipGuardViolations 计数 + return false（空集无法用 scissor 表达；
    // 全局库 RectOverlap 对空集产生负宽→uint32 巨幅，画布不复制该 OOB 口径，C15/A4-1）。
    bool CanvasClipRect(int x, int y, int w, int h);
    // 路径剪裁（nonzero/evenodd 孔洞）：PathFlatten → 当前矩阵变换到目标像素空间 →
    // ClipPath2DPushEx 压位平面（≤8 层，与前层求交）。屏幕 pass 才有效：画布会话在离屏
    // 目标 / 引擎 RT 趟无 stencil / 第 9 层 / 空路径 / 非法 rule → GN_LogErr +
    // CanvasClipGuardViolations 计数 + return false（K1 错误语义：如实降级，不静默）。
    // 成功时记录目标空间轮廓几何，供 RT 往返（EndRTRenderPass 的 ClipPath2DReset）后由
    // Save/Restore 重推（C19）；画布在其会话内独占库 stencil 栈，外部 push/pop 不支持（登记）。
    bool CanvasClipPath(const cPATH2D &path, eCANVAS_FILL_RULE rule = eCANVAS_FILL_NONZERO);
    // 剪裁/合成守卫累计触发次数（非法矩形/空交/栈满/路径剪裁降级/重推失败/混合值钳制；
    // 进程级，验收断言用）。
    static unsigned int CanvasClipGuardViolations();
    // 当前画布压入的路径剪裁层数（0..8；Save/Restore/C19 断言用）。
    int CanvasClipLayerCount() const;
    // 当前全局 scissor 栈深（ViewCur->ScissorRectGet 转发；未活跃/无视口返回 0）。
    int CanvasScissorDepth() const;

    // ── C5 图像/文本（canvas-c0-c7 C5，K1；additive，c0-c4b 行零改动）──
    // 实现：GN_CanvasImage.cpp（图像）/ GN_CanvasText.cpp（文本），单功能分文件。
    // 图像：复用库 ImageDraw xf 重载（GN_2Ddraw.h:93）与 ImageDraw9Square（GN_2D.h:143）；
    // 纹理源=源图（非画布目标，M-known-defects-60 教训）；globalAlpha 折入 color alpha 字节、
    // blend 走既有 blendmode 参数、矩阵按值传（Q5）。矩形均为像素口径（sRECT left/top/
    // right/bottom）；srcRect=nullptr 表示整幅源图。
    void CanvasDrawImage(sIMAGE *img, const sRECT *srcRect, const sRECT *dstRect,
                         unsigned int color = 0xFFFFFFFFu);
    // 9 宫格图像：目标矩形像素口径。单位矩阵直通库 ImageDraw9Square（逐位一致）；
    // 非单位矩阵按库同序 slice 逐片 ImageDraw xf（库 9Square 无 xf 重载，如实登记扩展路径）；
    // repeat 语义同库（bit0=中间平铺，>=2=漏空中间）。非 9 宫格图按库口径回退单幅绘制。
    // 目标小于 2 倍图宽/高时 9 宫格布局非法：GN_LogErr + 守卫计数 + no-op（C20）。
    void CanvasDrawImage9Square(sIMAGE *img, const sRECT *dstRect,
                                unsigned char repeat = 0, unsigned int color = 0xFFFFFFFFu);
    // 图像守卫累计触发次数（空图/空目标/退化目标/源矩形空集/9 宫格尺寸不足；进程级）。
    static unsigned int CanvasImageGuardViolations();

    // 设置文本字体对象（非拥有；nullptr=引擎默认 GN::RunRec.aFont）。字号由字体对象自身
    //（位图字库格大小 / FreeType 像素高）决定，指针随状态栈 Save/Restore 还原；未 Init 的
    // 字体对象拒绝（GN_LogErr + CanvasTextGuardViolations 计数，保持原字体）。
    void CanvasSetFont(void *font);
    // 文本锚点对齐（进状态栈，默认 0=左上）：锚点=FillText/StrokeText 的 (x,y) 相对文本
    // 包围盒的位置；越界值拒绝（GN_LogErr + 守卫计数，保持原对齐）。
    void CanvasSetTextAlign(eCANVAS_TEXT_ALIGN align);
    // 填充文本：复用 cTEXT_ART::OutText（GN_Font.h:133）既有字库 quad 热路径，不替换字体引擎。
    // 颜色=当前填充色 aFillColor（C3 代表色；渐变/图案文本不支持，如实登记）、alpha 折入
    // globalAlpha、blend=当前混合。默认对齐/单位阵时与
    // OutText(text,0,x,y,0,0,fold(color,alpha),blend) 同参同像素（验收 parity）。
    // 变换口径：OutText 无 xf 重载 → 锚点 CPU 过矩阵（位置），字形本身不旋转/缩放；
    // 逐字形完整变换为可选增强（已登记，不静默）。空串 no-op；空指针=守卫拒绝。
    void CanvasFillText(const char *text, int x, int y);
    // 描边文本：字库 quad 多偏移叠画（8 向 1px 膨胀字形近似，非真实轮廓/非可变粗细），
    // 颜色=当前描边色 aStrokeColor、alpha/blend 同 FillText；不叠中心填充（与 FillText
    // 组合即得填充+轮廓）。变换口径同 FillText（锚点过矩阵）。空串 no-op；空指针=守卫拒绝。
    void CanvasStrokeText(const char *text, int x, int y);
    // 文本守卫累计触发次数（空文本指针/未 Init 字体/非法对齐值；进程级，验收断言用）。
    static unsigned int CanvasTextGuardViolations();

    // ── C6 离屏画布 ↔ cLAYER2D（canvas-c0-c7 C6，C19/C27/C28；additive，c0-c5 行零改动）──
    // 实现：GN_CanvasLayer.cpp。离屏画布即 cLAYER2D 的绘制面——同一套 RT 机制两消费方：
    // 层 Begin 建/复用目标并 CLEAR（GN_2Dlayer.cpp:18 恒 CLEAR），画布会话画入层 RT，
    // 层 Draw/DrawComposite 合成回主帧；层内容跨帧保留=不重开 Begin（静态层路径）。
    // 累积路径选择（C28）：每帧全量重绘；不实现 isnew=false LOAD 增量（cLAYER2D 无该入口，
    // 改库不在本批写域）；MSAA+LOAD 在库层本就退化为 CLEAR（vkRenderTarget.cpp:51/60，登记）。
    // 层会话无 stencil 附件：CanvasClipPath 沿用 c4b 规则如实降级（GN_LogErr+计数+false）；
    // 跨 RT Save/Restore 的 stencil 重推与 scissor 不对称由 c4b 账本复用（C19）。
    // MSAA 辅助图为全局单实例（vkRenderTarget.cpp:99-104 按尺寸销毁重建）：同帧多尺寸会在
    // 已录制 pass 引用期间销毁句柄（C27）→ 本入口以帧内尺寸闩锁拒绝变更（见 CanvasLayerFrameReset）。
    bool CanvasBeginLayer(cLAYER2D *layer, int w, int h, int msaa = 1);
    // 当前会话的层目标（仅 CanvasBeginLayer 会话；屏幕/裸 sIMAGE 会话返回 nullptr）。
    cLAYER2D *CanvasLayer() const;
    // 层会话 MSAA 辅助图尺寸闩锁的采样数（0=未锁；验收断言用）。
    static int CanvasLayerMsaaLockedSamples();
    // 帧边界归一化：解锁 MSAA 辅助图尺寸闩锁（调用方每帧开始调用一次；C27/C28）。
    static void CanvasLayerFrameReset();
    // 层守卫累计触发次数（空层指针/非法尺寸/嵌套/引擎 RT 趟/层 Begin 失败/MSAA 尺寸冲突）。
    static unsigned int CanvasLayerGuardViolations();

  private:
    sIMAGE *aTarget; // 当前目标（nullptr=屏幕；非拥有，生命周期归调用方）
    bool aActive;    // 会话活跃标记
    // C1 状态栈预留（K4/C21）：Save/Restore 由 C1 在 GN_CanvasState.cpp 实现；
    // 溢出守卫（always-on return）随 C1 落地，C0 只预留存储与深度。
    sCANVAS_STATE aStateStack[STATE_STACK_MAX];
    int aStateDepth;
    sCANVAS_STATE aState; // C1 当前状态（Save 压栈 / Restore 弹回；K4/Q5 画布自有）

    // ── C4b 剪裁账本（additive；c0-c3 成员与布局前缀零改动）──
    // 路径剪裁层几何（目标像素空间）用于跨 RT 重推：RT 往返清 stencil（ClipPath2DReset）
    // 但画布记录仍在，Restore/下一次路径剪裁时按记录重放（C19）。
    struct sCANVAS_CLIP_LAYER {
        std::vector<sVEC2> aPts; // 轮廓顶点拼接（已过矩阵，目标像素空间）
        std::vector<int> aEnds;  // 每条轮廓末点下标+1
        int aRule = 0;           // eCANVAS_FILL_RULE（0=nonzero 1=evenodd）
    };
    static constexpr int CLIP_LAYER_MAX = 8; // 与库 stencil 位平面上限同口径
    sCANVAS_CLIP_LAYER aClipLayers[CLIP_LAYER_MAX];
    int aClipLayerCount = 0;                 // 画布已压入的路径剪裁层数
    // 本画布压入的 scissor 层日志（存 push 前栈深）：Restore 只弹自己的层，
    // 顶层不是本画布的层（UI 交错）时停止回收、不误弹（C19）。
    int aScissorPushLog[STATE_STACK_MAX] = {};
    int aScissorPushCount = 0;
    // Save 快照（与 C1 状态栈同深同步）：全局 scissor 栈深 + 画布路径层数 + push 日志游标。
    int aClipSnapScissor[STATE_STACK_MAX] = {};
    int aClipSnapLayer[STATE_STACK_MAX] = {};
    int aClipSnapPush[STATE_STACK_MAX] = {};
    int aClipSnapDepth = 0;
    void canvasClipOnSave();        // GN_CanvasState.cpp CanvasSave 末尾钩子（additive）
    void canvasClipOnRestore();     // GN_CanvasState.cpp CanvasRestore 弹栈后钩子（additive）
    void canvasClipSyncLedger();    // 会话重置（CanvasBegin 归零 aStateDepth）后的账本清理
    void canvasClipEnsureStencil(); // stencil 被 RT 清空时按记录重推画布路径层
    void canvasClipDropRecords();   // 只清画布记录、不弹全局层（避免误弹 UI 的 push）

    // ── C6 离屏层会话（additive；c0-c5 成员与布局前缀零改动）──
    // 层目标指针（非拥有；CanvasBeginLayer 写入）。CanvasEnd 由 c0 实现（不可改）不清本
    // 指针，故 CanvasLayer() 用 aTarget == &aLayer->aTarget 校验会话有效性，残留指针无害。
    cLAYER2D *aLayer = nullptr;
};

// additive 查询（C18）：是否有任一画布会话活跃（屏幕/离屏），供层入口跨文件检测嵌套。
GN_API bool CanvasAnySessionActive();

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

// C4b：CanvasSetBlend 的合法值域钳制（0..14 = eBLEND_NULL..eBLEND_DST_ALPHA_MASK）。
// 越界（含把 int 强转 enum 的非法值）→ GN_LogErr + CanvasClipGuardViolations 计数 +
// 返回 eBLEND_NORMAL；合法值原样返回。实现在 GN_CanvasClip.cpp（C25 合成态守卫）。
GN_API eBLEND_MODE canvasBlendClamp(eBLEND_MODE blend);

}; // namespace GNg
#endif // _GN_CANVAS_H_