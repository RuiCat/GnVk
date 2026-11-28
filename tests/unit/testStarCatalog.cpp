// testStarCatalog.cpp — 星表：数量/亮星序、Pogson 星等、B-V 色、烘焙确定性与能量、北极星位置。
#include "testFramework.h"

#include "starCatalog.h"

#include <cmath>

using namespace GN3d;

TEST_CASE(starCatalogCountAndBrightest) {
    CHECK(starCatalogCount() > 1000u);
    const sSTAR *stars = starCatalogData();
    CHECK_NEAR(stars[0].mag, -1.46f, 0.01f); // Sirius 居首
    // 按星等升序（亮→暗）。
    for (uint32_t i = 1; i < starCatalogCount(); ++i)
        CHECK(stars[i].mag >= stars[i - 1].mag - 1e-4f);
}

TEST_CASE(starFluxPogson) {
    CHECK_NEAR(starFlux(0.0f), 1.0f, 1e-5);
    CHECK(starFlux(-1.46f) > starFlux(0.0f));
    CHECK(starFlux(0.0f) > starFlux(5.0f));
    CHECK_NEAR(starFlux(5.0f), 0.01f, 1e-4); // 5 星等 = 1/100
}

TEST_CASE(starColorFromBv) {
    const GNg::sVEC3 hot = starColorFromBv(-0.3f);
    CHECK(hot.z > hot.x); // 热星偏蓝
    const GNg::sVEC3 cool = starColorFromBv(1.5f);
    CHECK(cool.x > cool.z); // 冷星偏红
    const GNg::sVEC3 nan = starColorFromBv(std::nanf(""));
    CHECK(std::isfinite(nan.x) && std::isfinite(nan.z));
}

TEST_CASE(starBakeDeterministicAndSized) {
    std::vector<float> a, b;
    CHECK(bakeStarCubemap(128, a));
    CHECK(bakeStarCubemap(128, b));
    CHECK(a.size() == static_cast<size_t>(128) * 128 * 6 * 4);
    CHECK(a == b); // 逐位一致
    size_t nonZero = 0;
    for (size_t i = 0; i < a.size(); i += 4)
        if (a[i] + a[i + 1] + a[i + 2] > 0.0f) ++nonZero;
    CHECK(nonZero > 1000u); // 每颗星至少一个亮像素
    std::vector<float> bad;
    CHECK(!bakeStarCubemap(0, bad));
    CHECK(!bakeStarCubemap(100, bad)); // 非 2 的幂
    CHECK(bad.empty());
}

TEST_CASE(starBakeEnergyConservation) {
    // 全图能量 ≈ 所有恒星 flux 之和（边缘截断损失 < 5%）。
    std::vector<float> rgba;
    CHECK(bakeStarCubemap(256, rgba));
    double sum = 0.0;
    for (size_t i = 0; i < rgba.size(); i += 4) sum += rgba[i] + rgba[i + 1] + rgba[i + 2];
    double expect = 0.0;
    const sSTAR *stars = starCatalogData();
    for (uint32_t i = 0; i < starCatalogCount(); ++i) {
        const GNg::sVEC3 c = starColorFromBv(stars[i].bv);
        expect += starFlux(stars[i].mag) * (c.x + c.y + c.z);
    }
    CHECK(sum > expect * 0.95);
    CHECK(sum < expect * 1.01);
}

TEST_CASE(starBakePolarisNearPoleFaceCenter) {
    // 北极星 dec≈89.26° → 赤道系近 +Z → +Z 面（face 4）中心附近。
    const sSTAR *stars = starCatalogData();
    const sSTAR *polaris = nullptr;
    for (uint32_t i = 0; i < starCatalogCount(); ++i)
        if (stars[i].dec > 89.0f * 3.14159265f / 180.0f) { polaris = &stars[i]; break; }
    CHECK(polaris != nullptr);
    const GNg::sVEC3 dir = starEquatorialDir(*polaris);
    CHECK(dir.z > 0.99f);
    std::vector<float> rgba;
    CHECK(bakeStarCubemap(128, rgba));
    // face 4 中心 8px 内应有亮像素。
    bool found = false;
    for (int y = 60; y < 68 && !found; ++y)
        for (int x = 60; x < 68 && !found; ++x) {
            const float *t = &rgba[(static_cast<size_t>(4) * 128 * 128 + y * 128 + x) * 4];
            if (t[0] + t[1] + t[2] > 0.01f) found = true;
        }
    CHECK(found);
}
