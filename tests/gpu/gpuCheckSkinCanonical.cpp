// gpuCheckSkinCanonical.cpp — P6 蒙皮 canonical 路径验收：set2 骨 SSBO、与 legacy 逐像素一致。
//
// 覆盖三条：
//   1) skin.canonical.parity：同四边形 + 同调色板，legacy（set0 binding1）与 canonical
//      （set2 binding0）两帧整帧逐像素一致（蒙皮数学/管线状态等价，仅描述符布局不同）；
//   2) skin.canonical.joint200：200 关节调色板，关节 150 平移 +0.5x，四边形出现在预期像素；
//   3) skin.canonical.invalid：paletteCount 0/4097、空指针、3D pass 外调用全部返回 false。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "GN_3DSkin.h"

#include "gpuCheckSkinCanonical.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

const uint32_t kQuadIndexCCW[6] = {0, 2, 1, 0, 3, 2};
const float kBackgroundTolerance = 0.03f;
const float kColorTolerance = 0.06f;
const uint32_t kJointTarget = 150;

void makeQuad(GN3d::sSKINNED_VERTEX quad[4], float centerX, float halfSize, uint16_t joint) {
    const float xs[4] = {-halfSize, halfSize, halfSize, -halfSize};
    const float ys[4] = {-halfSize, -halfSize, halfSize, halfSize};
    for(int i = 0; i < 4; ++i) {
        std::memset(&quad[i], 0, sizeof(quad[i]));
        quad[i].aPosition.x = centerX + xs[i];
        quad[i].aPosition.y = ys[i];
        quad[i].aPosition.z = 0.5f;
        quad[i].aNormal.z = 1.0f;
        quad[i].aTangent.x = 1.0f;
        quad[i].aJoints[0] = joint;
        quad[i].aWeights[0] = 1.0f;
    }
}

void makeIdentityPalette(std::vector<GNg::sMAT44> &palette, uint32_t count) {
    palette.assign(count, GNg::sMAT44());
    for(uint32_t i = 0; i < count; ++i) GNg::Mat44Identity(&palette[i]);
}

GNg::sMAT44 makeTranslation(float x, float y, float z) {
    GNg::sMAT44 matrix;
    GNg::Mat44Identity(&matrix);
    matrix.m[12] = x;
    matrix.m[13] = y;
    matrix.m[14] = z;
    return matrix;
}

bool isBackground(const sFLOAT_PIXEL &pixel) {
    return std::fabs(pixel.r - 0.05f) <= kBackgroundTolerance &&
           std::fabs(pixel.g - 0.05f) <= kBackgroundTolerance &&
           std::fabs(pixel.b - 0.10f) <= kBackgroundTolerance;
}

// 一次 3D pass 内用指定路径（canonical=true/false）绘制并回读整帧。
bool drawAndRead(bool canonical, const GNg::sMAT44 &viewProj, const GN3d::sSKINNED_VERTEX *quad,
                 const GNg::sMAT44 *palette, uint32_t paletteCount, std::vector<uint8_t> &pixels,
                 int &width, int &height) {
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPass(&viewProj, &eye, 0, 0);
    const bool drew =
        canonical ? GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, palette,
                                                     paletteCount, &identity, 0.9f, 0.4f, 0.2f)
                  : GNg::GN_VkDraw3DSkinnedSsbo(quad, 4, kQuadIndexCCW, 6, palette, paletteCount,
                                                &identity, 0.9f, 0.4f, 0.2f);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    width = (int)Extent().width;
    height = (int)Extent().height;
    if(!drew) return false;
    return ReadSwapchain(0, 0, width, height, pixels);
}

// legacy 与 canonical 同输入整帧逐像素一致。
void reportParity() {
    std::vector<GNg::sMAT44> palette;
    makeIdentityPalette(palette, 200);
    palette[kJointTarget] = makeTranslation(0.5f, 0.0f, 0.0f);
    GN3d::sSKINNED_VERTEX quad[4];
    makeQuad(quad, -0.25f, 0.25f, (uint16_t)kJointTarget);
    GNg::sMAT44 viewProj;
    GNg::Mat44Identity(&viewProj);

    std::vector<uint8_t> legacyPixels, canonPixels;
    int wL = 0, hL = 0, wC = 0, hC = 0;
    if(!drawAndRead(false, viewProj, quad, &palette[0], 200, legacyPixels, wL, hL)) {
        ReportFail("skin.canonical.parity", "legacy frame failed");
        return;
    }
    if(!drawAndRead(true, viewProj, quad, &palette[0], 200, canonPixels, wC, hC)) {
        ReportFail("skin.canonical.parity", "canonical frame failed");
        return;
    }
    if(wL != wC || hL != hC || legacyPixels.size() != canonPixels.size()) {
        ReportFail("skin.canonical.parity", "frame size mismatch");
        return;
    }
    unsigned maxDiff = 0;
    double sumDiff = 0.0;
    for(size_t i = 0; i < legacyPixels.size(); ++i) {
        const unsigned d = (unsigned)std::abs((int)legacyPixels[i] - (int)canonPixels[i]);
        if(d > maxDiff) maxDiff = d;
        sumDiff += d;
    }
    const double meanDiff = sumDiff / (double)legacyPixels.size();
    char detail[160];
    std::snprintf(detail, sizeof(detail), "maxDiff=%u meanDiff=%.4f (expect <=2/0.05)", maxDiff,
                  meanDiff);
    if(maxDiff <= 2 && meanDiff <= 0.05) ReportPass("skin.canonical.parity", detail);
    else ReportFail("skin.canonical.parity", detail);
}

void reportJoint200() {
    std::vector<GNg::sMAT44> palette;
    makeIdentityPalette(palette, 200);
    palette[kJointTarget] = makeTranslation(0.5f, 0.0f, 0.0f);
    GN3d::sSKINNED_VERTEX quad[4];
    makeQuad(quad, -0.25f, 0.25f, (uint16_t)kJointTarget);
    GNg::sMAT44 viewProj;
    GNg::Mat44Identity(&viewProj);
    std::vector<uint8_t> pixels;
    int width = 0, height = 0;
    if(!drawAndRead(true, viewProj, quad, &palette[0], 200, pixels, width, height)) {
        ReportFail("skin.canonical.joint200", "canonical draw failed");
        return;
    }
    const sFLOAT_PIXEL inside =
        SampleSwapchain(pixels, width, (int)(0.625f * (float)width), height / 2);
    const sFLOAT_PIXEL outside =
        SampleSwapchain(pixels, width, (int)(0.375f * (float)width), height / 2);
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "inside=%.3f,%.3f,%.3f outside=%.3f,%.3f,%.3f expected inside~0.57,0.25,0.13",
                  inside.r, inside.g, inside.b, outside.r, outside.g, outside.b);
    const bool colorOk = std::fabs(inside.r - 0.572f) <= kColorTolerance &&
                         std::fabs(inside.g - 0.254f) <= kColorTolerance &&
                         std::fabs(inside.b - 0.127f) <= kColorTolerance;
    if(colorOk && isBackground(outside)) ReportPass("skin.canonical.joint200", detail);
    else ReportFail("skin.canonical.joint200", detail);
}

void reportInvalid() {
    static GN3d::sSKINNED_VERTEX quad[4];
    makeQuad(quad, 0.0f, 0.25f, 0);
    std::vector<GNg::sMAT44> palette;
    makeIdentityPalette(palette, 4097);
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);

    const bool zeroCount = !GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, &palette[0],
                                                           0, &identity, 1.0f, 1.0f, 1.0f);
    const bool tooMany = !GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, &palette[0],
                                                         4097, &identity, 1.0f, 1.0f, 1.0f);
    const bool nullArgs =
        !GNg::GN_VkDraw3DSkinnedCanonical(0, 4, kQuadIndexCCW, 6, &palette[0], 1, &identity, 1.0f,
                                          1.0f, 1.0f) &&
        !GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, 0, 1, &identity, 1.0f, 1.0f,
                                          1.0f) &&
        !GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, &palette[0], 1, 0, 1.0f, 1.0f,
                                          1.0f);
    const bool outsidePass = !GNg::GN_VkDraw3DSkinnedCanonical(quad, 4, kQuadIndexCCW, 6, &palette[0],
                                                             1, &identity, 1.0f, 1.0f, 1.0f);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "zeroCount=%d tooMany=%d nullArgs=%d outsidePass=%d",
                  (int)zeroCount, (int)tooMany, (int)nullArgs, (int)outsidePass);
    if(zeroCount && tooMany && nullArgs && outsidePass) ReportPass("skin.canonical.invalid", detail);
    else ReportFail("skin.canonical.invalid", detail);
}

} // namespace

void RunSkinCanonicalChecks() {
    if(!EngineReady()) {
        ReportSkip("skin.canonical.setup", "GN_Vk not initialized");
        return;
    }
    reportParity();
    reportJoint200();
    reportInvalid();
}

} // namespace GpuCheck