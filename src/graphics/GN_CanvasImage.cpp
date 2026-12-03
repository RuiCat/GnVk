// GN_CanvasImage.cpp — 画布图像消费（canvas-c0-c7 C5，L2）。
//
// 职责：把 sCANVAS_STATE 的图像绘制按值映射到既有 2D 公共面——CanvasDrawImage 复用库
// ImageDraw xf 重载（GN_2Ddraw.h:93；源像素矩形换算成 UV，矩阵/alpha/blend 全走既有参数）；
// CanvasDrawImage9Square 复用库 ImageDraw9Square（GN_2D.h:143）的 9 宫格布局。纹理源一律
// 传源图（非画布目标，M-known-defects-60 修复教训：纯色 nullptr、图像传源图）。
// 库 9Square 无 xf 重载：单位矩阵直通库实现（逐位一致）；非单位矩阵按库同序 slice 逐片
// ImageDraw xf（四角/四边/中间，repeat 语义同库），如实登记扩展路径。
// always-on 守卫（C20/D2）：空图/空目标/退化目标/源矩形空集/9 宫格目标小于 2 倍图宽高 =
// GN_LogErr + CanvasImageGuardViolations 计数 + no-op（不静默画错、不 OOB）。
#include "GN_Canvas.h"
#include "GN_2D.h"     // ImageDraw9Square
#include "GN_2Ddraw.h" // ImageDraw xf 重载（P2 传值）
#include "GN_File.h"   // GN_LogErr

#include <cmath>

namespace GNg {

namespace {
// C5 图像守卫计数（空图/空目标/退化目标/源矩形空集/9 宫格尺寸不足；进程级，验收断言用）。
unsigned int sImageGuardViolations = 0;

// 9 宫格 slice 发射帮助：库 ImageDraw9Square 无 xf 重载，非单位阵路径按库同序逐片
// ImageDraw（矩阵按值传，Q5），UV=0 时走 texnum>1 图集的整帧口径（与库一致）。
void canvasImage9Slice(sIMAGE *img, int x, int y, int w, int h, unsigned short texID,
                       float u, float v, unsigned int color, unsigned short blend,
                       const sMAT33 *xf) {
    ImageDraw(img, x, y, w, h, color, texID, blend, 0.0f, 0.0f, u, v, xf);
}
} // namespace

unsigned int cCANVAS2D::CanvasImageGuardViolations() { return sImageGuardViolations; }

void cCANVAS2D::CanvasDrawImage(sIMAGE *img, const sRECT *srcRect, const sRECT *dstRect,
                                unsigned int color) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasDrawImage: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (!img || !img->vkImageView || !dstRect) {
        ++sImageGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasDrawImage: 空图像/空目标矩形（守卫 #%u）", sImageGuardViolations);
        return;
    }
    const int dstW = dstRect->right - dstRect->left;
    const int dstH = dstRect->bottom - dstRect->top;
    if (dstW <= 0 || dstH <= 0) {
        ++sImageGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasDrawImage: 退化目标矩形（%dx%d，守卫 #%u）", dstW, dstH,
                  sImageGuardViolations);
        return;
    }
    // 图集网格与库 imageDrawImpl 同口径：9=3×3，<=2=N×1，其余 ceil(sqrt) 网格。
    int gridCols = 1, gridRows = 1;
    if (img->texnum > 1) {
        if (img->texnum == 9) {
            gridCols = 3;
            gridRows = 3;
        } else if (img->texnum <= 2) {
            gridCols = (int)img->texnum;
            gridRows = 1;
        } else {
            gridCols = (int)std::ceil(std::sqrt((float)img->texnum));
            gridRows = (int)std::ceil((float)img->texnum / (float)gridCols);
        }
    }
    // 源矩形：nullptr=整幅源图（多帧图集=第 0 帧，与库 ImageDraw texID=0 口径一致）；
    // 非空按图像边界钳制（越界不采样到边界外），钳制后空集拒绝。
    sRECT src;
    if (srcRect) {
        const int left = srcRect->left > 0 ? srcRect->left : 0;
        const int top = srcRect->top > 0 ? srcRect->top : 0;
        const int right = srcRect->right < img->width ? srcRect->right : img->width;
        const int bottom = srcRect->bottom < img->height ? srcRect->bottom : img->height;
        if (right <= left || bottom <= top) {
            ++sImageGuardViolations;
            GN_LogErr("cCANVAS2D::CanvasDrawImage: 源矩形空集（守卫 #%u）", sImageGuardViolations);
            return;
        }
        src.Init(left, top, right, bottom);
    } else if (img->texnum > 1) {
        src.Init(0, 0, img->width / gridCols, img->height / gridRows);
    } else {
        src.Init(0, 0, img->width, img->height);
    }
    // UV 口径：库 imageDrawImpl 对 texnum>1 的图集走「texID 选帧 + 帧内归一化 UV」，
    // texnum==1 走 uRange 单位。画布 srcRect 统一是源图像素坐标：多帧图集先按库同口径
    // 网格定位帧（9=3×3，<=2=N×1，其余 ceil(sqrt) 网格），源矩形必须落在单帧内
    //（跨帧源矩形不可用 ImageDraw 表达 → 守卫拒绝，如实登记），再换算成帧内 0..1。
    unsigned short texID = 0;
    float u1, v1, u2, v2;
    if (img->texnum > 1) {
        const float fw = (float)img->width / (float)gridCols;
        const float fh = (float)img->height / (float)gridRows;
        const int col = (int)((float)src.left / fw);
        const int row = (int)((float)src.top / fh);
        if (col < 0 || row < 0 || col >= gridCols || row >= gridRows ||
            (float)src.right > (float)(col + 1) * fw + 1e-4f ||
            (float)src.bottom > (float)(row + 1) * fh + 1e-4f) {
            ++sImageGuardViolations;
            GN_LogErr("cCANVAS2D::CanvasDrawImage: 跨帧源矩形不支持（texnum=%u，守卫 #%u）",
                      img->texnum, sImageGuardViolations);
            return;
        }
        texID = (unsigned short)(row * gridCols + col);
        u1 = ((float)src.left - (float)col * fw) / fw;
        v1 = ((float)src.top - (float)row * fh) / fh;
        u2 = ((float)src.right - (float)col * fw) / fw;
        v2 = ((float)src.bottom - (float)row * fh) / fh;
    } else {
        const float fw = img->uRange / (float)img->width, fh = img->vRange / (float)img->height;
        u1 = (float)src.left * fw;
        v1 = (float)src.top * fh;
        u2 = (float)src.right * fw;
        v2 = (float)src.bottom * fh;
    }
    // 纹理源=源图（M-known-defects-60）；alpha 折入 color 字节、blend 透传、矩阵按值传。
    ImageDraw(img, dstRect->left, dstRect->top, dstW, dstH,
              canvasFoldAlpha(color, aState.aGlobalAlpha), texID, aState.aBlend,
              u1, v1, u2, v2, &aState.aTransform);
}

void cCANVAS2D::CanvasDrawImage9Square(sIMAGE *img, const sRECT *dstRect, unsigned char repeat,
                                       unsigned int color) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasDrawImage9Square: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (!img || !img->vkImageView || !dstRect) {
        ++sImageGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasDrawImage9Square: 空图像/空目标矩形（守卫 #%u）",
                  sImageGuardViolations);
        return;
    }
    const int x = dstRect->left;
    const int y = dstRect->top;
    const int w = dstRect->right - dstRect->left;
    const int h = dstRect->bottom - dstRect->top;
    if (w <= 0 || h <= 0) {
        ++sImageGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasDrawImage9Square: 退化目标矩形（%dx%d，守卫 #%u）", w, h,
                  sImageGuardViolations);
        return;
    }
    const unsigned int c = canvasFoldAlpha(color, aState.aGlobalAlpha);
    const unsigned short blend = aState.aBlend;
    if (img->texnum != 9) { // 库口径回退：非 9 宫格图按单幅绘制（不改变既有行为）
        ImageDraw(img, x, y, w, h, c, 0, blend, 0.0f, 0.0f, 0.0f, 0.0f, &aState.aTransform);
        return;
    }
    const int imgW = img->width, imgH = img->height;
    if (w < imgW + imgW || h < imgH + imgH) {
        ++sImageGuardViolations;
        GN_LogErr("cCANVAS2D::CanvasDrawImage9Square: 目标 %dx%d 小于 2 倍图 %dx%d（守卫 #%u）",
                  w, h, imgW, imgH, sImageGuardViolations);
        return;
    }
    if (canvasTransformIsIdentity(aState.aTransform)) {
        ImageDraw9Square(img, x, y, w, h, c, blend, repeat); // 库 9 宫格布局，逐位一致
        return;
    }
    // 非单位矩阵：库 9Square 无 xf 重载，按库同序 slice 逐片 ImageDraw xf（矩阵按值传）。
    const int cw = w - imgW - imgW;
    const int ch = h - imgH - imgH;
    const int x1 = x + imgW, y1 = y + imgH, x2 = x + w - imgW, y2 = y + h - imgH;
    float u = img->uRange, v = img->vRange;
    if (repeat & 1) {
        u = (float)cw / (float)imgW;
        v = (float)ch / (float)imgH;
    }
    if (repeat < 2)
        canvasImage9Slice(img, x1, y1, cw, ch, 4, u, v, c, blend, &aState.aTransform); // 中间
    canvasImage9Slice(img, x, y, imgW, imgH, 0, 0.0f, 0.0f, c, blend, &aState.aTransform); // 左上
    canvasImage9Slice(img, x2, y, imgW, imgH, 2, 0.0f, 0.0f, c, blend, &aState.aTransform); // 右上
    canvasImage9Slice(img, x, y2, imgW, imgH, 6, 0.0f, 0.0f, c, blend, &aState.aTransform); // 左下
    canvasImage9Slice(img, x2, y2, imgW, imgH, 8, 0.0f, 0.0f, c, blend, &aState.aTransform); // 右下
    canvasImage9Slice(img, x1, y, cw, imgH, 1, 0.0f, 0.0f, c, blend, &aState.aTransform); // 上边
    canvasImage9Slice(img, x, y1, imgW, ch, 3, 0.0f, 0.0f, c, blend, &aState.aTransform); // 左边
    canvasImage9Slice(img, x2, y1, imgW, ch, 5, 0.0f, 0.0f, c, blend, &aState.aTransform); // 右边
    canvasImage9Slice(img, x1, y2, cw, imgH, 7, 0.0f, 0.0f, c, blend, &aState.aTransform); // 下边
}

} // namespace GNg