#ifndef CANVAS_SHOWCASE_SEGMENTS_H
#define CANVAS_SHOWCASE_SEGMENTS_H
// canvas-showcase 分段绘制内部契约（6 段单功能分文件，C3）。
#include "showcase.h"

namespace showcase {

void drawPathSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx);      // 段1 路径
void drawGradientSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx);  // 段2 渐变
void drawClipSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx);      // 段3 剪裁
void drawCompositeSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx); // 段4 合成
void drawLayerSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx);     // 段5 离屏层合成
void drawAnimationSegment(GNg::cCANVAS2D &canvas, const sFrameContext &ctx); // 段6 动画

} // namespace showcase
#endif // CANVAS_SHOWCASE_SEGMENTS_H
