#ifndef _GN_DRAWAREA_H_
#define _GN_DRAWAREA_H_
// GN_DrawArea.h — 绘制区基础几何类型（B0a ②：自 ui/GN_Layout.h 上提，move-only）。
//
// 为什么在 graphics/：GN_Font.h（L2）的 sTEXT_SET 继承 sDRAW_AREA，此前定义在
// ui/GN_Layout.h（L5）造成 L2→L5 层级倒置，只能靠 GN.h 伞头包含顺序带进来。
// B0a ②扩展（实测依赖闭包）：GN_Font.h 的 sDRAW_ARRANGE 还需要 sARRANGE_FMT/sDRAW_RANGE，
// 一并上提（eENTER_TYPE/sARRANGE_FMT/ArrangeFmt/sDRAW_RANGE/DrawRange）；
// 实现（sARRANGE_FMT::Init、ArrangeFmt/DrawRange 全局、sDRAW_IN_AREA 方法）仍留 ui/GN_Layout.cpp，
// 符号名零变化。sDRAW_IN_AREA 与排版算法仍留 GN_Layout.h。

#include "containers/baseTypes.h" // GN_API

// 靠边枚举保持 GNu 命名空间（B0a ②扩展：GN_Font.h 的 SetText 签名引用 GNu::eNEAR_TYPE，
// L2 不能反向 include ui/GN_Layout.h；纯枚举零依赖，随类型族上提）
namespace GNu {
enum eNEAR_TYPE { //靠边类型
    eNEAR_NULL, //不靠
    eNEAR_LEFT, //靠左
    eNEAR_RIGHT, //靠右
    eNEAR_TOP, //靠上
    eNEAR_BOTTOM //靠下
};
enum eNEAR_MODE { //靠边方式
    eNEAR_NONE, //不靠
    eNEAR_LEFT_TOP, //靠左或上
    eNEAR_RIGHT_BOTTOM, //靠右或下
    eNEAR_SCALE //按比列拉伸
};
}; // namespace GNu

namespace GNg {

template <class T>
struct sDRAW_AREA_ //绘制区
{
    T x, y; //位置坐标
    T w, h; //绘制大小
    unsigned int c; //绘制颜色

    inline sDRAW_AREA_() {}

    //构造绘制区  (位置X, 位置Y, 宽度, 高度, 颜色)
    inline sDRAW_AREA_(T _x, T _y, T _w, T _h, unsigned int _c) : x(_x), y(_y), w(_w), h(_h), c(_c) {}

    //初始化绘制区(位置X, 位置Y, 宽度, 高度, 颜色)
    inline void Init(T _x, T _y, T _w, T _h, unsigned int _c) {
        x = _x;
        y = _y;
        w = _w;
        h = _h;
        c = _c;
    }
};
typedef sDRAW_AREA_<int> sDRAW_AREA; //绘制区
typedef sDRAW_AREA_<short> sDRAW_AREA2; //两字节坐标的绘制区

enum eENTER_TYPE { //自动换行类型
    eENTER_NULL, //不换行
    eENTER_LEFT_RIGHT, //超出左右边框会自动换行
    eENTER_TOP_BOTTOM //超出上下边框会自动换行
};
struct GN_API sARRANGE_FMT //排列格式 [][][][]
{
    bool rect_fill; //拉伸填满于矩形上
    float near_pointU; //水平靠位U偏移 比如 0.0f:左  0.5f:中  1.0f:右
    float near_pointV; //垂直靠位V偏移 比如 0.0f:上  0.5f:中  1.0f:下
    short i_compartment; //横排列间距 值0:自动合适的间距
    short j_compartment; //行排列间距 值0:自动合适的间距
    short width; //宽度 值0:使用原本的宽度 负值可以得到翻转的镜象
    short height; //高度 值0:使用原本的高度 负值可以得到翻转的镜象
    unsigned char auto_enter; //自动换行类型 值参考: eENTER_TYPE
    bool erect_print; //是否竖向排列
    bool overturn_print; //是否反向排列 如汉字古文从右到左

    // 默认构造 = 与全局默认 ArrangeFmt(false) 逐位等价（F4：此前十个成员全未初始化，
    // 任何 sARRANGE_FMT 局部变量在 Init 之前被读取都是未定义行为）。
    sARRANGE_FMT() : rect_fill(false), near_pointU(0.0f), near_pointV(0.0f), i_compartment(0), j_compartment(0), width(0), height(0), auto_enter(eENTER_NULL), erect_print(false), overturn_print(false) {}

    //构造排列格式(是否填满矩形筐, 水平靠位0.0f-1.0f, 垂直靠位0.0f-1.0f, 横间距, 行间距, 宽度, 高度, 自动换行类型, 是否竖向排列, 是否反向排列)
    sARRANGE_FMT(bool _rect_fill, float _near_pointU = 0.0f, float _near_pointV = 0.0f, short _i_compartment = 0, short _j_compartment = 0, short _width = 0, short _height = 0, unsigned char _auto_enter = eENTER_NULL, bool _erect_print = 0, bool _overturn_print = 0) : rect_fill(_rect_fill), near_pointU(_near_pointU), near_pointV(_near_pointV), i_compartment(_i_compartment), j_compartment(_j_compartment), width(_width), height(_height), auto_enter(_auto_enter), erect_print(_erect_print), overturn_print(_overturn_print) {}

    //初始化排列格式(是否填满文本筐,水平靠位0.0f-1.0f,垂直靠位0.0f-1.0f,水平字距离,垂直字距离,字宽,字高,自动换行模式,是否竖向输出,是否反向输出）
    void Init(bool _rect_fill, float _near_pointU = 0.0f, float _near_pointV = 0.0f, short _i_compartment = 0, short _j_compartment = 0, short _width = 0, short _height = 0, unsigned char _auto_enter = eENTER_NULL, bool _erect_print = 0, bool _overturn_print = 0);
};
extern GN_API sARRANGE_FMT ArrangeFmt; //默认排列格式 ArrangeFmt(false);

struct GN_API sDRAW_RANGE //绘制范围
{
    int x, y; //位置坐标
    int w, h; //绘制大小
    float u1, v1; //贴图截取左上范围
    float u2, v2; //贴图截取右下范围
    unsigned short tid; //贴图索引
    unsigned short strid; //在字串里的字符索引号

    inline sDRAW_RANGE() {}

    //构造绘制范围  (位置X, 位置Y, 宽度, 高度, 贴图截取U坐标, 贴图截取V坐标, 贴图截取U2坐标, 贴图截取V2坐标, 贴图索引, 在字串里的字符索引号)
    inline sDRAW_RANGE(int _x, int _y, int _w = 32, int _h = 32, float _u1 = 0.0f, float _v1 = 0.0f, float _u2 = 1.0f, float _v2 = 1.0f, unsigned short _tid = 0, unsigned short _strid = 0) : x(_x), y(_y), w(_w), h(_h), u1(_u1), v1(_v1), u2(_u2), v2(_v2), tid(_tid), strid(_strid) {}

    //初始化绘制范围(位置X, 位置Y, 宽度, 高度, 贴图截取U坐标, 贴图截取V坐标, 贴图截取U2坐标, 贴图截取V2坐标, 贴图索引, 在字串里的字符索引号)
    inline void Init(int _x, int _y, int _w = 32, int _h = 32, float _u1 = 0.0f, float _v1 = 0.0f, float _u2 = 1.0f, float _v2 = 1.0f, unsigned short _tid = 0, unsigned short _strid = 0) {
        x = _x;
        y = _y;
        w = _w;
        h = _h;
        u1 = _u1;
        v1 = _v1;
        u2 = _u2;
        v2 = _v2;
        tid = _tid;
        strid = _strid;
    }
};
extern GN_API sDRAW_RANGE DrawRange; //默认绘制范围 DrawRange(0,0);

}; // namespace GNg
#endif // _GN_DRAWAREA_H_
