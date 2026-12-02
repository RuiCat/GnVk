#ifndef _GN_UI_H_
#define _GN_UI_H_

// GN_UI.h — GNu 命名空间根的转发头（B1b 拆分后保留，全仓 include 点零改动）。
//
// 实际内容按层拆成两个头：
//   base/uiTypes.h     U0 — eUI_TYPE / eUI_ACTION_TYPE / cSHARE_DATA / sUI_LEVEL /
//                           iUI_OBJECT / cUI_NEAR_OBJECT / 工厂与回调指针
//   widgets/uiGroup.h  U1 — cUI_GROUP / cUI_PTR / cUI_SCENE + 叶子控件（图像/底筐/图筐/静态文本）
//
// 新代码按需 include 具体那一个：只要控件基类就用 uiTypes.h，不会被拖进 2D 动画栈。

#include "uiTypes.h"
#include "uiGroup.h"

#endif //_GN_UI_H_
