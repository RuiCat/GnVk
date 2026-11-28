// skyClock.cpp — 天文时钟：低精度太阳/月亮星历 + 恒星时（Meeus 低精度章）。
//
// 精度口径：太阳 ~0.5°、月亮 ~1°（只取主项），渲染足够；
// 月亮未含摄动全表，月相误差 < 1%，不做导航用途。
#include "skyClock.h"

#include <cmath>

namespace GN3d {

namespace {

const double kDegToRad = 3.14159265358979323846 / 180.0;
const double kTwoPi = 2.0 * 3.14159265358979323846;

double wrapDeg(double deg) {
    double r = std::fmod(deg, 360.0);
    if (r < 0.0) r += 360.0;
    return r;
}

double clampDouble(double v, double lo, double hi) {
    if (!std::isfinite(v)) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

// 黄经/黄纬（弧度）→ 赤道坐标（弧度 ra/dec），ε 为黄赤交角（弧度）。
void eclipticToEquatorial(double lambda, double beta, double eps, double &ra, double &dec) {
    const double sl = std::sin(lambda), cl = std::cos(lambda);
    const double sb = std::sin(beta), cb = std::cos(beta);
    const double se = std::sin(eps), ce = std::cos(eps);
    ra = std::atan2(sl * ce - std::tan(beta) * se, cl);
    dec = std::asin(sb * ce + cb * se * sl);
    if (ra < 0.0) ra += kTwoPi;
}

// 赤道坐标 + 本地恒星时 → 世界方向（x=东 y=上 z=北）与高度角。
GNg::sVEC3 equatorialToWorld(double ra, double dec, double lst, double lat,
                             float &altitude) {
    const double h = lst - ra; // 时角
    const double sd = std::sin(dec), cd = std::cos(dec);
    const double sp = std::sin(lat), cp = std::cos(lat);
    const double sh = std::sin(h), ch = std::cos(h);
    const double up = sp * sd + cp * cd * ch;
    const double east = -cd * sh;
    const double north = cp * sd - sp * cd * ch;
    altitude = static_cast<float>(std::asin(clampDouble(up, -1.0, 1.0)));
    GNg::sVEC3 dir;
    dir.x = static_cast<float>(east);
    dir.y = static_cast<float>(up);
    dir.z = static_cast<float>(north);
    return dir; // E²+U²+N²=1（解析恒等式），无需再归一化
}

} // namespace

double julianDayFromUtc(int year, int month, int day, int hour, int minute, double second) {
    int y = year, m = month;
    if (m <= 2) { y -= 1; m += 12; }
    const int a = y / 100;
    const int b = 2 - a + a / 4;
    const double dayFrac = (hour + minute / 60.0 + second / 3600.0) / 24.0;
    return std::floor(365.25 * (y + 4716)) + std::floor(30.6001 * (m + 1)) + day + b -
           1524.5 + dayFrac;
}

sCELESTIAL_STATE computeCelestialState(const sSKY_CLOCK_INPUT &input) {
    sCELESTIAL_STATE out;
    const double jd = std::isfinite(input.julianDay) ? input.julianDay : 2451545.0;
    const double lat = clampDouble(input.latitudeDeg, -90.0, 90.0) * kDegToRad;
    const double lon = clampDouble(input.longitudeDeg, -180.0, 180.0);
    const double n = jd - 2451545.0;

    // ── 太阳（Meeus ch.25 低精度）──
    const double sunL = wrapDeg(280.460 + 0.9856474 * n);
    const double sunG = wrapDeg(357.528 + 0.9856003 * n) * kDegToRad;
    const double sunLambda =
        (sunL + 1.915 * std::sin(sunG) + 0.020 * std::sin(2.0 * sunG)) * kDegToRad;
    const double eps = (23.439 - 0.0000004 * n) * kDegToRad;
    double sunRa = 0.0, sunDec = 0.0;
    eclipticToEquatorial(sunLambda, 0.0, eps, sunRa, sunDec);

    // ── 月亮（Meeus ch.47 主项）──
    const double moonL = wrapDeg(218.316 + 13.176396 * n);
    const double moonM = wrapDeg(134.963 + 13.064993 * n) * kDegToRad;
    const double moonF = wrapDeg(93.272 + 13.229350 * n) * kDegToRad;
    const double moonLambda = (moonL + 6.289 * std::sin(moonM)) * kDegToRad;
    const double moonBeta = 5.128 * std::sin(moonF) * kDegToRad;
    double moonRa = 0.0, moonDec = 0.0;
    eclipticToEquatorial(moonLambda, moonBeta, eps, moonRa, moonDec);

    // ── 本地恒星时（GMST 线性式 + 经度）──
    const double gmst = wrapDeg(280.46061837 + 360.98564736629 * n);
    const double lst = wrapDeg(gmst + lon) * kDegToRad;
    out.siderealAngle = static_cast<float>(lst);

    out.sunDir = equatorialToWorld(sunRa, sunDec, lst, lat, out.sunAltitude);
    out.moonDir = equatorialToWorld(moonRa, moonDec, lst, lat, out.moonAltitude);

    // ── 月相：日-月距角（球面余弦）→ 照亮比 ──
    const double cosElong = std::cos(moonBeta) * std::cos(moonLambda - sunLambda);
    const double elong = std::acos(clampDouble(cosElong, -1.0, 1.0));
    out.moonPhaseAngle = static_cast<float>(elong);
    out.moonIlluminated = static_cast<float>((1.0 - std::cos(elong)) * 0.5);
    return out;
}

void celestialWorldToEq(const sCELESTIAL_STATE &state, float latitudeDeg,
                        float outRowMajor[9]) {
    if (!outRowMajor) return;
    const double lst = state.siderealAngle;
    const double lat = clampDouble(latitudeDeg, -90.0, 90.0) * kDegToRad;
    const double sl = std::sin(lst), cl = std::cos(lst);
    const double sp = std::sin(lat), cp = std::cos(lat);
    // world = M·eq（E/U/N 三行）；采样用 eq = Mᵀ·world。
    const float m[9] = {
        static_cast<float>(-sl), static_cast<float>(cl), 0.0f,
        static_cast<float>(cp * cl), static_cast<float>(cp * sl), static_cast<float>(sp),
        static_cast<float>(-sp * cl), static_cast<float>(-sp * sl), static_cast<float>(cp)};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) outRowMajor[r * 3 + c] = m[c * 3 + r];
}

} // namespace GN3d
