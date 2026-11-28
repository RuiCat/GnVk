// testSkyEnvironment.cpp — 环境快照：昼夜曲线、曝光、太阳透射率色、月光、雾色同源、极光透传。
#include "testFramework.h"

#include "skyEnvironment.h"

#include <cmath>

using namespace GN3d;

namespace {
const float kDegToRad = 3.14159265358979f / 180.0f;

sSKY_ENV_INPUT makeInput(float sunAltDeg, float moonAltDeg, float moonIllum) {
    sSKY_ENV_INPUT in;
    in.celestial.sunAltitude = sunAltDeg * kDegToRad;
    in.celestial.moonAltitude = moonAltDeg * kDegToRad;
    in.celestial.moonIlluminated = moonIllum;
    // 太阳方向按高度角构造（方位任取 +z 北）；月亮同理。
    in.celestial.sunDir = {0.0f, std::sin(in.celestial.sunAltitude),
                           std::cos(in.celestial.sunAltitude)};
    in.celestial.moonDir = {0.0f, std::sin(in.celestial.moonAltitude),
                            std::cos(in.celestial.moonAltitude)};
    in.weather = weatherPresetState(WeatherPreset::CLEAR);
    in.atmosphere = makeDefaultAtmosphereParams();
    return in;
}
} // namespace

TEST_CASE(skyEnvNoonClear) {
    const sSKY_ENVIRONMENT env = deriveSkyEnvironment(makeInput(60.0f, -30.0f, 0.0f));
    CHECK_NEAR(env.nightVis, 0.0f, 1e-5);
    CHECK_NEAR(env.exposureEV, 0.0f, 0.1f);
    CHECK(env.sunLightIntensity > 1.0f);
    CHECK(env.ambientScale > 0.5f);
}

TEST_CASE(skyEnvMidnight) {
    const sSKY_ENVIRONMENT env = deriveSkyEnvironment(makeInput(-40.0f, -10.0f, 0.0f));
    CHECK_NEAR(env.nightVis, 1.0f, 1e-5);
    CHECK(env.exposureEV > 6.0f);
    CHECK_NEAR(env.sunLightIntensity, 0.0f, 1e-6);
    CHECK(env.ambientScale < 0.1f);
    CHECK(env.ambientScale >= 0.005f);
}

TEST_CASE(skyEnvTwilightPartial) {
    const sSKY_ENVIRONMENT env = deriveSkyEnvironment(makeInput(-10.0f, 0.0f, 0.0f));
    CHECK(env.nightVis > 0.0f && env.nightVis < 1.0f);
    CHECK(env.exposureEV > 0.0f && env.exposureEV < 7.0f);
}

TEST_CASE(skyEnvMoonlightPhaseAndAltitude) {
    const sSKY_ENVIRONMENT full = deriveSkyEnvironment(makeInput(-40.0f, 40.0f, 1.0f));
    CHECK(full.moonLightIntensity > 0.001f);
    const sSKY_ENVIRONMENT newMoon = deriveSkyEnvironment(makeInput(-40.0f, 40.0f, 0.0f));
    CHECK_NEAR(newMoon.moonLightIntensity, 0.0f, 1e-6);
    const sSKY_ENVIRONMENT below = deriveSkyEnvironment(makeInput(-40.0f, -10.0f, 1.0f));
    CHECK_NEAR(below.moonLightIntensity, 0.0f, 1e-6);
    // 月光远弱于阳光（渲染压缩口径 1/1000）：以正午阳光常量 12 为基准，
    // 夜间 sunLightIntensity=0 不能作右端（否则阈值退化为 0.01 误报）。
    CHECK(full.moonLightIntensity <= 12.0f * 0.001f + 1e-6f);
}

TEST_CASE(skyEnvSunsetColorReddish) {
    const sSKY_ENVIRONMENT env = deriveSkyEnvironment(makeInput(2.0f, 0.0f, 0.0f));
    CHECK(env.sunLightColor.x > env.sunLightColor.z); // 低空透射率红 > 蓝
    CHECK(env.sunLightIntensity > 0.0f);
}

TEST_CASE(skyEnvFogColorDayNight) {
    const sSKY_ENVIRONMENT day = deriveSkyEnvironment(makeInput(45.0f, 0.0f, 0.0f));
    const sSKY_ENVIRONMENT night = deriveSkyEnvironment(makeInput(-40.0f, 0.0f, 0.0f));
    const float dayLum = day.fogColor.x + day.fogColor.y + day.fogColor.z;
    const float nightLum = night.fogColor.x + night.fogColor.y + night.fogColor.z;
    CHECK(dayLum > nightLum * 5.0f); // 夜雾显著暗于昼雾
    CHECK(nightLum > 0.0f);          // 但不是纯黑
}

TEST_CASE(skyEnvAuroraPassthroughAndClamp) {
    sSKY_ENV_INPUT in = makeInput(-40.0f, 20.0f, 0.5f);
    in.weather.aurora = 0.8f;
    CHECK_NEAR(deriveSkyEnvironment(in).aurora, 0.8f, 1e-5);
    in.weather.aurora = 5.0f; // 越界钳到 1
    CHECK_NEAR(deriveSkyEnvironment(in).aurora, 1.0f, 1e-5);
    in.weather.aurora = std::nanf("");
    CHECK_NEAR(deriveSkyEnvironment(in).aurora, 0.0f, 1e-5);
}

TEST_CASE(skyEnvDeterministic) {
    const sSKY_ENV_INPUT in = makeInput(-12.0f, 30.0f, 0.7f);
    const sSKY_ENVIRONMENT a = deriveSkyEnvironment(in);
    const sSKY_ENVIRONMENT b = deriveSkyEnvironment(in);
    CHECK_NEAR(a.exposureEV, b.exposureEV, 0.0f);
    CHECK_NEAR(a.fogColor.y, b.fogColor.y, 0.0f);
}
