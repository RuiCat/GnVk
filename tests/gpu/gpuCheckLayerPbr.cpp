// gpuCheckLayerPbr.cpp — Phase A1 canonical 纹理 PBR 功能验收。
//
// 覆盖三条：
//   1) layer.pbr.textured：红色 albedo 纹理 + 方向光 → 中心红色受光（r>g/b）；换绿纹理 → 绿。
//   2) layer.pbr.normalMap：非平面法线贴图改变受光（与平面法线像素不同），证明 TBN 法线贴图生效。
//   3) layer.pbr.invalid：空顶点/空纹理/光 UBO 过小/pass 外调用返回 false。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "GN_3Dlight.h"
#include "GN_3Dtexture.h"
#include "vkLayerPbr.h"

#include "gpuCheckLayerPbr.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

const float kTol = 0.06f;

std::vector<uint8_t> solidPixels(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b,
                                 uint8_t a = 255) {
    std::vector<uint8_t> p((size_t)w * h * 4u);
    for(size_t i = 0; i < p.size(); i += 4u) {
        p[i] = r;
        p[i + 1] = g;
        p[i + 2] = b;
        p[i + 3] = a;
    }
    return p;
}

void makeQuad(GNg::VkVertex3D quad[4]) {
    const float xs[4] = {-0.5f, 0.5f, 0.5f, -0.5f};
    const float ys[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
    const float us[4] = {0.0f, 1.0f, 1.0f, 0.0f};
    const float vs[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    for(int i = 0; i < 4; ++i) {
        std::memset(&quad[i], 0, sizeof(quad[i]));
        quad[i].px = xs[i];
        quad[i].py = ys[i];
        quad[i].pz = 0.5f;
        quad[i].nz = 1.0f;
        quad[i].tx = 1.0f;
        quad[i].u = us[i];
        quad[i].v = vs[i];
    }
}

GN3d::sLIGHT_UBO makeDirLight() {
    GN3d::sLIGHT_UBO ubo;
    std::memset(&ubo, 0, sizeof(ubo));
    ubo.lights[0].color[0] = 1.0f;
    ubo.lights[0].color[1] = 1.0f;
    ubo.lights[0].color[2] = 1.0f;
    ubo.lights[0].color[3] = 1.0f; // intensity
    ubo.lights[0].position[3] = 0.0f; // 方向光
    ubo.lights[0].direction[2] = -1.0f; // 指向 -z ⇒ 表面 +z 受光
    ubo.lights[0].direction[3] = 0.0f; // shadowType=0 无阴影
    ubo.lights[0].attenuation[0] = 1.0f;
    ubo.ambientLight[0] = 1.0f;
    ubo.ambientLight[1] = 1.0f;
    ubo.ambientLight[2] = 1.0f;
    ubo.ambientLight[3] = 1.0f;
    ubo.lightCount = 1.0f;
    return ubo;
}

GN3d::sMATERIAL_UBO makeMaterial() {
    GN3d::sMATERIAL_UBO mat;
    std::memset(&mat, 0, sizeof(mat));
    mat.aAlbedo[0] = 1.0f;
    mat.aAlbedo[1] = 1.0f;
    mat.aAlbedo[2] = 1.0f;
    mat.aAlbedo[3] = 0.0f; // alphaCutoff 0
    mat.aPbr[0] = 0.5f; // roughness
    mat.aPbr[1] = 0.0f; // metallic
    mat.aPbr[2] = 1.0f; // ao
    mat.aPbr[3] = 1.0f; // opacity（默认不透明）
    return mat;
}

// 渲染一帧纹理 PBR 四边形并回读中心像素。
bool drawAndRead(const GNg::sTEXTURE_GPU &albedo, const GNg::sTEXTURE_GPU &normal,
                 const GN3d::sMATERIAL_UBO &mat, sFLOAT_PIXEL &center) {
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indices[6] = {0, 2, 1, 0, 3, 2}; // BA：CCW-front，与 legacy PBR 剔除一致
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const float ambient[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const bool drew = GNg::GN_VkLayerDrawPBR(identity, identity, eye, ambient, &light,
                                             sizeof(light), mat, &albedo, &normal, quad, 4, indices, 6);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(!drew) return false;
    const int width = (int)Extent().width, height = (int)Extent().height;
    std::vector<uint8_t> pixels;
    if(!ReadSwapchain(0, 0, width, height, pixels)) return false;
    center = SampleSwapchain(pixels, width, width / 2, height / 2);
    return true;
}

void reportTextured() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU redTex, greenTex, flatNormal;
    const auto red = solidPixels(8, 8, 255, 0, 0);
    const auto green = solidPixels(8, 8, 0, 255, 0);
    const auto flat = solidPixels(8, 8, 128, 128, 255); // 切线空间 (0,0,1)
    if(!GNg::GN_VkCreateTextureRGBA8(red.data(), 8, 8, sampler, redTex) ||
       !GNg::GN_VkCreateTextureRGBA8(green.data(), 8, 8, sampler, greenTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.textured", "texture create failed");
        return;
    }
    const GN3d::sMATERIAL_UBO mat = makeMaterial();
    sFLOAT_PIXEL redCenter{}, greenCenter{};
    const bool okR = drawAndRead(redTex, flatNormal, mat, redCenter);
    const bool okG = drawAndRead(greenTex, flatNormal, mat, greenCenter);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "red=%.2f,%.2f,%.2f green=%.2f,%.2f,%.2f (exp red r>g/b, green g>r/b)",
                  redCenter.r, redCenter.g, redCenter.b, greenCenter.r, greenCenter.g, greenCenter.b);
    const bool redOk = okR && redCenter.r > redCenter.g + 0.1f && redCenter.r > redCenter.b + 0.1f &&
                       redCenter.r > 0.15f;
    const bool greenOk = okG && greenCenter.g > greenCenter.r + 0.1f &&
                         greenCenter.g > greenCenter.b + 0.1f && greenCenter.g > 0.15f;
    if(redOk && greenOk) ReportPass("layer.pbr.textured", detail);
    else ReportFail("layer.pbr.textured", detail);
    GNg::GN_VkDestroyTexture(redTex);
    GNg::GN_VkDestroyTexture(greenTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

void reportNormalMap() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU redTex, flatNormal, tiltedNormal;
    const auto red = solidPixels(8, 8, 255, 0, 0);
    const auto flat = solidPixels(8, 8, 128, 128, 255); // (0,0,1)
    const auto tilted = solidPixels(8, 8, 255, 128, 128); // (1,0,0) 切线空间 ⇒ 法线偏向 +X
    if(!GNg::GN_VkCreateTextureRGBA8(red.data(), 8, 8, sampler, redTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal) ||
       !GNg::GN_VkCreateTextureRGBA8(tilted.data(), 8, 8, sampler, tiltedNormal)) {
        ReportFail("layer.pbr.normalMap", "texture create failed");
        return;
    }
    const GN3d::sMATERIAL_UBO mat = makeMaterial();
    sFLOAT_PIXEL flatCenter{}, tiltedCenter{};
    const bool okF = drawAndRead(redTex, flatNormal, mat, flatCenter);
    const bool okT = drawAndRead(redTex, tiltedNormal, mat, tiltedCenter);
    const float diff = std::fabs(flatCenter.r - tiltedCenter.r) +
                       std::fabs(flatCenter.g - tiltedCenter.g) +
                       std::fabs(flatCenter.b - tiltedCenter.b);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "flat=%.2f,%.2f,%.2f tilted=%.2f,%.2f,%.2f diff=%.3f",
                  flatCenter.r, flatCenter.g, flatCenter.b, tiltedCenter.r, tiltedCenter.g,
                  tiltedCenter.b, diff);
    if(okF && okT && diff > 0.05f) ReportPass("layer.pbr.normalMap", detail);
    else ReportFail("layer.pbr.normalMap", detail);
    GNg::GN_VkDestroyTexture(redTex);
    GNg::GN_VkDestroyTexture(flatNormal);
    GNg::GN_VkDestroyTexture(tiltedNormal);
}

// A2 skybox IBL 功能验收：metallic 改变 F0/kD ⇒ IBL 漫反射/镜面分配不同，渲染色应可区分。
// （不依赖 legacy 精确 parity——后者受 composite/GI 状态影响，全量 parity 留 A2 后续。）
void reportIbl() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 128, 128, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.ibl", "texture create failed");
        return;
    }
    GN3d::sMATERIAL_UBO dielectric = makeMaterial(); // metallic 0
    GN3d::sMATERIAL_UBO metal = makeMaterial();
    metal.aPbr[1] = 1.0f; // metallic 1 ⇒ F0=albedo, kD=0
    sFLOAT_PIXEL diCenter{}, metalCenter{};
    const bool okD = drawAndRead(whiteTex, flatNormal, dielectric, diCenter);
    const bool okM = drawAndRead(whiteTex, flatNormal, metal, metalCenter);
    const float diff = std::fabs(diCenter.r - metalCenter.r) +
                       std::fabs(diCenter.g - metalCenter.g) +
                       std::fabs(diCenter.b - metalCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "dielectric=%.3f,%.3f,%.3f metal=%.3f,%.3f,%.3f diff=%.4f (exp>0.05)",
                  diCenter.r, diCenter.g, diCenter.b, metalCenter.r, metalCenter.g, metalCenter.b,
                  diff);
    if(okD && okM && diff > 0.05f) ReportPass("layer.pbr.ibl", detail);
    else ReportFail("layer.pbr.ibl", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 线性 HDR parity：legacy 与 canonical 都 resolve→hdrImage，读 hdrImage（绕过 composite
// 色调映射）对比中心线性 HDR。同几何/光/材质/skybox，直光+skybox IBL 公式对齐 ⇒ 应接近。
void reportParityHdr() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    // 平面法线需线性 (0.5,0.5,1.0)；sRGB 纹理须用 188（0.5 线性→sRGB≈0.735→188），
    // 否则 128 解码为 0.216 线性 ⇒ 法线偏斜，与 legacy 默认平面法线不一致。
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityHdr", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };

    // legacy
    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &identity, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    // canonical
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, identity, eye, light.ambientLight, &light, sizeof(light),
                               mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.3f,%.3f,%.3f canonHDR=%.3f,%.3f,%.3f diff=%.4f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityHdr", detail);
    else ReportFail("layer.pbr.parityHdr", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 split-sum IBL parity（GI>0）：启用 GI，legacy 与 canonical 都走 SH9+预滤波+BRDF LUT
// 分支，读线性 hdrImage 对比。结束后关 GI 恢复默认（避免影响后续站点）。
void reportParityGi() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityGi", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };
    GNg::GN_VkEnableGI(true); // 开 GI ⇒ split-sum 分支
    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &identity, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, identity, eye, light.ambientLight, &light, sizeof(light),
                               mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    GNg::GN_VkEnableGI(false); // 恢复默认（GI 关）
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.3f,%.3f,%.3f canonHDR=%.3f,%.3f,%.3f diff=%.4f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityGi", detail);
    else ReportFail("layer.pbr.parityGi", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 CSM 阴影 parity：遮挡器 z=0.3 投影到阴影图，接收器 z=0.7 中心被遮挡（shadow≈0）。
// lightVP=identity、shadowType=1、单级；legacy 与 canonical 同阴影图 + PCSS ⇒ 线性 HDR 应接近。
void reportParityShadow() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityShadow", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    for(int i = 0; i < 4; ++i) quad[i].pz = 0.0f; // 用 model 平移控制深度
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    const uint32_t indicesAB[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity, occluderModel, receiverModel;
    GNg::Mat44Identity(&identity);
    GNg::Mat44Identity(&occluderModel);
    occluderModel.m[14] = 0.3f;
    GNg::Mat44Identity(&receiverModel);
    receiverModel.m[14] = 0.7f;
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sLIGHT_UBO light = makeDirLight();
    light.lights[0].direction[3] = 1.0f; // shadowType=1（CSM）
    GNg::Mat44Identity((GNg::sMAT44 *)light.shadowLightVP[0]);
    light.shadowParams[0] = 2048.0f;
    light.shadowParams[1] = 1.0f; // 单级
    light.shadowTexelWorld[0] = 0.001f;
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };
    auto shadowPass = [&]() {
        GNg::GN_VkShadowPassBegin(&identity, 0);
        GNg::GN_VkShadowDraw(quad, 4, indicesAB, 6, &occluderModel);
        GNg::GN_VkShadowPassEnd();
    };

    // legacy
    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        shadowPass();
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &receiverModel, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    // canonical
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        shadowPass();
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, receiverModel, eye, light.ambientLight, &light,
                               sizeof(light), mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.3f,%.3f,%.3f canonHDR=%.3f,%.3f,%.3f diff=%.4f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityShadow", detail);
    else ReportFail("layer.pbr.parityShadow", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 天气雾 parity：设 fog density=2（AP 关），legacy 与 canonical 同 fogAmountAt ⇒ 线性 HDR 接近。
void reportParityFog() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityFog", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };
    // 开雾：density=2、maxOpacity=1、AP 关（atmosphere2.w=0）。
    GNg::sFOG_UBO fog;
    std::memset(&fog, 0, sizeof(fog));
    fog.aColor[0] = 0.5f;
    fog.aColor[1] = 0.6f;
    fog.aColor[2] = 0.7f;
    fog.aColor[3] = 1.0f;
    fog.aParams[0] = 2.0f; // density
    fog.aParams[3] = 1.0f; // maxOpacity
    GNg::GN_VkSetFog(fog);

    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &identity, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, identity, eye, light.ambientLight, &light, sizeof(light),
                               mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    // 恢复无雾。
    std::memset(&fog, 0, sizeof(fog));
    GNg::GN_VkSetFog(fog);
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.3f,%.3f,%.3f canonHDR=%.3f,%.3f,%.3f diff=%.4f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityFog", detail);
    else ReportFail("layer.pbr.parityFog", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 空气透视 AP parity：开 AP（atmosphere2.w=1 + 太阳强度>0），legacy 与 canonical 同
// applyAerialPerspective（共享 transmittanceLut）⇒ 线性 HDR 接近。短距离 AP 量级小但路径一致。
void reportParityAp() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityAp", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };
    // 开 AP：太阳方向 + 强度、地面/大气半径、相机高度、开关=1、maxOpacity=1。
    GNg::sFOG_UBO fog;
    std::memset(&fog, 0, sizeof(fog));
    fog.aAtmosphere[0] = 0.0f;
    fog.aAtmosphere[1] = 1.0f; // 太阳向上
    fog.aAtmosphere[2] = 0.0f;
    fog.aAtmosphere[3] = 1.0f; // 太阳强度
    fog.aAtmosphere2[0] = 6360000.0f; // 地面半径
    fog.aAtmosphere2[1] = 6420000.0f; // 大气顶
    fog.aAtmosphere2[2] = 0.0f;       // 相机高度
    fog.aAtmosphere2[3] = 1.0f;       // AP 开关
    fog.aParams[3] = 1.0f;            // maxOpacity
    GNg::GN_VkSetFog(fog);

    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &identity, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, identity, eye, light.ambientLight, &light, sizeof(light),
                               mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    std::memset(&fog, 0, sizeof(fog));
    GNg::GN_VkSetFog(fog); // 恢复
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.4f,%.4f,%.4f canonHDR=%.4f,%.4f,%.4f diff=%.5f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityAp", detail);
    else ReportFail("layer.pbr.parityAp", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

// A2 cube 阴影 parity：点光 z=0.8、遮挡器 z=0.6、接收器 z=0.5，shadowType=2、
// cubeShadowRange[0]=(0.05,2,layer0)。legacy 与 canonical 同 cubeShadowFactor ⇒ 线性 HDR 接近。
void reportParityCubeShadow() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU whiteTex, flatNormal;
    const auto white = solidPixels(8, 8, 255, 255, 255);
    const auto flat = solidPixels(8, 8, 188, 188, 255);
    if(!GNg::GN_VkCreateTextureRGBA8(white.data(), 8, 8, sampler, whiteTex) ||
       !GNg::GN_VkCreateTextureRGBA8(flat.data(), 8, 8, sampler, flatNormal)) {
        ReportFail("layer.pbr.parityCubeShadow", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    for(int i = 0; i < 4; ++i) quad[i].pz = 0.0f;
    const uint32_t indicesBA[6] = {0, 2, 1, 0, 3, 2};
    const uint32_t indicesAB[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity, occluderModel, receiverModel;
    GNg::Mat44Identity(&identity);
    GNg::Mat44Identity(&occluderModel);
    occluderModel.m[14] = 0.6f;
    GNg::Mat44Identity(&receiverModel);
    receiverModel.m[14] = 0.5f;
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GNg::sVEC3 lightPos = {0.0f, 0.0f, 0.8f};

    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));
    light.ambientLight[0] = 1.0f;
    light.ambientLight[1] = 1.0f;
    light.ambientLight[2] = 1.0f;
    light.ambientLight[3] = 1.0f;
    light.lightCount = 1.0f;
    light.lights[0].color[0] = 1.0f;
    light.lights[0].color[1] = 1.0f;
    light.lights[0].color[2] = 1.0f;
    light.lights[0].color[3] = 1.0f;
    light.lights[0].position[0] = 0.0f;
    light.lights[0].position[1] = 0.0f;
    light.lights[0].position[2] = 0.8f;
    light.lights[0].position[3] = 1.0f; // 点光
    light.lights[0].direction[3] = 2.0f; // shadowType=2（cube）
    light.lights[0].attenuation[0] = 1.0f;
    light.lights[0].coneAngles[2] = 0.1f; // 光源半径
    light.cubeShadowRange[0][0] = 0.05f;  // near
    light.cubeShadowRange[0][1] = 2.0f;   // far
    light.cubeShadowRange[0][2] = 0.0f;   // layer 0
    GN3d::sMATERIAL_UBO mat = makeMaterial();
    mat.aPbr[0] = 0.9f;
    const int width = (int)Extent().width, height = (int)Extent().height;
    auto readHdrCenter = [&](sFLOAT_PIXEL &out) -> bool {
        std::vector<uint8_t> hdr;
        if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, width, height, hdr))
            return false;
        const size_t off = ((size_t)(height / 2) * width + width / 2) * 8u;
        uint16_t rh[4];
        std::memcpy(rh, &hdr[off], 8);
        out.r = HalfToFloat(rh[0]);
        out.g = HalfToFloat(rh[1]);
        out.b = HalfToFloat(rh[2]);
        return true;
    };
    auto cubeShadowPass = [&]() {
        if(!GNg::GN_VkCubeShadowBeginForLight(0, lightPos, 0.05f, 2.0f)) return;
        for(uint32_t face = 0; face < 6; ++face) {
            GNg::GN_VkCubeShadowFaceBegin(lightPos, face, 0.05f, 2.0f);
            GNg::GN_VkShadowDraw(quad, 4, indicesAB, 6, &occluderModel);
            GNg::GN_VkCubeShadowFaceEnd();
        }
        GNg::GN_VkCubeShadowEnd();
    };

    sFLOAT_PIXEL legacyCenter{};
    bool okL = false;
    if(GNg::GN_VkBeginFrame()) {
        cubeShadowPass();
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3DPBR(quad, 4, indicesBA, 6, &receiverModel, 1.0f, 1.0f, 1.0f, 0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okL = readHdrCenter(legacyCenter);
    }
    sFLOAT_PIXEL canonCenter{};
    bool okC = false;
    if(GNg::GN_VkBeginFrame()) {
        cubeShadowPass();
        GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
        GNg::GN_VkLayerDrawPBR(identity, receiverModel, eye, light.ambientLight, &light,
                               sizeof(light), mat, &whiteTex, &flatNormal, quad, 4, indicesBA, 6);
        GNg::GN_VkEnd3DPass();
        GNg::GN_VkEndFrame();
        vkQueueWaitIdle(Queue());
        okC = readHdrCenter(canonCenter);
    }
    const float diff = std::fabs(legacyCenter.r - canonCenter.r) +
                       std::fabs(legacyCenter.g - canonCenter.g) +
                       std::fabs(legacyCenter.b - canonCenter.b);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "legacyHDR=%.3f,%.3f,%.3f canonHDR=%.3f,%.3f,%.3f diff=%.4f (exp<=0.1)",
                  legacyCenter.r, legacyCenter.g, legacyCenter.b, canonCenter.r, canonCenter.g,
                  canonCenter.b, diff);
    if(okL && okC && diff <= 0.1f) ReportPass("layer.pbr.parityCubeShadow", detail);
    else ReportFail("layer.pbr.parityCubeShadow", detail);
    GNg::GN_VkDestroyTexture(whiteTex);
    GNg::GN_VkDestroyTexture(flatNormal);
}

void reportInvalid() {
    GN3d::sTEXTURE_SAMPLER sampler;
    GNg::sTEXTURE_GPU tex;
    const auto red = solidPixels(4, 4, 255, 0, 0);
    if(!GNg::GN_VkCreateTextureRGBA8(red.data(), 4, 4, sampler, tex)) {
        ReportFail("layer.pbr.invalid", "texture create failed");
        return;
    }
    GNg::VkVertex3D quad[4];
    makeQuad(quad);
    const uint32_t indices[6] = {0, 2, 1, 0, 3, 2}; // BA：CCW-front，与 legacy PBR 剔除一致
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const float ambient[4] = {0.1f, 0.1f, 0.1f, 1.0f};
    const GN3d::sLIGHT_UBO light = makeDirLight();
    const GN3d::sMATERIAL_UBO mat = makeMaterial();
    const bool nullVerts = !GNg::GN_VkLayerDrawPBR(identity, identity, eye, ambient, &light,
                                                   sizeof(light), mat, &tex, &tex, 0, 4, indices, 6);
    const bool nullTex = !GNg::GN_VkLayerDrawPBR(identity, identity, eye, ambient, &light,
                                                 sizeof(light), mat, 0, &tex, quad, 4, indices, 6);
    const bool smallLight = !GNg::GN_VkLayerDrawPBR(identity, identity, eye, ambient, &light, 4, mat,
                                                    &tex, &tex, quad, 4, indices, 6);
    const bool outsidePass = !GNg::GN_VkLayerDrawPBR(identity, identity, eye, ambient, &light,
                                                     sizeof(light), mat, &tex, &tex, quad, 4,
                                                     indices, 6);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "nullVerts=%d nullTex=%d smallLight=%d outsidePass=%d",
                  (int)nullVerts, (int)nullTex, (int)smallLight, (int)outsidePass);
    if(nullVerts && nullTex && smallLight && outsidePass) ReportPass("layer.pbr.invalid", detail);
    else ReportFail("layer.pbr.invalid", detail);
    GNg::GN_VkDestroyTexture(tex);
}

} // namespace

void RunLayerPbrChecks() {
    if(!EngineReady()) {
        ReportSkip("layer.pbr.setup", "GN_Vk not initialized");
        return;
    }
    reportTextured();
    reportNormalMap();
    reportIbl();
    reportParityHdr();
    reportParityGi();
    reportParityShadow();
    reportParityFog();
    reportParityAp();
    reportParityCubeShadow();
    reportInvalid();
    GNg::GN_VkLayerPbrShutdown();
}

} // namespace GpuCheck