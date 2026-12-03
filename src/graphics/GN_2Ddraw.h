#ifndef _GN_2DDRAW_H_
#define _GN_2DDRAW_H_
// GN_2Ddraw.h — 引擎级 2D 绘制 API 声明（B0a ③扩展：自 _Vulkan/vkApi2d.inc 上提，move-only）。
//
// 为什么在 graphics/：GN_2D.h（L2）的 inline sIMAGE_OBJ::Show 调 ImageDraw，此前声明在
// vkApi2d.inc（L3）造成 L2→L3 倒置。实现仍在 _Vulkan/vkDraw2d.cpp 等，符号名零变化。
// ImageLoadFromMem 的 VkSamplerAddressMode 参数保留原类型（vulkan.h 是第三方 SDK 头）。

#include "GN_ImageTypes.h" // sIMAGE / P<> / VkSamplerAddressMode
#include "GN_DrawArea.h"   // sDRAW_RANGE
#include "GN_2Dmath.h"     // sVEC2（图元 API 参数）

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

// 补充绘制函数
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int color0, unsigned int color1,
                 unsigned int color2, unsigned int color3,
                 unsigned short blend = 0);
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2);
void ImageDrawEx(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int color, unsigned short blend,
                 float angle = 0, float cx = 0.5f, float cy = 0.5f);
void ImageDrawDitherBlur(sIMAGE *img, int x, int y, int w, int h,
                         unsigned int color, unsigned short tid,
                         unsigned short blend, int blur, float dither);
void Draw2DLine(sIMAGE *img, float x1, float y1, float x2, float y2,
                float width, float center);
void TextDraw(void *textArt, const char *text, int x, int y, int w, int h);

// ── 图元补全（2D_LIBRARY_PLAN P1）：CPU 细分 → 既有三角形批，实现在 graphics/GN_2Dprims.cpp ──
// 角度单位=度（与 ImageDrawRot 同口径），0°=+x 轴，屏幕 y 向下。blend 取 eBLEND_MODE。
void Draw2DPoint(float x, float y, float size, unsigned int color, unsigned short blend = 1);
void Draw2DCircle(float cx, float cy, float radius, unsigned int color, unsigned short blend = 1, int segments = 0);
void Draw2DRing(float cx, float cy, float innerR, float outerR, unsigned int color, unsigned short blend = 1, int segments = 0);
void Draw2DArc(float cx, float cy, float radius, float startDeg, float endDeg, float width, unsigned int color, unsigned short blend = 1, int segments = 0);
void Draw2DPolygon(const sVEC2 *pts, int count, unsigned int color, unsigned short blend = 1); // 耳切，支持凹（简单多边形无孔洞）
void Draw2DRoundRect(float x, float y, float w, float h, float radius, unsigned int color, unsigned short blend = 1);
void Draw2DBezier(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float width, unsigned int color, unsigned short blend = 1); // 三次，描边
void Draw2DBezierQuad(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, float width, unsigned int color, unsigned short blend = 1); // 二次，描边

// ── P2 变换重载（Q5 传值）：xf 为 sMAT33 仿射矩阵（行向量口径，平移在第三行；
// 构造用 M33GetMove/M33GetScale/M33GetRot，复合用 MultM33T(A,B)=A 先 B 后）。
// 顶点在 CPU 批组装时过矩阵，着色器零改动；xf=nullptr 与旧签名逐位一致。
// 线宽口径：描边宽度为屏幕像素，不随矩阵缩放（如实登记）。
void ImageDraw(sIMAGE *img, int x, int y, int w, int h, unsigned int color, unsigned short texID, unsigned short blendmode, float u1, float v1, float u2, float v2, const sMAT33 *xf);
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h, unsigned int c0, unsigned int c1, unsigned int c2, unsigned int c3, unsigned short blend, const sMAT33 *xf);
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID, unsigned short blend, float u1, float v1, float u2, float v2, const sMAT33 *xf);
void Draw2DPoint(float x, float y, float size, unsigned int color, unsigned short blend, const sMAT33 *xf);
void Draw2DCircle(float cx, float cy, float radius, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf);
void Draw2DRing(float cx, float cy, float innerR, float outerR, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf);
void Draw2DArc(float cx, float cy, float radius, float startDeg, float endDeg, float width, unsigned int color, unsigned short blend, int segments, const sMAT33 *xf);
void Draw2DPolygon(const sVEC2 *pts, int count, unsigned int color, unsigned short blend, const sMAT33 *xf);
void Draw2DRoundRect(float x, float y, float w, float h, float radius, unsigned int color, unsigned short blend, const sMAT33 *xf);
void Draw2DBezier(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, const sVEC2 &p3, float width, unsigned int color, unsigned short blend, const sMAT33 *xf);
void Draw2DBezierQuad(const sVEC2 &p0, const sVEC2 &p1, const sVEC2 &p2, float width, unsigned int color, unsigned short blend, const sMAT33 *xf);

// ── P3 渐变/填充（2D_LIBRARY_PLAN）：实现在 graphics/GN_2Dgrad.cpp（L2 细分层）──
struct sGRAD_STOP { float pos; unsigned int color; }; // 色标（pos 0..1 单调递增）
// 任意四顶点 + 逐顶点色（径向渐变环带基元；vt[8] 四点，角序同 ImageDraw4P）
void ImageDraw4PColor(sIMAGE *img, float *vt, unsigned int c0, unsigned int c1, unsigned int c2, unsigned int c3, unsigned short blend, float u1, float v1, float u2, float v2);
void ImageDraw4PColor(sIMAGE *img, float *vt, unsigned int c0, unsigned int c1, unsigned int c2, unsigned int c3, unsigned short blend, float u1, float v1, float u2, float v2, const sMAT33 *xf);
// 径向渐变：环带细分顶点色近似（零着色器改动）；innerR 内为纯色盘；rings 默认 8
void Draw2DRadialGradient(float cx, float cy, float innerR, float outerR, unsigned int innerColor, unsigned int outerColor, unsigned short blend = 1, int segments = 0, int rings = 8);
// 多色标线性渐变：色标间条带细分复用四角渐变；vertical=false 水平；任意方向用 xf 矩阵复合
void Draw2DLinearGradient(float x, float y, float w, float h, const sGRAD_STOP *stops, int count, bool vertical = false, unsigned short blend = 1);
// 图案平铺：UV [0,uTiles]×[0,vTiles]；要求图像 wrap=REPEAT（ImageLoadFromMem 可指定；
// CLAMP _WRAP 时边缘拉伸而非平铺——如实登记，不静默改采样器）
void Draw2DTile(sIMAGE *img, int x, int y, int w, int h, float uTiles, float vTiles, unsigned short blend = 1);

// ── P4 stencil 路径剪裁（Q2=stencil；位平面嵌套 ≤8 层；实现在 _Vulkan/vkClip2d.cpp）──
// push 第 k 层 = 与前 k-1 层求交（测试旧位 EQUAL + 写新位 REPLACE）；pop 只改测试掩码无需重写。
// 只在屏幕 2D pass 内有效（RT 趟无 stencil 附件，返回 false）；矩形剪裁仍走 ScissorRectSetup，
// 两者可复合（求交）。掩码写入趟 colorWriteMask=0，不污染颜色。
bool ClipPath2DPush(const sVEC2 *pts, int count);            // 多边形（耳切，支持凹）
bool ClipPath2DPushCircle(float cx, float cy, float r);      // 圆
bool ClipPath2DPushRoundRect(float x, float y, float w, float h, float r); // 圆角矩形
// c4a（canvas-c0-c7）evenodd/孔洞多轮廓剪裁：stencil INVERT 奇偶写入（每片元翻转一次）。
// 轮廓编码：pts 为轮廓顶点拼接；contourEnds[i] = 第 i 条轮廓末点下标+1（pts[prev..end) 闭合，
// 耳切支持凹）。rule：0=nonzero / 1=evenodd（与 eCANVAS_FILL_RULE 同值）。
// 孔洞=外轮廓+内轮廓各翻转一次（区域内覆 0 次=外，1 次=实，2 次=孔）。
// 与旧 ClipPath2DPush 兼容：新层仍与前 k-1 层求交（测试旧位 EQUAL），pop 只改测试掩码。
// 边界（如实登记）：nonzero 对非自交、非交叉轮廓精确（按包含链绕数和选择翻转轮廓）；
// 自交/交叉轮廓按 evenodd（XOR 覆盖）近似，与严格绕数和 nonzero 有差异——位平面机制无
// 全字节 INCR/DECR。≤8 层与 RT 无 stencil 返回 false 口径同旧 push。
bool ClipPath2DPushEx(const sVEC2 *pts, int count, const int *contourEnds, int contourCount, int rule);
void ClipPath2DPop();      // 弹出一层
void ClipPath2DReset();    // 清空全部层（帧首/pass 首自动调用）
bool ClipPath2DActive();

}; // namespace GNg
#endif // _GN_2DDRAW_H_
