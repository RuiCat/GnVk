#ifndef _GN_UITYPES_H_
#define _GN_UITYPES_H_

// uiTypes.h — UI 类型基座（U0）：组件类型枚举、语义动作枚举、共享数据集、
// 控件基类 iUI_OBJECT、靠边基类 cUI_NEAR_OBJECT、以及可替换的工厂/回调指针。
//
// 为什么单独一层（docs/UI_REFACTOR_PLAN.md §4.3 B1b）：U1 的组/指针/场景与 U2 的复合控件
// 都要用这些类型，它们是整个 UI 的最底层契约。此前所有这些和 cFRAME/cFRAME_RC 等 2D 动画栈
// 挤在同一个头里，任何只想要「控件基类」的代码都被迫连带拖进整条动画栈。
//
// eUI_TYPE 决定控件在编辑器里的分类与序列化方式；eUI_ACTION_TYPE 是控件对外的语义动作
// （不是按键），输入到动作的映射在 GN_InputMap.h。

#include "containers/baseTypes.h" // GN_API / uint8（本头最先要用）
#include "GN_Array.h"             // P<> / GN::sLIST
#include "GN_2Dmath.h"            // GNg::sRECT2（sDRAW_AREA_ 的依赖）
#include "GN_Layout.h"            // GNg::sDRAW_AREA2 / sDRAW_IN_AREA（U0 同层）
#include "GN_2Dscene.h"           // GNg::eOBJ_TYPE（eUI_TYPE 的起点 eOBJ_FRAME_LAUNCHER_FONT）
// 注意：上面的 include 补齐了**本层**的依赖，但本头仍不能脱离 `GN.h` 的包含顺序单独编译——
// 缺口在上游：GN_2Dscene.h → GN_Frame.h → sIMAGE（定义在 _Vulkan/vkImageTypes.inc，L3），
// 即 core/graphics 存在 L1/L2 → L3 的层级倒置。这是 B0a 的待裁决项
// （见 docs/UI_REFACTOR_PLAN.md §4.3），不是本层能修的。

namespace GNu {
enum eUI_TYPE { //UI组件类型
    eUI_BACK_FRAME = GNg::eOBJ_FRAME_LAUNCHER_FONT + 1, //底筐
    eUI_IMAGE, //靠边图像
    eUI_FRAME_RC, //靠边动画图筐
    eUI_TEXT_ART, //静态文本
    eUI_TEXT_IN, //输入筐
    eUI_PALETTE, //颜色版
    eUI_SCROLL_RECT, //滚动筐
    eUI_SCROLL_LIST, //滚动列表
    eUI_SCROLL_LIST_GUI, //滚动嵌套UI列表
    eUI_SELECT_LIST_ICON, //图标选择列表
    eUI_SELECT_LIST_TEXT, //文本选择列表
    eUI_TREE_VIEW, //滚动列表树
    eUI_FILE_BROWSER, //文件浏缆
    eUI_SIM_DIALOG, //简单对话筐
    eUI_SELECT_BUTTON, //选择按钮联
    eUI_PAGE_BAR, //分页栏
    eUI_SLIDER, //滑动条
    eUI_BUTTON_TOUCH, //触屏虚拟按钮
    eUI_JOYSTICK, //触屏虚拟控杆
    eUI_VALUE_EXTRACT, //数值提取描述
    eUI_TYPE_NUM //UI组件类型数
};
extern GN_API const char *UiObjTypeNames[eUI_TYPE_NUM]; //中文UI组件类型名 一一对应以上各个类型
extern GN_API const char *UiObjCodeClassNames[eUI_TYPE_NUM]; //UI组件对应代码里的类名 一一对应以上各个类型

enum eUI_ACTION_TYPE { //UI组件交互触发动作类型
    //适用类型 eUI_SELECT_BUTTON eUI_PAGE_BAR cSELECT_LIST_ICON cSELECT_LIST_TEXT cTREE_VIEW cUI_SIM_DIALOG
    eUI_ACT_SELECT_ID = 1, //首个选项点选ID  负数时表示取消点选
    eUI_ACT_SELECT_IDMAX = 65535, //最大选项点选ID

    //适用类型 cFILE_BROWSER
    eUI_ACT_SELECT_FILE = 1, //选到文件
    eUI_ACT_SELECT_DIR = -1, //选到目录

    //适用类型 cSLIDER
    eUI_ACT_RANGE_MIN = 0, //值范围最小 通常表示浮点数0.0f 范围里其它值可以 /(float)65535 来获得
    eUI_ACT_RANGE_MAX = 65535, //值范围最大 通常表示浮点数1.0f

    //适用类型 cSCROLL_LIST cSCROLL_LIST_GUI  cSELECT_LIST_ICON cSELECT_LIST_TEXT cTREE_VIEW cUI_SIM_DIALOG cFILE_BROWSER cUI_FRAME_LAUNCHER_FONT
    eUI_ACT_VANISH = 65536, //消失了

    //对于类型 cPALETTE 均为颜色变化值 您可以这样 *((unsigned int*)&action) 得到正确的颜色值
};
class GN_API cSHARE_DATA //共享数据集 !通常在保存文件时用于收集所有共享对象以便一次过写入数据 或加载文件时用于一次性集中读取所有共享对象数据以便之后给其它对象引用
{
  public:
    GN::sLIST<P<GNg::sIMAGE>> *pimage_list; //指向图像列表
    P<P<GNg::sIMAGE>> *pimage_refs; //指向图像引用数组
    GN::sLIST<GNg::sIMAGE *> image_list; //字体图列表
    P<GNg::sIMAGE *> image_refs; //字体图引用数组
    GN::sLIST<P<char>> text_list; //文本列表
    P<P<char>> text_refs; //文本引用数组
    GN::sLIST<GNg::cTEXT_ART *> text_style_list; //文本式样列表
    P<GNg::cTEXT_ART *> text_style_refs; //文本式样引用数组

    GN::sLIST<unsigned int> sobj_type_list; //其它自定义共享对象类型列表
    GN::sLIST<P<uint8>> sobj_list; //其它自定义共享对象列表
    P<P<uint8>> sobj_refs; //其它自定义共享对象引用数组

    virtual ~cSHARE_DATA() {}
};
class cUI_PTR;
class cUI_GROUP;

struct sUI_LEVEL : public GNg::sDRAW_AREA2 //UI层级信息
{
    cUI_GROUP *node; //层组节点
    sUI_LEVEL *parent; //父层级信息
};
class GN_API iUI_OBJECT //★UI组件基本类
{
  public:
    unsigned short aType; //类型 内置类型开头几个对应 GNg::eOBJ_TYPE 里的 然后接着为 GNu::eUI_TYPE 里的 再往后就是用户自定义类型

    virtual ~iUI_OBJECT() {}
    virtual P<iUI_OBJECT> Clone() {
        P<iUI_OBJECT> ui(1);
        ui->aType = aType;
        return ui;
    } //复制出该UI组件的一个新副本

    virtual void StatisticSize(cUI_GROUP *parent) {} //统计UI占位大小并调整父层组的宽高使能包含整个UI占位区(父层组) !UI占位大小包含在组里的四方向边距 若想UI能靠边对齐 可以配合用sDRAW_IN_AREA::EnsureInclude来调整父层组宽高 !如您不介意父层UI组未能包含全UI组件可以不重写该函数  另外您也可以设置父层组的颜色为0 以使父层包含的所有子对象之后不再显示以节省性能开消
    virtual void OnRePos(sUI_LEVEL *parent) {} //当父层UI组大小变更了要求组件成员重置位置时的处理(父层级信息链)
    virtual void OnMove(short mx, short my) {} //当父层UI组平移拖动了要求组件成员偏移位置时的处理(X移动量, Y移动量)
    virtual void UpdateRun(unsigned int updatetime, sUI_LEVEL *parent) {} //更新运行(帧间隔时间, 父层级信息链) !绘制UI时为了使UI能跟随在组里 把UI坐标加上父层绘制位置坐标即可 如(ui->x + parent->x, ui->y + parent->y) 您也可以通过 parent->parent->parent->w 这样来获取到 上上上层的UI组绘制区域
    virtual void GetDrawArea(GNg::sDRAW_AREA2 &out, cUI_GROUP *parent) {} //获得UI组件的实际绘制区域(返回区域, 父层组) !需在 UpdateRun UpdatePlay 执行后再调用该方法才有正确值输出

    //把内部数据储存为一整段数据时的处理(收集共享对象集, 返回整段数据 首个字节为版本号之后4个字节为aType 当该值为0时仅返回数据段需要大小)返回数据段大小字节 !用户自定义UI组件的版本号应由1开始
    virtual unsigned int DataSave(cSHARE_DATA *share_objs, uint8 *data_out = 0) {
        if(data_out) *data_out = 0;
        return 1;
    }

    //从文件数据段里读入数据时的处理(引用共享对象集, 数据段地址 首个字节为版本号之后4个字节为aType)返回已读取字节数 失败返回0 !用户自定义UI组件的版本号应由1开始
    virtual unsigned int DataLoad(cSHARE_DATA *share_objs, const uint8 *data) { return 1; }
};
extern GN_API P<iUI_OBJECT> (*UiObjectCreate)(unsigned int _type); //创建UI组件的方法(UI组件类型)返回对应类型的UI组件 !把该函数指针指向一个能创建派生自定义UI组件的方法 便可以创建更多的自定义UI组件
extern GN_API unsigned int (*UiShareObjSave)(unsigned int type, P<uint8> obj, uint8 *data_out); //储存自定义共享对象为一整段数据(共享对象类型, 共享对象, 返回整段数据 首个字节为版本号之后4个字节为参数type 当该值为0时仅返回数据段需要大小)返回数据段大小字节 !用户自定义的版本号应由1开始
extern GN_API unsigned int (*UiShareObjLoad)(P<uint8> &obj, const uint8 *data); //从文件数据段里读出对应的自定义共享对象(返回自定义共享对象, 数据段地址 首个字节为版本号之后4个字节为type)返回已读取字节数 失败返回0 !用户自定义的版本号应由1开始

extern GN_API void (*UiActionCall)(iUI_OBJECT *uobj, int action);

// U1→U2 解耦钩子（docs/UI_REFACTOR_PLAN.md §4.2）：
// cUI_SCENE::UpdatePlay 要在存在「全屏路径选择对话框」时优先驱动它，而那对话框是 U2 的
// cSIM_DIALOGEX（GN_UiPopDlg.h）。U1 直接 include 它就构成反向依赖（ui_layers.sh 会报），
// 所以改成钩子：**定义在 U2**（GN_UiPopDlgMenu.cpp），U1 只声明与调用。
// 返回 true 表示「本轮已被对话框接管，场景列表不必再跑」。未链接 U2 时该符号缺失——
// 单独把 U0/U1 编成库时需要补一个返回 false 的默认实现（B3 分层编译时处理）。
extern GN_API bool (*UiSceneUpdatePriorityDlg)(unsigned int updatetime); //UI组件交互操作回调(触发动作的UI组件, 触发动作类型) !动作类型1至65535为点选ID 负数时表示取消点选 其他值参考 eUI_ACTION_TYPE !把该函数指针指向您的自定义触发动作处理方法 便可以收到UI交互操作的消息

extern GN_API iUI_OBJECT *RecvInputUiObject; //当前可接收输入操作的UI组件对象 !UI组件通过检测是否为这个才做处理 就不影响在后面不关心的UI组件
extern GN_API iUI_OBJECT *RequestInputUiObject; //请求输入操作的UI组件对象 您可以在UI场景调用UpdatePlay之后 使它指向某个UI组件 这样就只专注该UI组件输入

class GN_API cUI_NEAR_OBJECT : public iUI_OBJECT, public GNg::sDRAW_IN_AREA //★UI靠边组件
{
  public:
    uint8 *zNearAreaDataSave(uint8 *wpos); //保存绘制里区的2进制数据(当前写入位置)返回最后的写完位置
    uint8 *zNearAreaDataLoad(uint8 *rpos); //读取绘制里区的2进制数据(当前读取位置)返回最后的读完位置

    virtual void StatisticSize(cUI_GROUP *parent); //统计UI占位大小并调整父层组的宽高使能包含整个UI占位区(父层组)
    virtual void GetDrawArea(GNg::sDRAW_AREA2 &out, cUI_GROUP *parent); //获得UI组件的实际绘制区域(返回区域, 父层组) !需在 UpdateRun UpdatePlay 执行后再调用该方法才有正确值输出
};
}; //end namespace GNu

#endif //_GN_UITYPES_H_
