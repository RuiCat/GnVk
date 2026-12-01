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
// 引擎入口（Phase B）：收 sIMAGE（vkImageView/vkSampler），空纹理退引擎默认白图；
// blend=true 走混合管线（BLEND mesh）。material.aPbr.w=opacity。
bool GN_VkLayerDrawPBRImg(const sMAT44 &viewProj, const sMAT44 &model, const sVEC3 &cameraPos,
                          const float ambient[4], const void *lightUBO, uint32_t lightUBOSize,
                          const GN3d::sMATERIAL_UBO &material, const sIMAGE *albedoTex,
                          const sIMAGE *normalTex, bool blend, const void *vertices,
                          uint32_t vertexCount, const uint32_t *indices, uint32_t indexCount);
// 引擎叶绘制入口（Phase B）：复用当前 PBR pass 的 scene/light UBO，上层只传 model+材质+纹理。
bool GN_VkLayerDrawPBRPass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                           const sIMAGE *albedoTex, const sIMAGE *normalTex, bool blend,
                           const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                           uint32_t indexCount);
// NonToon P1（lilxyzw, zlib）移植入口：同 set0/set1 契约，片元换 gn3d_nontoon.frag。
// 材质参数走 sMATERIAL_UBO.custom[0..3]（约定见 assets/shaders/gn3d_nontoon.frag 头注释）。
bool GN_VkLayerDrawNonToonPass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                               const sIMAGE *albedoTex, const sIMAGE *normalTex, bool blend,
                               const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                               uint32_t indexCount);
// NonToon 描边 pass（P2）：外扩背面 + 深度写关，aCustom[4] = (widthPx, r, g, b)。
// albedoTex 供 MASK 材质在描边里做同款 alpha test（镂空处不画壳，否则厚块）；空=白图。
bool GN_VkLayerDrawOutlinePass(const sMAT44 &model, const GN3d::sMATERIAL_UBO &material,
                               const sIMAGE *albedoTex, const void *vertices, uint32_t vertexCount,
                               const uint32_t *indices, uint32_t indexCount);
void GN_VkLayerPbrShutdown();
// D0：帧首调用，重置材质槽游标（BeginFrame 已等上一帧 fence，复用安全）。
void GN_VkLayerPbrFrameReset();
// D5：IBL 重烘后刷新 canonical 环境绑定（envPrefilteredView 重建）。
void GN_VkLayerPbrRefreshEnv();
} // namespace GNg
#endif