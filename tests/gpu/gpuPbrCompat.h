#ifndef GPU_PBR_COMPAT_H
#define GPU_PBR_COMPAT_H
// D4：测试用 canonical PBR drop-in，签名与 legacy GN_VkDraw3DPBR 完全一致，内部组装
// sMATERIAL_UBO 走 GN_VkLayerDrawPBRPass（复用当前 pass 的 scene/light UBO）。
// 须在 GN_VkBegin3DPassPBR/GN_VkBegin3DPass 内调用。legacy 删除后测试仍经此走 canonical。
#include <GN.h>
#include "GN_Vk.h"
#include "GN_RenderPipeline.h"
#include "vkLayerPbr.h"
#include <cstring>

namespace GpuCheck {
inline bool DrawPbrCanonical(const void *vertices, uint32_t vertexCount, const uint32_t *indices,
                             uint32_t indexCount, const GNg::sMAT44 *modelMatrix, float diffuseR,
                             float diffuseG, float diffuseB, float roughness = 0.5f,
                             float metallic = 0.0f, float ao = 1.0f,
                             const GNg::sIMAGE *albedoTex = nullptr,
                             const GNg::sIMAGE *normalTex = nullptr, float alphaCutoff = 0.0f,
                             bool alphaBlend = false, float emissiveR = 0.0f,
                             float emissiveG = 0.0f, float emissiveB = 0.0f,
                             float emissiveIntensity = 0.0f, float opacity = 1.0f) {
    GN3d::sMATERIAL_UBO mat;
    std::memset(&mat, 0, sizeof(mat));
    mat.aAlbedo[0] = diffuseR;
    mat.aAlbedo[1] = diffuseG;
    mat.aAlbedo[2] = diffuseB;
    mat.aAlbedo[3] = alphaCutoff;
    mat.aPbr[0] = roughness;
    mat.aPbr[1] = metallic;
    mat.aPbr[2] = ao;
    mat.aPbr[3] = opacity;
    mat.aEmissive[0] = emissiveR;
    mat.aEmissive[1] = emissiveG;
    mat.aEmissive[2] = emissiveB;
    mat.aEmissive[3] = emissiveIntensity;
    return GNg::GN_VkLayerDrawPBRPass(*modelMatrix, mat, albedoTex, normalTex, alphaBlend, vertices,
                                      vertexCount, indices, indexCount);
}
} // namespace GpuCheck
#endif