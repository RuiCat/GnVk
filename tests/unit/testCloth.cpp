// testCloth.cpp — 布料 XPBD：参数校验/拓扑、固定角、球碰撞、确定性、Reset、法线。
#include "testFramework.h"

#include <GN.h>
#include "GN_3Dcloth.h"
#include "GN_Physics.h" // 动态碰撞体反推测试

#include <cmath>
#include <cstring>

using namespace GN3d;

namespace {

const float kDt = 1.0f / 60.0f;

sCLOTH_DESC makeDesc(int nx, int ny) {
    sCLOTH_DESC desc;
    desc.aNx = nx;
    desc.aNy = ny;
    desc.aSpacing = 0.2f;
    desc.aMass = 0.1f;
    desc.aCompliance = 0.0f;
    desc.aSubsteps = 4;
    desc.aGravity = GNg::sVEC3{0.0f, -9.81f, 0.0f};
    desc.aWind = GNg::sVEC3{0.0f, 0.0f, 0.0f};
    desc.aPinMode = eCLOTH_PIN_CORNERS;
    return desc;
}

float vecLength(const GNg::sVEC3 &v) {
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

bool allFinite(const GNg::sVEC3 &v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

// 参数校验 + 拓扑计数 + 初始网格位置。
TEST_CASE(clothCreateValidationAndCounts) {
    cCLOTH cloth;
    CHECK(!cloth.isCreated());
    CHECK_EQ(cloth.vertexCount(), 0u);
    CHECK_EQ(cloth.triangleCount(), 0u);
    CHECK(cloth.positions() == 0);

    sCLOTH_DESC bad = makeDesc(1, 4);
    CHECK(!cloth.create(bad));
    bad = makeDesc(4, 4);
    bad.aSpacing = 0.0f;
    CHECK(!cloth.create(bad));
    bad = makeDesc(4, 4);
    bad.aMass = 0.0f;
    CHECK(!cloth.create(bad));
    bad = makeDesc(4, 4);
    bad.aCompliance = -1.0f;
    CHECK(!cloth.create(bad));

    cCLOTH grid;
    CHECK(grid.create(makeDesc(5, 4)));
    CHECK(grid.isCreated());
    CHECK_EQ(grid.vertexCount(), 20u);
    CHECK_EQ(grid.triangleCount(), 24u);
    const GNg::sVEC3 *positions = grid.positions();
    const uint32_t *indices = grid.indices();
    CHECK(positions != 0 && indices != 0);
    if(!positions || !indices) return;
    CHECK_NEAR(positions[0].x, 0.0f, 1e-6f);
    CHECK_NEAR(positions[0].y, 0.0f, 1e-6f);
    CHECK_NEAR(positions[4].x, 0.8f, 1e-6f); // 第 0 行第 4 列
    CHECK_NEAR(positions[5].y, 0.2f, 1e-6f); // 第 1 行第 0 列
    for(uint32_t i = 0; i < grid.triangleCount() * 3u; ++i) CHECK(indices[i] < grid.vertexCount());
}

// 四角固定：角点不动；有柔度时重力使中间下垂，侧风使布面离面偏移。
TEST_CASE(clothPinnedCornersStayAndSag) {
    cCLOTH cloth;
    sCLOTH_DESC desc = makeDesc(5, 5);
    desc.aCompliance = 0.02f; // 软布：允许在固定角之间下垂
    CHECK(cloth.create(desc));
    const GNg::sVEC3 *positions = cloth.positions();
    CHECK(positions != 0);
    if(!positions) return;
    const uint32_t cornerIndices[4] = {0u, 4u, 20u, 24u};
    const GNg::sVEC3 corners[4] = {positions[0], positions[4], positions[20], positions[24]};
    const GNg::sVEC3 centerBefore = positions[12];

    for(int i = 0; i < 120; ++i) cloth.step(kDt);
    CHECK(positions[12].y < centerBefore.y - 0.01f); // 重力方向下垂

    cloth.setWind(GNg::sVEC3{0.0f, 0.0f, 5.0f}); // 侧风把布面吹离 z=0 平面
    for(int i = 0; i < 120; ++i) cloth.step(kDt);
    CHECK(positions[12].z > 0.02f);
    CHECK(allFinite(positions[12]));

    for(int i = 0; i < 4; ++i) {
        CHECK(std::memcmp(&positions[cornerIndices[i]], &corners[i], sizeof(GNg::sVEC3)) == 0);
    }
}

// 球体碰撞：所有顶点被推到球面外（v1 球体代理）。
TEST_CASE(clothSphereColliderPushOut) {
    cCLOTH cloth;
    CHECK(cloth.create(makeDesc(5, 5)));
    const GNg::sVEC3 center{0.4f, 0.4f, 0.0f};
    const float radius = 0.15f;
    CHECK(cloth.addSphereCollider(center, radius));
    CHECK_EQ(cloth.colliderCount(), 1u);
    CHECK(!cloth.addSphereCollider(center, 0.0f));
    for(int i = 0; i < 120; ++i) cloth.step(kDt);

    const GNg::sVEC3 *positions = cloth.positions();
    CHECK(positions != 0);
    if(!positions) return;
    for(uint32_t i = 0; i < cloth.vertexCount(); ++i) {
        const GNg::sVEC3 delta{positions[i].x - center.x, positions[i].y - center.y,
                               positions[i].z - center.z};
        CHECK(vecLength(delta) >= radius - 1e-3f);
    }
}

// 确定性：同一参数两次模拟结果逐位相同。
TEST_CASE(clothDeterministicRepeat) {
    cCLOTH first;
    cCLOTH second;
    CHECK(first.create(makeDesc(4, 4)));
    CHECK(second.create(makeDesc(4, 4)));
    for(int i = 0; i < 90; ++i) {
        first.step(kDt);
        second.step(kDt);
    }
    const GNg::sVEC3 *a = first.positions();
    const GNg::sVEC3 *b = second.positions();
    CHECK(a != 0 && b != 0);
    if(!a || !b) return;
    CHECK(std::memcmp(a, b, sizeof(GNg::sVEC3) * first.vertexCount()) == 0);
}

// Reset：回到初始网格；碰撞球保留。
TEST_CASE(clothResetRestoresInitialGrid) {
    cCLOTH cloth;
    CHECK(cloth.create(makeDesc(4, 4)));
    CHECK(cloth.addSphereCollider(GNg::sVEC3{0.3f, 0.3f, 0.0f}, 0.1f));
    for(int i = 0; i < 60; ++i) cloth.step(kDt);
    cloth.reset();
    CHECK_EQ(cloth.colliderCount(), 1u);
    const GNg::sVEC3 *positions = cloth.positions();
    CHECK(positions != 0);
    if(!positions) return;
    for(int y = 0; y < 4; ++y) {
        for(int x = 0; x < 4; ++x) {
            const GNg::sVEC3 &position = positions[y * 4 + x];
            CHECK_NEAR(position.x, (float)x * 0.2f, 1e-6f);
            CHECK_NEAR(position.y, (float)y * 0.2f, 1e-6f);
            CHECK_NEAR(position.z, 0.0f, 1e-6f);
        }
    }
}

// 法线：Step 后有限且为单位长度。
TEST_CASE(clothNormalsUnitAfterStep) {
    cCLOTH cloth;
    CHECK(cloth.create(makeDesc(5, 5)));
    for(int i = 0; i < 30; ++i) cloth.step(kDt);
    const GNg::sVEC3 *normals = cloth.normals();
    CHECK(normals != 0);
    if(!normals) return;
    for(uint32_t i = 0; i < cloth.vertexCount(); ++i) {
        CHECK(allFinite(normals[i]));
        CHECK_NEAR(vecLength(normals[i]), 1.0f, 1e-3f);
    }
}

// ── 2026-11-26：create 封顶回归（nx*ny 按 int 相乘，防溢出）──
TEST_CASE(clothCreateRejectsOversizedGrid) {
    cCLOTH cloth;
    CHECK(!cloth.create(makeDesc(5000, 5000)));
    CHECK(!cloth.create(makeDesc(2, 5000)));
}

// P1.6 CCD：高速顶点穿过小球。离散 push-out 只看终点（终点在球外即漏）⇒ 隧穿到球下侧；
// 开启 aContinuousCollision 后沿运动线段扫掠，首个穿入点推回表面 ⇒ 停在球上侧。
// 用球（不是网格）：网格 push-out 是单侧无限深推回，离散也不隧穿；球只在终点落入半径内才推。
// 高柔度弱化距离约束耦合，让顶点近乎独立下落，隧穿现象干净可复现。
TEST_CASE(clothContinuousCollisionPreventsTunneling) {
    const GNg::sVEC3 center{0.0f, -0.5f, 0.0f};
    const float radius = 0.05f;

    sCLOTH_DESC base = makeDesc(2, 2);
    base.aPinMode = eCLOTH_PIN_NONE;
    base.aSubsteps = 1;
    base.aCompliance = 1.0f; // 软：弱化约束耦合
    base.aGravity = GNg::sVEC3{0.0f, -100.0f, 0.0f}; // 强重力 ⇒ 单子步位移 > 球直径

    cCLOTH discrete;
    base.aContinuousCollision = false;
    CHECK(discrete.create(base));
    CHECK(discrete.addSphereCollider(center, radius));
    discrete.place(GNg::sVEC3{0.0f, 0.3f, 0.0f});
    for(int i = 0; i < 4; ++i) discrete.step(0.1f);

    cCLOTH ccd;
    base.aContinuousCollision = true;
    CHECK(ccd.create(base));
    CHECK(ccd.addSphereCollider(center, radius));
    ccd.place(GNg::sVEC3{0.0f, 0.3f, 0.0f});
    for(int i = 0; i < 4; ++i) ccd.step(0.1f);

    const GNg::sVEC3 *pd = discrete.positions();
    const GNg::sVEC3 *pc = ccd.positions();
    CHECK(pd != 0 && pc != 0);
    if(!pd || !pc) return;
    // 隧穿判据：顶点落到球心下方远处（y < center.y - radius），即穿过了球。
    long belowDisc = 0, belowCCD = 0;
    for(uint32_t i = 0; i < discrete.vertexCount(); ++i) {
        if(pd[i].y < center.y - radius) ++belowDisc;
        if(pc[i].y < center.y - radius) ++belowCCD;
    }
    CHECK(belowDisc > 0); // 离散确实隧穿（证明本测试场景有效）
    CHECK(belowCCD < belowDisc); // CCD 减少隧穿
}

// CCD 默认关：既有球碰撞行为不变（所有顶点仍在球外）。
TEST_CASE(clothContinuousCollisionDefaultOff) {
    cCLOTH cloth;
    sCLOTH_DESC desc = makeDesc(5, 5);
    CHECK(desc.aContinuousCollision == false); // 默认关
    CHECK(cloth.create(desc));
    const GNg::sVEC3 center{0.4f, 0.4f, 0.0f};
    const float radius = 0.15f;
    CHECK(cloth.addSphereCollider(center, radius));
    for(int i = 0; i < 120; ++i) cloth.step(kDt);
    const GNg::sVEC3 *positions = cloth.positions();
    CHECK(positions != 0);
    if(!positions) return;
    for(uint32_t i = 0; i < cloth.vertexCount(); ++i) {
        const GNg::sVEC3 delta{positions[i].x - center.x, positions[i].y - center.y,
                               positions[i].z - center.z};
        CHECK(vecLength(delta) >= radius - 1e-3f);
    }
}

// P1.6 C5 双向耦合：布料落在动态球上 ⇒ 反推冲量把刚体往下推（ world 无重力，纯看反推）。
TEST_CASE(clothDynamicSpherePushesBody) {
    cPHYSICS_WORLD world;
    world.SetGravity(GNg::sVEC3{0.0f, 0.0f, 0.0f});
    const uint32_t body = world.AddBody(
        MakeSphereBody(eBODY_DYNAMIC, GNg::sVEC3{0.0f, 0.0f, 0.0f}, 0.3f, 1.0f));
    CHECK(body != cPHYSICS_WORLD::INVALID_HANDLE);
    world.WakeBody(body);

    cCLOTH cloth;
    sCLOTH_DESC desc = makeDesc(5, 5);
    desc.aPinMode = eCLOTH_PIN_NONE;
    desc.aGravity = GNg::sVEC3{0.0f, -9.81f, 0.0f};
    CHECK(cloth.create(desc));
    CHECK(cloth.addDynamicSphereCollider(world, body, 0.3f));
    cloth.place(GNg::sVEC3{-0.4f, 0.6f, 0.0f}); // 布在球上方
    for(int i = 0; i < 150; ++i) {
        cloth.step(kDt);
        world.Step(kDt);
    }
    const sRIGID_BODY *b = world.GetBody(body);
    CHECK(b != 0);
    if(!b) return;
    // 布料压球 ⇒ 球被反推向下（位置或速度向下）。无世界重力，向下只能来自布料反推。
    CHECK(b->aPos.y < -0.01f || b->aLinVel.y < -0.01f);
    CHECK(allFinite(b->aPos));
    CHECK(allFinite(b->aLinVel));
}

// 动态球碰撞体校验：无效句柄 / 静态刚体 / 半径<=0 拒绝。
TEST_CASE(clothDynamicSphereValidation) {
    cPHYSICS_WORLD world;
    const uint32_t dyn = world.AddBody(
        MakeSphereBody(eBODY_DYNAMIC, GNg::sVEC3{0.0f, 0.0f, 0.0f}, 0.3f, 1.0f));
    const uint32_t stat = world.AddBody(
        MakeSphereBody(eBODY_STATIC, GNg::sVEC3{1.0f, 0.0f, 0.0f}, 0.3f, 0.0f));
    cCLOTH cloth;
    CHECK(cloth.create(makeDesc(4, 4)));
    CHECK(!cloth.addDynamicSphereCollider(world, 9999u, 0.3f)); // 无效句柄
    CHECK(!cloth.addDynamicSphereCollider(world, stat, 0.3f)); // 静态刚体（invMass=0）
    CHECK(!cloth.addDynamicSphereCollider(world, dyn, 0.0f)); // 半径 0
    CHECK(cloth.addDynamicSphereCollider(world, dyn, 0.3f)); // 合法
    CHECK_EQ(cloth.colliderCount(), 1u);
}
