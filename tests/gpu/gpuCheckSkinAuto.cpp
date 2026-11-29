// gpuCheckSkinAuto.cpp — Phase C2：蒙皮自动分流 canonical 收敛验收。
// GN_Vk.useCanonicalSkin=0/1 各经 GN_VkDrawSkinnedAuto 绘同一蒙皮立方体，关节数
// 1/128/200/4096 覆盖 UBO/SSBO 边界；整帧 swapchain parity（maxDiff≤2）+ 分流路径正确。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "GN_3DSkin.h"
#include "GN_Entity.h"
#include "vkSkinnedDispatch.h"
#include "fixtures.h"

#include "gpuCheckSkinAuto.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

bool drawAuto(const std::vector<GN3d::sSKINNED_VERTEX> &vertices,
              const std::vector<uint32_t> &indices, const GN3d::cSKELETON_CONTROLLER &pose,
              bool canonical, std::vector<uint8_t> &pixels) {
    GNg::GN_Vk.useCanonicalSkin = canonical;
    GNg::sMAT44 viewProj, model;
    GNg::Mat44Identity(&viewProj);
    GNg::Mat44Identity(&model);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPass(&viewProj, &eye, nullptr, 0);
    GNg::sSKINNED_DRAW_DESC desc;
    desc.aVertices = vertices.data();
    desc.aVertexCount = (uint32_t)vertices.size();
    desc.aIndices = indices.data();
    desc.aIndexCount = (uint32_t)indices.size();
    desc.aPose = &pose;
    desc.aModelMatrix = &model;
    desc.aColor[0] = 0.9f;
    desc.aColor[1] = 0.4f;
    desc.aColor[2] = 0.2f;
    const bool submitted = GNg::GN_VkDrawSkinnedAuto(desc);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(!submitted) return false;
    return ReadSwapchain(0, 0, (int)Extent().width, (int)Extent().height, pixels);
}

void reportAutoCanonical() {
    if(!EngineReady()) {
        ReportSkip("skin.autoCanonical", "engine not ready");
        return;
    }
    const uint32_t jointCases[4] = {1, 128, 200, 4096};
    // 单关节 quad（joint0 权重 1）：任意 N≥1 均有效，避免 2 关节立方体在 N=1 时
    // joint1 越界（UBO 清零未用槽 vs SSBO 读未初始化）造成的病态分歧。
    GN3d::sSKINNED_VERTEX quad[4];
    const float xs[4] = {-0.25f, 0.25f, 0.25f, -0.25f};
    const float ys[4] = {-0.25f, -0.25f, 0.25f, 0.25f};
    for(int i = 0; i < 4; ++i) {
        std::memset(&quad[i], 0, sizeof(quad[i]));
        quad[i].aPosition.x = xs[i];
        quad[i].aPosition.y = ys[i];
        quad[i].aPosition.z = 0.5f;
        quad[i].aNormal.z = 1.0f;
        quad[i].aTangent.x = 1.0f;
        quad[i].aJoints[0] = 0;
        quad[i].aWeights[0] = 1.0f;
    }
    const std::vector<GN3d::sSKINNED_VERTEX> vertices(quad, quad + 4);
    const std::vector<uint32_t> indices = {0, 2, 1, 0, 3, 2};
    unsigned worstDiff = 0;
    bool allOk = true;
    char detail[200];
    std::snprintf(detail, sizeof(detail), "joints=1/128/200/4096 ");
    for(uint32_t c = 0; c < 4; ++c) {
        const uint32_t n = jointCases[c];
        const GN3d::sSKELETON skeleton = fixture::buildBoneChain(n);
        GN3d::cSKELETON_CONTROLLER pose;
        pose.SetSkeleton(&skeleton);
        const std::vector<GN3d::sANIM_TRANSFORM> local = fixture::bindPoseLocal(skeleton);
        if(!pose.ComputePalette(local)) {
            allOk = false;
            break;
        }
        std::vector<uint8_t> legacyPixels, canonPixels;
        const bool okL = drawAuto(vertices, indices, pose, false, legacyPixels);
        const GN3d::eSKIN_PALETTE_PATH legacyPath = GNg::GN_VkLastSkinnedPath();
        const bool okC = drawAuto(vertices, indices, pose, true, canonPixels);
        const GN3d::eSKIN_PALETTE_PATH canonPath = GNg::GN_VkLastSkinnedPath();
        GNg::GN_Vk.useCanonicalSkin = false;
        // 分流断言：legacy ≤128→UBO 否则 SSBO；canonical 恒 SSBO。
        const GN3d::eSKIN_PALETTE_PATH expectLegacy =
            (n <= GN3d::SKIN_MAX_JOINTS) ? GN3d::eSKIN_PATH_UBO : GN3d::eSKIN_PATH_SSBO;
        const bool pathOk = (legacyPath == expectLegacy) && (canonPath == GN3d::eSKIN_PATH_SSBO);
        unsigned maxDiff = 0;
        if(okL && okC && legacyPixels.size() == canonPixels.size()) {
            for(size_t i = 0; i < legacyPixels.size(); ++i) {
                const unsigned d = (unsigned)std::abs((int)legacyPixels[i] - (int)canonPixels[i]);
                if(d > maxDiff) maxDiff = d;
            }
        } else {
            allOk = false;
        }
        if(!pathOk || maxDiff > 2) allOk = false;
        if(maxDiff > worstDiff) worstDiff = maxDiff;
        char seg[40];
        std::snprintf(seg, sizeof(seg), "n%u:d%u ", n, maxDiff);
        std::strncat(detail, seg, sizeof(detail) - std::strlen(detail) - 1);
    }
    char tail[48];
    std::snprintf(tail, sizeof(tail), "worst=%u (exp<=2)", worstDiff);
    std::strncat(detail, tail, sizeof(detail) - std::strlen(detail) - 1);
    if(allOk) ReportPass("skin.autoCanonical", detail);
    else ReportFail("skin.autoCanonical", detail);
}

} // namespace

void RunSkinAutoChecks() { reportAutoCanonical(); }

} // namespace GpuCheck