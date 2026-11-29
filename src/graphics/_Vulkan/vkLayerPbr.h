#ifndef _VK_LAYER_PBR_H_
#define _VK_LAYER_PBR_H_
// vkLayerPbr.h — canonical 纹理 PBR 绘制闭环（Phase A1）。
#include <GN.h>
#include "GN_Vk.h"
namespace GNg {
// 在 3D pass 内绘制一个纹理 PBR 网格（canonical set0 scene+light / set1 material+纹理）。
// albedoTex/normalTex 须非空且含有效 view/sampler（GN_VkCreateTextureRGBA8 产物）。
bool GN_VkLayerDrawPBR(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                       const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                       const GN3d::sMATERIAL_UBO &material, const sTEXTURE_GPU *albedoTex,
                       const sTEXTURE_GPU *normalTex, const void *vertices, uint32_t vertexCount,
                       const uint32_t *indices, uint32_t indexCount);
void GN_VkLayerPbrShutdown();
} // namespace GNg
#endif