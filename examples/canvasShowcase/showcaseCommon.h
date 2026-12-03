#ifndef CANVAS_SHOWCASE_COMMON_H
#define CANVAS_SHOWCASE_COMMON_H
// showcase 公共视觉框架：调色板 + 背景/标题/底部进度条 + 圆环/圆盘图元。
// 6 段共用（C10：同段公共逻辑只保留一份实现）。
#include "showcase.h"

namespace showcase {

// 调色板（0xAARRGGBB；离屏 sRGB 目标写入时做 sRGB 编码，视觉值见 runs checklist）。
const unsigned int COLOR_BG = 0xFF101A2E;     // 深海军蓝背景
const unsigned int COLOR_PANEL = 0xFF1C2A44;  // 面板底色
const unsigned int COLOR_WHITE = 0xFFF2F5FA;
const unsigned int COLOR_GOLD = 0xFFE0C040;
const unsigned int COLOR_RED = 0xFFE03030;
const unsigned int COLOR_ORANGE = 0xFFE08030;
const unsigned int COLOR_YELLOW = 0xFFE0E030;
const unsigned int COLOR_GREEN = 0xFF30E030;
const unsigned int COLOR_CYAN = 0xFF30E0E0;
const unsigned int COLOR_BLUE = 0xFF3030E0;
const unsigned int COLOR_PURPLE = 0xFF8030E0;
const unsigned int COLOR_GRAY = 0xFF404040;
const unsigned int COLOR_PROGRESS = 0xFF4A80E0;

// 段标题 + 底部全局进度条（含 6 段刻度）+ 整幅背景覆盖。
void drawBackdrop(GNg::cCANVAS2D &canvas, const sFrameContext &ctx, const char *title);
// 圆环描边（lineWidth 屏幕像素）与实心圆盘（路径填充）。
void drawRing(GNg::cCANVAS2D &canvas, float cx, float cy, float r, float lineWidth,
              unsigned int color);
void drawDisc(GNg::cCANVAS2D &canvas, float cx, float cy, float r, unsigned int color);

} // namespace showcase
#endif // CANVAS_SHOWCASE_COMMON_H
