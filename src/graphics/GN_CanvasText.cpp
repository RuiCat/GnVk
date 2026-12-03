// GN_CanvasText.cpp — 画布文本消费（canvas-c0-c7 C5，L2）。
//
// 职责：把 sCANVAS_STATE 的文本绘制按值映射到既有字库路径 cTEXT_ART::OutText
//（GN_Font.h:133；字模 quad 热路径原样复用，不替换字体引擎）：CanvasFillText = 单次 OutText；
// CanvasStrokeText = 8 向 1px 偏移叠画（膨胀字形近似，如实登记）。字体对象默认取
// GN::RunRec.aFont（C0 预留 aFont；画布只按值传指针），字号由字体对象自身决定。
// OutText 无 xf 重载：锚点 CPU 过当前矩阵（位置），字形本身不旋转/缩放（如实登记，
// 逐字形完整变换为可选增强）。颜色走既有 color 参数（globalAlpha 折入 alpha 字节），
// blend 透传；零新增后端路径。
// always-on 守卫（C20/D2）：空文本指针/未 Init 字体/非法对齐值 = GN_LogErr +
// CanvasTextGuardViolations 计数 + no-op（空串不算错误，静默 no-op）。
#include "GN_Canvas.h"
#include "GN_RunRec.h" // GN::RunRec.aFont（引擎默认字体；含 GN_Font.h/cTEXT_ART）
#include "GN_File.h"   // GN_LogErr

#include <cmath>

namespace GNg {

namespace {
// C5 文本守卫计数（空文本指针/未 Init 字体/非法对齐值；进程级，验收断言用）。
unsigned int sTextGuardViolations = 0;

// 描边近似口径：8 向 1px 叠画（非真实轮廓，宽度不可变；与 FillText 组合得填充+轮廓）。
constexpr int TEXT_STROKE_OFFSETS[8][2] = {{-1, 0}, {1, 0},  {0, -1}, {0, 1},
                                           {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};

// 对齐系数：水平 0/0.5/1、垂直 0/0.5/1（枚举按行主序，0=左上=OutText 直接调用口径）。
void canvasTextAlignFactors(unsigned char align, float *fx, float *fy) {
    const int a = (int)align;
    *fx = (float)(a % 3) * 0.5f;
    *fy = (float)(a / 3) * 0.5f;
}

// 计算文本锚点：默认左上直接返回 (x,y)（保 OutText 同参 parity）；其余对齐先用 SetText
// 量一次文本包围盒（字体对象口径，不改其排列格式）再回退锚点。量不到（空排版）回退 (x,y)。
void canvasTextAnchor(cTEXT_ART *font, const char *text, int x, int y, unsigned char align,
                      int *ax, int *ay) {
    *ax = x;
    *ay = y;
    if (align == eCANVAS_TEXT_LEFT_TOP) return;
    font->SetText(const_cast<char *>(text), 0, 0, 0, 0, 0);
    short rx = 0, ry = 0, rw = 0, rh = 0;
    font->GetTextShowRange(&rx, &ry, &rw, &rh);
    if (rw <= 0 || rh <= 0) return; // 无可见字形（如纯空格）：按原点绘制，无像素输出
    float fx = 0.0f, fy = 0.0f;
    canvasTextAlignFactors(align, &fx, &fy);
    *ax = x - (int)std::lround((float)rw * fx) - (int)rx;
    *ay = y - (int)std::lround((float)rh * fy) - (int)ry;
}

// 锚点过当前矩阵（OutText 无 xf 重载：只变换位置，如实登记）。
void canvasTextTransformAnchor(const sMAT33 &xf, int *x, int *y) {
    if (canvasTransformIsIdentity(xf)) return;
    sVEC2 p((float)*x, (float)*y);
    M33TransformCoord(&p, &xf);
    *x = (int)std::lround(p.x);
    *y = (int)std::lround(p.y);
}

// 解析当前字体：nullptr=引擎默认字体（GN::RunRec.aFont）；非空须已 Init，否则拒绝。
cTEXT_ART *canvasTextResolveFont(const sCANVAS_STATE &state) {
    cTEXT_ART *font = state.aFont ? (cTEXT_ART *)state.aFont : &GN::RunRec.aFont;
    if (!font->IsInited()) return nullptr;
    return font;
}
} // namespace

unsigned int cCANVAS2D::CanvasTextGuardViolations() { return sTextGuardViolations; }

void cCANVAS2D::CanvasSetFont(void *font) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasSetFont: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (font && !((cTEXT_ART *)font)->IsInited()) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasSetFont: 字体对象未 Init（守卫 #%u）", sTextGuardViolations);
        return;
    }
    aState.aFont = font; // nullptr=引擎默认字体；随状态栈 Save/Restore 还原
}

void cCANVAS2D::CanvasSetTextAlign(eCANVAS_TEXT_ALIGN align) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasSetTextAlign: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if ((int)align < 0 || (int)align > 8) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasSetTextAlign: 非法对齐值 %d（守卫 #%u）", (int)align,
                  sTextGuardViolations);
        return;
    }
    aState.aTextAlign = (unsigned char)align;
}

void cCANVAS2D::CanvasFillText(const char *text, int x, int y) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasFillText: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (!text) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasFillText: 空文本指针（守卫 #%u）", sTextGuardViolations);
        return;
    }
    if (!text[0]) return; // 空串 no-op（非错误）
    cTEXT_ART *font = canvasTextResolveFont(aState);
    if (!font) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasFillText: 字体未 Init（守卫 #%u）", sTextGuardViolations);
        return;
    }
    int ax = x, ay = y;
    canvasTextAnchor(font, text, x, y, aState.aTextAlign, &ax, &ay);
    canvasTextTransformAnchor(aState.aTransform, &ax, &ay);
    // 与 OutText 同参：颜色=当前填充色折 alpha，blend=当前混合；默认对齐/单位阵时逐位 parity。
    font->OutText(const_cast<char *>(text), 0, ax, ay, 0, 0,
                  canvasFoldAlpha(aState.aFillColor, aState.aGlobalAlpha), aState.aBlend);
}

void cCANVAS2D::CanvasStrokeText(const char *text, int x, int y) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasStrokeText: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (!text) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasStrokeText: 空文本指针（守卫 #%u）", sTextGuardViolations);
        return;
    }
    if (!text[0]) return; // 空串 no-op（非错误）
    cTEXT_ART *font = canvasTextResolveFont(aState);
    if (!font) {
        ++sTextGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasStrokeText: 字体未 Init（守卫 #%u）", sTextGuardViolations);
        return;
    }
    int ax = x, ay = y;
    canvasTextAnchor(font, text, x, y, aState.aTextAlign, &ax, &ay);
    canvasTextTransformAnchor(aState.aTransform, &ax, &ay);
    const unsigned int color = canvasFoldAlpha(aState.aStrokeColor, aState.aGlobalAlpha);
    char *mutableText = const_cast<char *>(text);
    // 8 向 1px 叠画（膨胀字形近似；不叠中心填充）。偏移在目标像素空间，锚点已过矩阵。
    for (int i = 0; i < 8; ++i)
        font->OutText(mutableText, 0, ax + TEXT_STROKE_OFFSETS[i][0],
                      ay + TEXT_STROKE_OFFSETS[i][1], 0, 0, color, aState.aBlend);
}

} // namespace GNg