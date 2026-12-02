#ifndef _GN_LAYOUT_H_
#define _GN_LAYOUT_H_
#include "containers/baseTypes.h" // B0a：GN_API / uint8
#include "GN_DrawArea.h"          // B0a ②：sDRAW_AREA_/sDRAW_AREA/sDRAW_AREA2 已上提 graphics/（全局作用域包含，自带 namespace）
// GN_Layout.h — UI 布局：靠边方式、自动换行、排列格式与绘制区描述。
//
// 这一层只算位置，不画东西：给定父区域 + 靠边类型（eNEAR_*）+ 排列格式（sARRANGE_FMT），
// 算出子控件应落在哪。控件自己的绘制在 GN_UiBase.h 等文件里。

namespace GNu {

// eNEAR_TYPE/eNEAR_MODE 已上提 graphics/GN_DrawArea.h（B0a ②扩展：GN_Font.h 签名引用，保持 GNu 命名空间）
//获得宽高指定范围在 靠在指定矩型里的正确位置(位置X输出, 位置Y输出, 宽度, 高度, 矩型范围位置X, 位置Y, 矩型宽度, 矩型高度,水平靠位, 垂直靠位)
inline void NearRectRangeGet(int &x_out, int &y_out, int w, int h, int rx, int ry, int rw, int rh, float near_pointU, float near_pointV) {
    x_out = rx + (int)((float)(rw - w) * near_pointU);
    y_out = ry + (int)((float)(rh - h) * near_pointV);
}
//获得宽高指定范围在 靠在指定矩型里的正确位置(位置X输出, 位置Y输出, 宽度, 高度, 矩型范围位置X, 位置Y, 矩型宽度, 矩型高度, 水平靠位 该值会以0~65535映射成0.0f~1.0f来计算, 垂直靠位 该值会以0~65535映射成0.0f~1.0f来计算)
inline void NearRectRangeGet(short &x_out, short &y_out, short w, short h, short rx, short ry, short rw, short rh, unsigned short near_pointU, unsigned short near_pointV) {
    x_out = rx + (short)((int)(rw - w) * near_pointU >> 16);
    y_out = ry + (short)((int)(rh - h) * near_pointV >> 16);
}
}; // namespace GNu
namespace GNg {

// eENTER_TYPE / sARRANGE_FMT / ArrangeFmt 已上提 graphics/GN_DrawArea.h（B0a ②扩展：GN_Font.h 需要）


struct GN_API sDRAW_IN_AREA : public sDRAW_AREA2 //绘制里区
{
    short nmin_x; //横向靠位最小边距
    short nmin_y; //竖向靠位最小边距
    uint8 ntype_x; //横向靠边方式 取值参看 eNEAR_MODE
    uint8 ntype_y; //竖向靠边方式 取值参看 eNEAR_MODE

    sDRAW_IN_AREA();

    //调整外区的宽高使能确保包含整个里区(外区)
    void EnsureInclude(sDRAW_AREA2 *rng);

    //获得里区在外区的起始绘制位置(位置X输出, 位置Y输出, 外区)返回里区与外区调和后的颜色
    unsigned int DrawBeginPosGet(short &x_out, short &y_out, sDRAW_AREA2 *rng);

    //获得里区在外区的绘制范围和颜色(返回受影响后的里区范, 外区)
    void DrawRangeGet(sDRAW_AREA2 &out, sDRAW_AREA2 *rng);
};
// sDRAW_RANGE / DrawRange 已上提 graphics/GN_DrawArea.h（B0a ②扩展：GN_Font.h 需要）


//按排列要求计算所需绘制单元范围数据
int ComputeArrangeRangeData(
    sDRAW_RANGE **p_ranges_buf, //指向排好的范围数据输出缓冲 这会帮您自动管理空间 用完记得要delete []p_ranges_buf
    int &buf_count, //输出缓冲当前可装填范围个数 这会帮您自动管理大小
    char *text, //格式描述文本 例如"hallo\nworld\n" 其中'\n'是要换行
    unsigned short count, //要排列的个数 0为自动按格式描述文本的字数
    int x, //排版矩形筐的坐标X
    int y, //排版矩形筐的坐标Y
    int w, //排版矩形筐的宽度
    int h, //排版矩形筐的高度
    int ofs_x, //筐内X偏移量
    int ofs_y, //筐内Y偏移量
    const sARRANGE_FMT *parame, //排列格式
    uint8 mode, //排列方式 0:适合常规图像或数字0-9排列 1:适合ASCII字符排列  2:适合含有汉字的GB2312字符排列
    float tu_w, //绘制单元截取纹理的U范围
    float tv_h, //绘制单元截取纹理的V范围
    unsigned short *row_sids_out /*[256]*/, //返回每行开头的起始可视ID数据
    unsigned char *row_num_out, //返回排好的行数
    short *tw_out = 0, //如有指定返回排好的内容实际所占宽度
    short *th_out = 0 //如有指定返回排好的内容实际所占高度

); //返回有多少个绘制单元范围 !!现在这功能暂时限制住一行最多排256个 最多排256行
}; //end namespace GNg

#endif //_GN_LAYOUT_H_