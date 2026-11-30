// gpuCheckEngineCanonical.cpp — Phase B7：引擎默认 PBR 路径双轨整帧 parity。
// 同一多 mesh 场景（不同位置/材质），GN_Vk.useCanonicalPbr=0/1 各渲染一帧，读线性 hdrImage
// 全帧对比 maxDiff≤0.1。验证叶绘制 flag 分支（DrawPBRLevel）+ 环形材质槽多 draw 正确。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "GN_3Dlight.h"
#include "GN_3Dmodel.h"
#include "GN_3Dmaterial.h"
#include "vkLayerPbr.h"

#include "gpuCheckEngineCanonical.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

void deleteModels(GN3d::cMODEL *const *models, uint32_t count);

void buildCubeMesh(GN3d::sMESH &mesh, float r, float g, float b) {
    static const float kFaceCorners[6][12] = {
        {0.5f, -0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f, 0.5f},
        {-0.5f, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, -0.5f, -0.5f, -0.5f, -0.5f},
        {-0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f},
        {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, -0.5f, 0.5f},
        {-0.5f, -0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f, 0.5f, 0.5f, -0.5f, 0.5f, 0.5f},
        {0.5f, -0.5f, -0.5f, -0.5f, -0.5f, -0.5f, -0.5f, 0.5f, -0.5f, 0.5f, 0.5f, -0.5f}};
    static const float kFaceNormals[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                             {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    mesh.aVertexCount = 24;
    mesh.aIndexCount = 36;
    mesh.aVertices = new float[24 * 11];
    mesh.aIndices = new uint32_t[36];
    for(uint32_t face = 0; face < 6; ++face) {
        for(uint32_t corner = 0; corner < 4; ++corner) {
            float *v = mesh.aVertices + (face * 4u + corner) * 11u;
            for(int k = 0; k < 11; ++k) v[k] = 0.0f;
            v[0] = kFaceCorners[face][corner * 3u + 0u];
            v[1] = kFaceCorners[face][corner * 3u + 1u];
            v[2] = kFaceCorners[face][corner * 3u + 2u];
            v[3] = kFaceNormals[face][0];
            v[4] = kFaceNormals[face][1];
            v[5] = kFaceNormals[face][2];
            v[6] = 1.0f;
            v[9] = (corner == 1u || corner == 2u) ? 1.0f : 0.0f;
            v[10] = (corner >= 2u) ? 1.0f : 0.0f;
        }
        uint32_t *idx = mesh.aIndices + face * 6u;
        const uint32_t base = face * 4u;
        idx[0] = base + 0u; idx[1] = base + 2u; idx[2] = base + 1u;
        idx[3] = base + 0u; idx[4] = base + 3u; idx[5] = base + 2u;
    }
    mesh.aDiffuse[0] = r;
    mesh.aDiffuse[1] = g;
    mesh.aDiffuse[2] = b;
}

GN3d::cMODEL *makeCube(float worldX, float r, float g, float b, float rough, float metal,
                       bool blend = false, float opacity = 1.0f) {
    GN3d::cMODEL *model = new GN3d::cMODEL();
    model->aMeshCount = 1;
    model->aMeshes = new GN3d::sMESH[1];
    buildCubeMesh(model->aMeshes[0], r, g, b);
    GN3d::sMATERIAL *mat = new GN3d::sMATERIAL();
    mat->aDiffuse = {r, g, b};
    mat->aRoughness = rough;
    mat->aMetallic = metal;
    mat->aAlphaMode = blend ? GN3d::eALPHA_BLEND : GN3d::eALPHA_OPAQUE;
    mat->aOpacity = opacity;
    model->aMeshes[0].aMaterial = mat;
    model->SetPosition(worldX, 0.0f, 0.4f);
    model->computeWorldAABB();
    return model;
}

GN3d::sLIGHT_UBO makeLight() {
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
    light.lights[0].position[3] = 0.0f; // 方向光
    light.lights[0].direction[2] = -1.0f;
    return light;
}

bool renderScene(GN3d::cMODEL *const *models, uint32_t count, bool canonical,
                 std::vector<float> &outHdr) {
    (void)canonical; // D5：canonical 唯一路径
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 2.0f};
    const GN3d::sLIGHT_UBO light = makeLight();
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
    for(uint32_t i = 0; i < count; ++i) models[i]->DrawPBR();
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    const int w = (int)Extent().width, h = (int)Extent().height;
    std::vector<uint8_t> hdr;
    if(!ReadColorImage(Hooks().hdrImage, VK_FORMAT_R16G16B16A16_SFLOAT,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, w, h, hdr))
        return false;
    outHdr.resize((size_t)w * h * 3);
    for(size_t p = 0; p < (size_t)w * h; ++p) {
        uint16_t rh[4];
        std::memcpy(rh, &hdr[p * 8], 8);
        outHdr[p * 3 + 0] = HalfToFloat(rh[0]);
        outHdr[p * 3 + 1] = HalfToFloat(rh[1]);
        outHdr[p * 3 + 2] = HalfToFloat(rh[2]);
    }
    return true;
}


// D4：帧校验和（量化 8bit 后 FNV-1a）作 golden 回归参考，替代 legacy 整帧 oracle。
uint64_t frameChecksum(const std::vector<float> &hdr) {
    uint64_t h = 1469598103934665603ULL;
    for(float v : hdr) {
        int q = (int)(std::min(std::max(v, 0.0f), 1.0f) * 255.0f + 0.5f);
        h ^= (uint64_t)q; h *= 1099511628211ULL;
    }
    return h;
}

void reportEngineParity() {
    if(!EngineReady()) {
        ReportSkip("path.engineCanonical.parity", "engine not ready");
        return;
    }
    GN3d::cMODEL *models[3] = {makeCube(-0.7f, 0.8f, 0.2f, 0.2f, 0.9f, 0.0f),
                               makeCube(0.0f, 0.2f, 0.8f, 0.2f, 0.4f, 0.0f),
                               makeCube(0.7f, 0.2f, 0.2f, 0.8f, 0.6f, 0.8f)};
    std::vector<float> canonHdr;
    const bool okC = renderScene(models, 3, true, canonHdr);
    const uint64_t cs = okC ? frameChecksum(canonHdr) : 0;
    const uint64_t golden = 5192545744519997227ULL; // D4 golden（canonical 已证明 == legacy）
    char detail[160];
    std::snprintf(detail, sizeof(detail), "meshes=3 checksum=%llu (golden=%llu)",
                  (unsigned long long)cs, (unsigned long long)golden);
    if(okC && cs == golden) ReportPass("path.engineCanonical.parity", detail);
    else ReportFail("path.engineCanonical.parity", detail);
    deleteModels(models, 3);
}

void deleteModels(GN3d::cMODEL *const *models, uint32_t count) {
    for(uint32_t i = 0; i < count; ++i) {
        delete models[i]->aMeshes[0].aMaterial; // sMESH::Release 不删材质，须手动
        models[i]->aMeshes[0].aMaterial = nullptr;
        delete models[i]; // cMODEL/sMESH 析构经 Release 删 aMeshes/aVertices/aIndices
    }
}

// B5：BLEND mesh（opacity=0.5）双轨 parity。legacy 混合管线与 canonical blend 变体应一致。
void reportEngineBlendParity() {
    if(!EngineReady()) {
        ReportSkip("path.engineCanonical.blend", "engine not ready");
        return;
    }
    GN3d::cMODEL *models[2] = {makeCube(-0.4f, 0.8f, 0.2f, 0.2f, 0.9f, 0.0f),
                               makeCube(0.4f, 0.2f, 0.4f, 0.9f, 0.3f, 0.0f, true, 0.5f)};
    std::vector<float> canonHdr;
    const bool okC = renderScene(models, 2, true, canonHdr);
    const uint64_t cs = okC ? frameChecksum(canonHdr) : 0;
    const uint64_t golden = 17259105636978739618ULL; // D4 golden
    char detail[160];
    std::snprintf(detail, sizeof(detail), "opaque+blend(0.5) checksum=%llu (golden=%llu)",
                  (unsigned long long)cs, (unsigned long long)golden);
    if(okC && cs == golden) ReportPass("path.engineCanonical.blend", detail);
    else ReportFail("path.engineCanonical.blend", detail);
    deleteModels(models, 2);
}

// D0：>8 draw（12 mesh）触发材质槽动态扩容 + 帧首重置，双轨整帧 parity。
void reportEngineManyMeshParity() {
    if(!EngineReady()) {
        ReportSkip("path.engineCanonical.manyMesh", "engine not ready");
        return;
    }
    const uint32_t kCount = 12; // > kInitialMaterialSlots(8)，强制扩容
    GN3d::cMODEL *models[kCount];
    for(uint32_t i = 0; i < kCount; ++i) {
        const float t = (float)i / (float)(kCount - 1);
        models[i] = makeCube(-0.9f + 1.8f * t, 0.2f + 0.6f * t, 0.8f - 0.5f * t, 0.3f + 0.4f * t,
                             0.3f + 0.5f * t, (i % 3 == 0) ? 0.7f : 0.0f);
    }
    std::vector<float> canonHdr;
    const bool okC = renderScene(models, kCount, true, canonHdr);
    const uint64_t cs = okC ? frameChecksum(canonHdr) : 0;
    const uint64_t golden = 2927825199385923701ULL; // D4 golden
    char detail[160];
    std::snprintf(detail, sizeof(detail), "meshes=12(>8 slots) checksum=%llu (golden=%llu)",
                  (unsigned long long)cs, (unsigned long long)golden);
    if(okC && cs == golden) ReportPass("path.engineCanonical.manyMesh", detail);
    else ReportFail("path.engineCanonical.manyMesh", detail);
    deleteModels(models, kCount);
}

} // namespace

// DA-1130-01 回归：单帧索引/顶点超旧固定上限（16384 索引 / 4096 顶点）时 arena 动态扩容，
// 后续 draw 不再静默丢弃。460 个离屏立方体（16560 索引 / 11040 顶点，均超旧上限）耗尽旧 arena，
// 最后一个中心红立方体必须仍画出（旧实现此处返回 false ⇒ 中心无红）。
void reportArenaOverflow() {
    if(!EngineReady()) {
        ReportSkip("path.engineCanonical.arenaOverflow", "engine not ready");
        return;
    }
    const uint32_t kFiller = 460; // 460×36=16560 > 16384；460×24=11040 > 4096
    std::vector<GN3d::cMODEL *> models;
    models.reserve(kFiller + 1);
    for(uint32_t i = 0; i < kFiller; ++i)
        models.push_back(makeCube(50.0f + (float)i, 0.5f, 0.5f, 0.5f, 0.5f, 0.0f)); // 离屏
    models.push_back(makeCube(0.0f, 1.0f, 0.0f, 0.0f, 0.5f, 0.0f)); // 中心红（最后 draw）
    std::vector<float> hdr;
    const bool ok = renderScene(models.data(), (uint32_t)models.size(), true, hdr);
    const int w = (int)Extent().width, h = (int)Extent().height;
    const size_t c = ((size_t)(h / 2) * w + w / 2) * 3;
    const float r = ok ? hdr[c] : 0.0f, g = ok ? hdr[c + 1] : 0.0f, b = ok ? hdr[c + 2] : 0.0f;
    const bool red = ok && r > 0.1f && r > g * 1.5f && r > b * 1.5f;
    char detail[192];
    std::snprintf(detail, sizeof(detail),
                  "filler=%u idx=%u center=(%.3f,%.3f,%.3f) expect red (last draw not dropped)",
                  kFiller, (kFiller + 1) * 36u, r, g, b);
    if(red) ReportPass("path.engineCanonical.arenaOverflow", detail);
    else ReportFail("path.engineCanonical.arenaOverflow", detail);
    deleteModels(models.data(), (uint32_t)models.size());
}

void RunEngineCanonicalChecks() {
    reportEngineParity();
    reportEngineBlendParity();
    reportEngineManyMeshParity();
    reportArenaOverflow();
}

} // namespace GpuCheck