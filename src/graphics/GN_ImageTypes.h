#ifndef _GN_IMAGETYPES_H_
#define _GN_IMAGETYPES_H_
// GN_ImageTypes.h — sIMAGE 完整定义（B0a ③：自 _Vulkan/vkImageTypes.inc 上提，move-only）。
//
// 为什么在 graphics/：GN_2D.h / GN_2Dscene.h（L2）需要 sIMAGE 完整定义，此前它在
// vkImageTypes.inc（L3，由 GN_Vk.h 包含）造成 L2→L3 倒置。Vulkan 句柄成员保留原类型
//（<vulkan/vulkan.h> 是第三方 SDK 头，不是引擎层，不构成分层违规）。
// 实现仍在 _Vulkan/vkImage.cpp 等，符号名零变化。

#include <vulkan/vulkan.h>
#include "GN_Array.h"             // P<sIMAGE>
#include "containers/baseTypes.h" // uint8

namespace GNg {

// ═══════════════════════════════════════════════════════════
//  sIMAGE — 图像 (完整定义，替代旧 _Graphics/GN_G2D.h 中的定义)
// ═══════════════════════════════════════════════════════════
struct sIMAGE {
    int width, height;
    float uRange, vRange;
    unsigned int texnum;
    char *fileName;
    bool hasMipmap, add_0000, cloneImg;
    int cFormat; // 颜色格式
    unsigned int *texture; // 纹理ID数组 (Vulkan 中为 VkImageView 索引)

    // Vulkan 资源
    VkImage vkImage;
    VkDeviceMemory vkImageMemory;
    VkImageView vkImageView;
    VkSampler vkSampler;
    VkDescriptorSet vkDescriptorSet;
    bool vkIsLinear; // LINEAR tiling: 零GPU操作直接CPU写入(视频用)
    bool vkSrgb;     // true: 纹理格式用 R8G8B8A8_SRGB（硬件解码 sRGB→线性；3D 颜色贴图应开启，法线/ORM 贴图保持 false）
    VkSamplerAddressMode vkWrapU; // 采样寻址 U（默认 CLAMP_TO_EDGE；glTF 10497=REPEAT、33071=CLAMP、33648=MIRRORED_REPEAT）
    VkSamplerAddressMode vkWrapV; // 采样寻址 V（同上）
    bool skipDefer; // 跳过延迟上传(FreeType字体atlas等需即时更新)
    void *z__attrb;

    static sIMAGE *zRTexture;

    sIMAGE();
    ~sIMAGE();
    sIMAGE &operator=(const sIMAGE &s);
    sIMAGE(const sIMAGE &s);
    // 释放 GPU 资源（image / memory / view / sampler）。
    // 与其他类型对齐的规范名：`Release()` 在本类型历史上就等于“释放 GPU”，
    // 而 `sMESH::Release()` 却是“释放 CPU”——同名反义。新代码请用 ReleaseGPU()。
    // Release() 保留为等价别名（现有 56 处调用与析构函数都依赖它）。
    // 设备已销毁时会跳过所有 vkDestroy*，只把句柄清空（见 GN_VkDeviceAlive）。
    void ReleaseGPU();
    void Release(bool immed = false); // 兼容别名：等价于 ReleaseGPU()
    void InitToData(char *filename, unsigned short imgnum = 1, int fmt = 0,
                    bool mip = false, unsigned char lv = 1);
    void CreateEmptyToData(int w, int h, unsigned short imgnum = 0, int fmt = 0,
                           unsigned char lv = 1, bool mip = false, bool immed = false);
    static bool RenderTargetSupport();
    static void *RenderTargetGet(sIMAGE *img = 0);
    // P5：msaa=采样数(1/2/4)；is3d=深度附件；isnew=true 清空(CLEAR)/false 保留(LOAD)。
    // 默认 isnew=true 与旧实现恒 CLEAR 逐位一致（旧默认 false 是名不副实，Q3 裁决实现）。
    void BeginRender(int msaa = 0, bool is3d = false, bool isnew = true);
    void EndRender();
    void CopyOut(sIMAGE *dst);
    P<sIMAGE> CopyOut(int x, int y, int w, int h, bool alphaOnly = false, bool flipY = false);
    P<sIMAGE> CopyOut();
    void DataFill(uint8 *data = 0, int fmt = 0, int w = 0, int h = 0, int sw = 0, int sh = 0, unsigned short *texid = 0, bool mip = false);
    uint8 *DataGet(int *w = 0, int *h = 0, int *fmt = 0);
    uint8 *DataGetEx(int x, int y, int w, int h, unsigned short *fmt = 0, bool flip = false);
    uint8 *DataGet(int *w, short &h, short &x, short &y, short &rw, unsigned short &fmt, bool flip);
};


extern GN_API sIMAGE Image; //默认空图像 - 未初始化分配空间（B0a 自 GN_2D.h 移入，定义仍在原 .cpp）

}; // namespace GNg
#endif // _GN_IMAGETYPES_H_
