#ifndef _GN_2DDRAW_H_
#define _GN_2DDRAW_H_
// GN_2Ddraw.h — 引擎级 2D 绘制 API 声明（B0a ③扩展：自 _Vulkan/vkApi2d.inc 上提，move-only）。
//
// 为什么在 graphics/：GN_2D.h（L2）的 inline sIMAGE_OBJ::Show 调 ImageDraw，此前声明在
// vkApi2d.inc（L3）造成 L2→L3 倒置。实现仍在 _Vulkan/vkDraw2d.cpp 等，符号名零变化。
// ImageLoadFromMem 的 VkSamplerAddressMode 参数保留原类型（vulkan.h 是第三方 SDK 头）。

#include "GN_ImageTypes.h" // sIMAGE / P<> / VkSamplerAddressMode
#include "GN_DrawArea.h"   // sDRAW_RANGE

namespace GNg {

// ═══════════════════════════════════════════════════════════
//  2D 绘制 API (替代旧的 OpenGL 绘制)
// ═══════════════════════════════════════════════════════════
void ImageDraw(sIMAGE *img, int x, int y, int w = 0, int h = 0,
               unsigned int color = 0xffffffff, unsigned short texID = 0,
               unsigned short blendmode = 0,
               float u1 = 0.0f, float v1 = 0.0f, float u2 = 0.0f, float v2 = 0.0f);
void ImageDrawRot(sIMAGE *img, int x, int y, int w, int h,
                  float angle, float cx, float cy,
                  unsigned int color, int frame_id);
void ImageDrawMP(sIMAGE *img, sDRAW_RANGE *ranges, int count,
                 unsigned int color, unsigned short blend);
void LineFrame2dDraw(int x, int y, int w, int h, int lw,
                     unsigned int color = 0xffffffff, unsigned short blend = 0);
bool ImageLoad(const char *file, unsigned short num,
               sIMAGE *out, int fmt = 0);
void SetAlphaColorKey(unsigned int color);
void Draw2DAlphaDirectionSet(unsigned char dir = 0);
unsigned char Draw2DAlphaDirectionGet();
void RenderFinish(bool only3d = false);

// 更多绘制/图像 API
P<sIMAGE> ImageLoad(const char *fn, unsigned short num = 1, int fmt = 0);
bool ImageLoad(const char *fn, unsigned short num, sIMAGE *out, int fmt);
bool ImageLoadEx(const char *fn, sIMAGE *out, int w = 0, int h = 0);
void ImageDraw9Square(sIMAGE *img9, int x, int y, int w, int h,
                      unsigned int color, unsigned short blend, uint8 repeat);
void ImageDrawMaskRect(sIMAGE *img, int x, int y, int w, int h,
                       unsigned int color, unsigned short texID,
                       unsigned short blend, const void *rects, unsigned short n = 1);
void ImageDrawRng(sIMAGE *img, int x, int y, int w, int h,
                  unsigned int color, unsigned short texID,
                  unsigned short blend, float scl, int ntype);
void ImageDrawFull(sIMAGE *img, int x, int y, int w, int h,
                   unsigned int color, unsigned short texID,
                   unsigned short blend, float u1, float v1, float u2, float v2);
// 从内存 PNG 载入纹理。srgb=true 时用 R8G8B8A8_SRGB（颜色贴图；采样即线性，无需 shader 解码），
// wrapU/wrapV 为 VkSamplerAddressMode（glTF sampler.wrapS/wrapT：10497→REPEAT、
// 33071→CLAMP_TO_EDGE、33648→MIRRORED_REPEAT；缺省 CLAMP_TO_EDGE 保持 2D/UI 行为）。
bool ImageLoadFromMem(const void *data, int len, sIMAGE *out,
                      bool srgb = false,
                      VkSamplerAddressMode wrapU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                      VkSamplerAddressMode wrapV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE);
void ImageSaveToFile(const char *fn, sIMAGE *img);
bool ImageToData(sIMAGE *img, void *out, int fmt);

}; // namespace GNg
#endif // _GN_2DDRAW_H_
