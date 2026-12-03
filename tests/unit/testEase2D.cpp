// testEase2D.cpp — 2D 库 P6 标准缓动族验收（纯 CPU，Penner 公式）。
#include <GN.h>
#include "testFramework.h"
#include <cmath>

TEST_CASE(easeEndpointsAllTypes) {
    for (int i = 0; i < GNg::eEASE_TYPE_NUM; ++i) {
        GNg::eEASE_TYPE t = (GNg::eEASE_TYPE)i;
        CHECK_NEAR(GNg::EaseValue(t, 0.0f), 0.0f, 1e-5f);
        CHECK_NEAR(GNg::EaseValue(t, 1.0f), 1.0f, 1e-5f);
    }
}

TEST_CASE(easeQuadKnownValues) {
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_QUAD_IN, 0.5f), 0.25f, 1e-5f);
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_QUAD_OUT, 0.5f), 0.75f, 1e-5f);
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_CUBIC_IN, 0.5f), 0.125f, 1e-5f);
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_LINEAR, 0.37f), 0.37f, 1e-5f);
}

TEST_CASE(easeClampAndUnknown) {
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_QUAD_IN, -0.5f), 0.0f, 1e-5f);
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_QUAD_IN, 1.5f), 1.0f, 1e-5f);
    CHECK_NEAR(GNg::EaseValue((GNg::eEASE_TYPE)999, 0.3f), 0.3f, 1e-5f); // 未知退化线性
}

TEST_CASE(easeBackOvershoot) {
    // back_in 在中段会低于 0（过冲），端点仍锚定
    float v = GNg::EaseValue(GNg::eEASE_BACK_IN, 0.4f);
    CHECK(v < 0.0f);
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_BACK_OUT, 1.0f), 1.0f, 1e-5f);
}

TEST_CASE(easeBounceShape) {
    CHECK_NEAR(GNg::EaseValue(GNg::eEASE_BOUNCE_OUT, 1.0f / 2.75f), 7.5625f / (2.75f * 2.75f), 1e-4f);
    CHECK(GNg::EaseValue(GNg::eEASE_BOUNCE_OUT, 0.9f) > 0.9f);
}

TEST_CASE(linearWithEaseBridge) {
    CHECK_NEAR(GNg::LinearWithEase(10.0f, 20.0f, 500, 1000, GNg::eEASE_QUAD_IN), 12.5f, 1e-4f);
    CHECK_NEAR(GNg::LinearWithEase(10.0f, 20.0f, 1000, 1000, GNg::eEASE_EXPO_OUT), 20.0f, 1e-4f);
    CHECK_NEAR(GNg::LinearWithEase(10.0f, 20.0f, 5, 0, GNg::eEASE_LINEAR), 20.0f, 1e-5f); // 零时长守卫
}
