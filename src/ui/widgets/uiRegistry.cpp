/****************************************************************************
Copyright (c) 2018-2025 gncreate Technologies Inc.

 http://www.gncreate.com
 http://www.img-power.com

 Permission is hereby granted, free of charge, to any person obtaining a copy
 of this software and associated documentation files (the "Software"), to deal
 in the Software without restriction, including without limitation the rights
 to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 copies of the Software, and to permit persons to whom the Software is
 furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in
 all copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 THE SOFTWARE.
 ****************************************************************************/

// uiRegistry.cpp — UI 组件注册表：类型名表 + 类型工厂 + 可替换回调 + 插件挂接。
//
// 为什么单独一个文件（docs/UI_REFACTOR_PLAN.md §4.3 B1）：cUI_SCENE 反序列化时要能创建
// 全部 19 类控件，如果工厂留在 GN_UI.cpp（U1 组/指针/场景层）里，U1 就不得不 include
// 所有 U2 复合控件的头 —— 层与层之间当场反向依赖。工厂搬到这里后，U1 只经
// `GNu::UiObjectCreate` 函数指针（声明在 GN_UI.h，U0）创建，U1 对 U2 零依赖。
//
// 搬移是 move-only：符号名、初始化值、调用顺序全部不变（ABI 不变）。

#include "GN.h"
#include "GN_Def.h"

GN_API const char *GNu::UiObjTypeNames[eUI_TYPE_NUM] = {"UI组", GNg::ObjTypeNames[1], GNg::ObjTypeNames[2], GNg::ObjTypeNames[3], GNg::ObjTypeNames[4], GNg::ObjTypeNames[5], GNg::ObjTypeNames[6], GNg::ObjTypeNames[7],
                                                        "底筐", "靠边图像", "靠边动画图筐", "静态文本", "输入筐", "颜色版", "滚动筐", "滚动列表", "滚动嵌套UI列表", "图标选择列表", "文本选择列表", "滚动列表树", "文件浏缆", "简单对话筐", "选择按钮联", "分页栏", "滑动条", "触屏虚拟按钮", "触屏虚拟控杆", "数值提取描述"};

GN_API const char *GNu::UiObjCodeClassNames[eUI_TYPE_NUM] = {"cUI_GROUP", "sUI_IMAGE", "cLENS_FLARE_OBJ", "sUI_FRAME_RC", "cUI_FRAME", "cUI_FRAME_LAUNCHER", "cUI_FRAME_LAUNCHER2D", "cUI_FRAME_LAUNCHER_FONT",
                                                             "cUI_BACK_FRAME", "cUI_IMAGE", "cUI_FRAME_RC", "cUI_TEXT_ART", "cUI_TEXT_INPUT", "cPALETTE", "cSCROLL_RECT", "cSCROLL_LIST", "cSCROLL_LIST_GUI", "cSELECT_LIST_ICON", "cSELECT_LIST_TEXT", "cTREE_VIEW", "cFILE_BROWSER", "cUI_SIM_DIALOG", "cUI_SELECT_BUTTON", "cUI_PAGE_BAR", "cSLIDER", "cBUTTON_TOUCH", "cJOYSTICK", "cVALUE_EXTRACT_FILE"};
P<GNu::iUI_OBJECT> GT_DefUiObjectCreate(unsigned int _type) {
    switch(_type) {
        case GNg::eOBJ_IMAGE: return P<GNu::sUI_IMAGE>(1);
        case GNu::eUI_IMAGE: return P<GNu::cUI_IMAGE>(1);
        case GNg::eOBJ_FRAME_RC: return P<GNu::sUI_FRAME_RC>(1);
        case GNu::eUI_FRAME_RC: return P<GNu::cUI_FRAME_RC>(1);
        case GNg::eOBJ_FRAME: return P<GNu::cUI_FRAME>(1);
        case GNg::eOBJ_FRAME_LAUNCHER: return P<GNu::cUI_FRAME_LAUNCHER>(1);
        case GNg::eOBJ_FRAME_LAUNCHER2D: return P<GNu::cUI_FRAME_LAUNCHER2D>(1);
        case GNg::eOBJ_FRAME_LAUNCHER_FONT: return P<GNu::cUI_FRAME_LAUNCHER_FONT>(1);
        case GNu::eUI_TEXT_ART: return P<GNu::cUI_TEXT_ART>(1);
        case GNu::eUI_TEXT_IN: return P<GNu::cUI_TEXT_INPUT>(1);
        case GNu::eUI_PAGE_BAR: return P<GNu::cUI_PAGE_BAR>(1);
        case GNu::eUI_SELECT_BUTTON: return P<GNu::cUI_SELECT_BUTTON>(1);
        case GNu::eUI_SLIDER: return P<GNu::cSLIDER>(1);
        case GNu::eUI_SELECT_LIST_ICON: return P<GNu::cSELECT_LIST_ICON>(1);
        case GNu::eUI_SELECT_LIST_TEXT: return P<GNu::cSELECT_LIST_TEXT>(1);
        case GNu::eUI_SCROLL_LIST_GUI: return P<GNu::cSCROLL_LIST_GUI>(1);
        case GNu::eUI_TREE_VIEW: return P<GNu::cTREE_VIEW>(1);
        case GNu::eUI_FILE_BROWSER: return P<GNu::cFILE_BROWSER>(1);
        case GNu::eUI_PALETTE: return P<GNu::cPALETTE>(1);
        case GNu::eUI_BUTTON_TOUCH: return P<GNu::cBUTTON_TOUCH>(1);
        case GNu::eUI_JOYSTICK: return P<GNu::cJOYSTICK>(1);
        case GNu::eUI_SIM_DIALOG: return P<GNu::cUI_SIM_DIALOG>(1);
        case GNu::eUI_SCROLL_RECT: return P<GNu::cSCROLL_RECT>(1);
        case GNg::eOBJ_GROUP: return P<GNu::cUI_GROUP>(1);
        case GNu::eUI_BACK_FRAME: return P<GNu::cUI_BACK_FRAME>(1);
        case GNu::eUI_VALUE_EXTRACT: return P<GNu::cVALUE_EXTRACT_FILE>(1);
    }
    return P_();
}
unsigned int GT_DefUiShareObjSave(unsigned int type, P<uint8> obj, uint8 *data_out) {
    if(data_out) *data_out = 0;
    return 1;
}
unsigned int GT_DefUiShareObjLoad(P<uint8> &obj, const uint8 *data) {
    return 1;
}
void GT_DefUiActionProc(GNu::iUI_OBJECT *uobj, int action) {}

GN_API P<GNu::iUI_OBJECT> (*GNu::UiObjectCreate)(unsigned int _type) = GT_DefUiObjectCreate;
GN_API unsigned int (*GNu::UiShareObjSave)(unsigned int type, P<uint8> obj, uint8 *data_out) = GT_DefUiShareObjSave;
GN_API unsigned int (*GNu::UiShareObjLoad)(P<uint8> &obj, const uint8 *data) = GT_DefUiShareObjLoad;
GN_API void (*GNu::UiActionCall)(iUI_OBJECT *uobj, int action) = GT_DefUiActionProc;

GN::sLIST<int *> GT_UIObjectPlugins;

GN_API void GN_PluginUIObjectAdd(int *module, GT_PFUNC_VOID create_func) {
    GT_UIObjectPlugins.push_back(module);
}
GN_API int GN_PluginsUIObjectRemove() {
    GNu::UiObjectCreate = GT_DefUiObjectCreate;
    GNu::UiShareObjSave = GT_DefUiShareObjSave;
    GNu::UiShareObjLoad = GT_DefUiShareObjLoad;
    return GT_RemoveListPlugins(GT_UIObjectPlugins);
}
