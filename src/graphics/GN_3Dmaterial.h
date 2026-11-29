#pragma once
#ifndef _GN_3DMATERIAL_H_
#define _GN_3DMATERIAL_H_
// ╔══════════════════════════════════════════════════════════╗
// ║  GN_mini — 3D 材质系统                                  ║
// ║  漫反射/镜面反射/光泽度 + PBR 预留                        ║
// ╚══════════════════════════════════════════════════════════╝

#include "GN_3Dmath.h"

// 前向声明
namespace GNg {
struct sIMAGE;
}

namespace GN3d {

// ═══════════════════════════════════════════════════════════
//  材质 alpha 模式（由导入侧提供，渲染侧已实现 MASK 的 discard）
// ═══════════════════════════════════════════════════════════
// eALPHA_OPAQUE：不裁；eALPHA_MASK：按 aAlphaCutoff 做 alpha test；
// eALPHA_BLEND：前向 PBR 走独立混合管线（srcAlpha/oneMinusSrcAlpha、深度写关、双面），
//               由 cMODEL::DrawPBRSorted 按网格距离远到近绘制（仅网格级排序）。
enum eALPHA_MODE { eALPHA_OPAQUE = 0, eALPHA_MASK = 1, eALPHA_BLEND = 2 };

// ═══════════════════════════════════════════════════════════
//  材质属性 (Blinn-Phong + PBR 共用)
// ═══════════════════════════════════════════════════════════
struct sMATERIAL {
    GNg::sVEC3 aDiffuse; // 漫反射颜色 (默认 0.8, 0.8, 0.8)
    GNg::sVEC3 aSpecular; // 镜面反射颜色 (默认 1.0, 1.0, 1.0)
    float aShininess; // 光泽度 (1-256, 默认 32)
    GNg::sVEC3 aEmissive; // 自发光颜色 (默认 0, 0, 0)
    // 自发光强度（线性 HDR 倍率，默认 0 = 不发光）。>1 时会被 Bloom 抓住。
    // 【历史】aEmissive 曾经是个**死字段**：PBR 的 push constant 只有 albedo/pbrParams 两组，
    // 着色器里没有任何地方引用它，设了不发光（2026-11-25 打通，见 CHANGELOG）。
    float aEmissiveIntensity;
    float aRoughness; // 粗糙度 PBR (0-1, 默认 0.5) — 阶段三使用
    float aMetallic; // 金属度 PBR (0-1, 默认 0.0) — 阶段三使用
    eALPHA_MODE aAlphaMode; // alpha 模式 (默认 eALPHA_OPAQUE)
    float aAlphaCutoff; // alpha test 阈值 (默认 0.5；仅 eALPHA_MASK 生效)
    float aOpacity; // 不透明度 (默认 1.0；eALPHA_BLEND 时控制玻璃透明度，0=全透 1=不透)
    GNg::sIMAGE *aAlbedoTex; // Albedo 纹理 (可选)
    GNg::sIMAGE *aNormalTex; // 法线贴图 (可选)

    sMATERIAL();
    void SetDefault(); // 重置为默认灰色
    void SetWhite(float shininess = 32.0f);
    void SetRed(float shininess = 32.0f);
    void SetGreen(float shininess = 32.0f);
    void SetBlue(float shininess = 32.0f);
    void SetGold(); // 金色金属
    void SetSilver(); // 银色金属
    void SetPlastic(float r, float g, float b, float shininess = 64.0f);
};

// ═══════════════════════════════════════════════════════════
//  GPU Push Constant 材质布局 (与着色器 ModelPC 对齐)
// ═══════════════════════════════════════════════════════════
struct alignas(16) sMATERIAL_PC {
    float model[16]; // 模型矩阵
    float diffuse[4]; // 漫反射 RGB + _pad
    float specular[4]; // 镜面反射 RGB + shininess
};

// P1.5：把 glTF 资产材质（sASSET_MATERIAL）转成渲染材质 sMATERIAL。
// BLEND 时把 baseColorFactor[3]（alpha）接到 aOpacity，使 glTF 半透明真正生效；
// 贴图指针不接（由调用方按 aAlbedoTexture/aNormalTexture 索引自行绑定）。
struct sASSET_MATERIAL; // 前置声明（定义在 GN_3Dasset.h）
void buildMaterialFromAsset(const sASSET_MATERIAL &src, sMATERIAL &out);

} // namespace GN3d
#endif // _GN_3DMATERIAL_H_
