// testSoftBody.cpp — 通用软体 XPBD（P1.10）+ PMX 适配，纯 CPU。
#include "testFramework.h"

#include <GN.h>
#include "GN_3DsoftBody.h"
#include "mmd/pmxSoftBodySim.h"

#include <cmath>
#include <vector>

using namespace GN3d;

namespace {
const float kDt = 1.0f / 60.0f;

bool finite(const GNg::sVEC3 &v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// 两个共享边的三角形（四边形 ABCD，对角线 AC）：4 顶点 2 三角形。
// A(0,1,0) B(1,1,0) C(1,0,0) D(0,0,0)；三角形 (A,B,C) 与 (A,C,D)。
void makeQuad(std::vector<GNg::sVEC3> &pos, std::vector<uint32_t> &idx) {
    pos = {{0, 1, 0}, {1, 1, 0}, {1, 0, 0}, {0, 0, 0}};
    idx = {0, 1, 2, 0, 2, 3};
}
} // namespace

TEST_CASE(softBodyCreateBuildsEdgeConstraints) {
    std::vector<GNg::sVEC3> pos;
    std::vector<uint32_t> idx;
    makeQuad(pos, idx);
    sSOFTBODY_DESC desc;
    desc.aBending = false;
    cSOFTBODY sb;
    CHECK(sb.create(pos.data(), (uint32_t)pos.size(), idx.data(), (uint32_t)idx.size(), desc));
    CHECK_EQ(sb.vertexCount(), 4u);
    // 唯一边：AB BC AC AD CD = 5 条（BD 不是边）。
    CHECK_EQ(sb.constraintCount(), 5u);
}

TEST_CASE(softBodyBendingAddsOppositeConstraint) {
    std::vector<GNg::sVEC3> pos;
    std::vector<uint32_t> idx;
    makeQuad(pos, idx);
    sSOFTBODY_DESC desc;
    desc.aBending = true;
    cSOFTBODY sb;
    CHECK(sb.create(pos.data(), (uint32_t)pos.size(), idx.data(), (uint32_t)idx.size(), desc));
    // 结构 5 + 弯曲 1（共享边 AC 的对顶点 B/D）= 6。
    CHECK_EQ(sb.constraintCount(), 6u);
}

TEST_CASE(softBodyPinnedVertexStays) {
    std::vector<GNg::sVEC3> pos;
    std::vector<uint32_t> idx;
    makeQuad(pos, idx);
    cSOFTBODY sb;
    CHECK(sb.create(pos.data(), (uint32_t)pos.size(), idx.data(), (uint32_t)idx.size(), sSOFTBODY_DESC()));
    sb.pinVertex(0); // 固定 A
    CHECK(sb.pinned(0));
    const GNg::sVEC3 before = sb.positions()[0];
    for(int i = 0; i < 120; ++i) sb.step(kDt);
    const GNg::sVEC3 after = sb.positions()[0];
    CHECK_NEAR(after.x, before.x, 1e-5f);
    CHECK_NEAR(after.y, before.y, 1e-5f);
    CHECK_NEAR(after.z, before.z, 1e-5f);
    // 其余顶点在重力下下落。
    CHECK(sb.positions()[2].y < 0.0f);
}

TEST_CASE(softBodyFallsFiniteAndDeterministic) {
    std::vector<GNg::sVEC3> pos;
    std::vector<uint32_t> idx;
    makeQuad(pos, idx);
    cSOFTBODY a, b;
    CHECK(a.create(pos.data(), (uint32_t)pos.size(), idx.data(), (uint32_t)idx.size(), sSOFTBODY_DESC()));
    CHECK(b.create(pos.data(), (uint32_t)pos.size(), idx.data(), (uint32_t)idx.size(), sSOFTBODY_DESC()));
    for(int i = 0; i < 200; ++i) { a.step(kDt); b.step(kDt); }
    for(uint32_t i = 0; i < a.vertexCount(); ++i) {
        CHECK(finite(a.positions()[i]));
        CHECK_NEAR(a.positions()[i].x, b.positions()[i].x, 1e-6f);
        CHECK_NEAR(a.positions()[i].y, b.positions()[i].y, 1e-6f);
        CHECK_NEAR(a.positions()[i].z, b.positions()[i].z, 1e-6f);
    }
}

TEST_CASE(softBodyRejectsInvalidInput) {
    cSOFTBODY sb;
    std::vector<GNg::sVEC3> pos;
    std::vector<uint32_t> idx;
    makeQuad(pos, idx);
    CHECK(!sb.create(nullptr, 4, idx.data(), 6, sSOFTBODY_DESC()));
    CHECK(!sb.create(pos.data(), 2, idx.data(), 6, sSOFTBODY_DESC())); // 顶点 < 3
    CHECK(!sb.create(pos.data(), 4, idx.data(), 5, sSOFTBODY_DESC())); // 索引非 3 倍数
    sSOFTBODY_DESC badMass;
    badMass.aMass = 0.0f;
    CHECK(!sb.create(pos.data(), 4, idx.data(), 6, badMass));
}

// ── PMX 适配 ──────────────────────────────────────────────
TEST_CASE(pmxSoftBodyBuildAppliesPinsAndMass) {
    mmd::PmxModel model;
    model.vertices.resize(4);
    model.vertices[0].position[0] = 0; model.vertices[0].position[1] = 1; model.vertices[0].position[2] = 0;
    model.vertices[1].position[0] = 1; model.vertices[1].position[1] = 1; model.vertices[1].position[2] = 0;
    model.vertices[2].position[0] = 1; model.vertices[2].position[1] = 0; model.vertices[2].position[2] = 0;
    model.vertices[3].position[0] = 0; model.vertices[3].position[1] = 0; model.vertices[3].position[2] = 0;
    model.indices = {0, 1, 2, 0, 2, 3};
    model.materials.resize(1);
    model.materials[0].indexCount = 6;
    model.softBodies.resize(1);
    model.softBodies[0].targetMaterial = 0;
    model.softBodies[0].mass = 0.5f;
    model.softBodies[0].pinVertices = {0};

    cSOFTBODY sb;
    CHECK(mmd::buildSoftBodyFromPmx(model, 0, sb));
    CHECK(sb.isCreated());
    CHECK(sb.pinned(0)); // pinVertices 生效
    CHECK(!sb.pinned(1));
    // 固定点 A 在重力下不动。
    for(int i = 0; i < 60; ++i) sb.step(kDt);
    CHECK_NEAR(sb.positions()[0].y, 1.0f, 1e-4f);
}

TEST_CASE(pmxSoftBodyRejectsBadIndex) {
    mmd::PmxModel model;
    cSOFTBODY sb;
    CHECK(!mmd::buildSoftBodyFromPmx(model, 0, sb)); // 无软体
}