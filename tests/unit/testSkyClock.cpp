// testSkyClock.cpp — 天文时钟：儒略日、至点/分点太阳高度、极昼极夜、月相、恒星日、采样矩阵。
#include "testFramework.h"

#include "skyClock.h"

#include <cmath>

using namespace GN3d;

namespace {
const float kDegToRad = 3.14159265358979f / 180.0f;

sSKY_CLOCK_INPUT at(int y, int mo, int d, int h, int mi, float lat, float lon = 0.0f) {
    sSKY_CLOCK_INPUT in;
    in.julianDay = julianDayFromUtc(y, mo, d, h, mi, 0.0);
    in.latitudeDeg = lat;
    in.longitudeDeg = lon;
    return in;
}
} // namespace

TEST_CASE(skyClockJulianDayJ2000) {
    CHECK_NEAR(julianDayFromUtc(2000, 1, 1, 12, 0, 0.0), 2451545.0, 1e-6);
    CHECK_NEAR(julianDayFromUtc(2000, 1, 1, 0, 0, 0.0), 2451544.5, 1e-6);
}

TEST_CASE(skyClockEquinoxNoonAltitude) {
    // 春分正午（地方时 ~12:00，经度 0）：太阳高度 ≈ 90° - 纬度。
    const sCELESTIAL_STATE st = computeCelestialState(at(2026, 3, 20, 12, 0, 45.0f));
    CHECK_NEAR(st.sunAltitude / kDegToRad, 45.0f, 2.0f);
}

TEST_CASE(skyClockSolsticeNoonAltitude) {
    const sCELESTIAL_STATE summer = computeCelestialState(at(2026, 6, 21, 12, 0, 45.0f));
    CHECK_NEAR(summer.sunAltitude / kDegToRad, 68.4f, 2.0f); // 90-45+23.44
    const sCELESTIAL_STATE winter = computeCelestialState(at(2026, 12, 21, 12, 0, 45.0f));
    CHECK_NEAR(winter.sunAltitude / kDegToRad, 21.6f, 2.0f); // 90-45-23.44
}

TEST_CASE(skyClockMidnightSunBelowHorizon) {
    const sCELESTIAL_STATE st = computeCelestialState(at(2026, 12, 21, 0, 0, 45.0f));
    CHECK(st.sunAltitude / kDegToRad < -20.0f);
}

TEST_CASE(skyClockPolarNightAndDay) {
    // 70°N 冬至正午：极夜（太阳在地平线下）。
    const sCELESTIAL_STATE polarNight = computeCelestialState(at(2026, 12, 21, 12, 0, 70.0f));
    CHECK(polarNight.sunAltitude < 0.0f);
    // 70°N 夏至子夜：极昼（太阳仍在地平线上）。
    const sCELESTIAL_STATE polarDay = computeCelestialState(at(2026, 6, 21, 0, 0, 70.0f));
    CHECK(polarDay.sunAltitude > 0.0f);
}

TEST_CASE(skyClockSunRisesInEast) {
    // 赤道春分 ~06:00：太阳在东方（+x），高度近 0。
    const sCELESTIAL_STATE st = computeCelestialState(at(2026, 3, 20, 6, 0, 0.0f));
    CHECK(st.sunDir.x > 0.5f);
    CHECK(std::fabs(st.sunAltitude / kDegToRad) < 3.0f);
}

TEST_CASE(skyClockMoonPhaseKnownDates) {
    // 2026-01-03 满月、2026-01-18 新月（天文年历）。
    const sCELESTIAL_STATE full = computeCelestialState(at(2026, 1, 3, 12, 0, 45.0f));
    CHECK(full.moonIlluminated > 0.95f);
    const sCELESTIAL_STATE newMoon = computeCelestialState(at(2026, 1, 18, 12, 0, 45.0f));
    CHECK(newMoon.moonIlluminated < 0.05f);
}

TEST_CASE(skyClockSiderealDay) {
    // 恒星日 ≈ 23h56m04s：过一个恒星日后本地恒星时角回到原值（mod 2π）。
    const sSKY_CLOCK_INPUT a = at(2026, 1, 3, 22, 0, 45.0f);
    sSKY_CLOCK_INPUT b = a;
    b.julianDay += 23.9344696 / 24.0;
    const sCELESTIAL_STATE sa = computeCelestialState(a);
    const sCELESTIAL_STATE sb = computeCelestialState(b);
    float d = sb.siderealAngle - sa.siderealAngle;
    d = std::fmod(d + 3.14159265f * 3.0f, 3.14159265f * 2.0f) - 3.14159265f;
    CHECK(std::fabs(d) < 0.01f);
}

TEST_CASE(skyClockWorldToEqOrthonormal) {
    const sCELESTIAL_STATE st = computeCelestialState(at(2026, 1, 3, 22, 0, 45.0f));
    float m[9];
    celestialWorldToEq(st, 45.0f, m);
    // M·Mᵀ = I（行向量两两正交、单位长）。
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            float dot = 0.0f;
            for (int k = 0; k < 3; ++k) dot += m[r * 3 + k] * m[c * 3 + k];
            CHECK_NEAR(dot, r == c ? 1.0f : 0.0f, 1e-5);
        }
    }
    // 北天极的世界方向 (0, sinφ, cosφ) 应映射回赤道系 +Z。
    const float lat = 45.0f * kDegToRad;
    const float w[3] = {0.0f, std::sin(lat), std::cos(lat)};
    float eq[3] = {0, 0, 0};
    for (int r = 0; r < 3; ++r)
        for (int k = 0; k < 3; ++k) eq[r] += m[r * 3 + k] * w[k];
    CHECK_NEAR(eq[0], 0.0f, 1e-5);
    CHECK_NEAR(eq[1], 0.0f, 1e-5);
    CHECK_NEAR(eq[2], 1.0f, 1e-5);
}

TEST_CASE(skyClockDeterministicAndClamped) {
    const sSKY_CLOCK_INPUT in = at(2026, 1, 3, 22, 0, 45.0f);
    const sCELESTIAL_STATE a = computeCelestialState(in);
    const sCELESTIAL_STATE b = computeCelestialState(in);
    CHECK_NEAR(a.sunDir.x, b.sunDir.x, 0.0f);
    CHECK_NEAR(a.moonIlluminated, b.moonIlluminated, 0.0f);
    sSKY_CLOCK_INPUT bad = in;
    bad.latitudeDeg = 200.0f; // 越界 → 钳到 90，不产生 NaN
    bad.longitudeDeg = -500.0f;
    const sCELESTIAL_STATE c = computeCelestialState(bad);
    CHECK(std::isfinite(c.sunDir.x) && std::isfinite(c.sunAltitude));
}
