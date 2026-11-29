// gpuCheckSky.cpp — B9 天空管线 GPU 验收（REMAINING_GAPS B9「天空站点未加」补齐）。
//
// 复用 skyShowcase::applySky 的同源 setup（天文时钟 + 天气 + 大气 + 夜空 UBO + 曝光），
// 在 lavapipe 离屏渲染天空盒并回读像素，锁定夜空/极光渲染路径：
//   1) sky.day        ：正午晴天，上半天空明亮非黑（大气 LUT 天空基色）。
//   2) sky.night      ：极夜 aurora=0，上半天空仍有星/气辉/月非黑像素（夜空层启用）。
//   3) sky.aurora     ：极夜 aurora=0.8 + 开环夜曝光，绿主导极光像素显著（帘幕可见）。
//   4) sky.auroraDelta：同场景 aurora 开/关，绿像素增量 > 阈值（隔离极光贡献，防压暗回归）。
//
// 极光压暗回归（CHANGELOG 2026-11-30 / 83bc3ad）：闭环曝光深夜误压夜曝光 ⇒ 极光 G213→G76。
// 本站点用开环夜曝光直绘引擎天空盒，验证「给定正确夜曝光，引擎极光路径渲染可见」，
// 与 demo 曝光逻辑解耦——引擎侧极光绑定/着色器回归会在此暴露。
#include <GN.h>
#include "GN_Vk.h"
#include "skyEnvironment.h"
#include "skyClock.h"
#include "weather.h"
#include "atmosphereParams.h"

#include "gpuCheckSky.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"
#include "gpuTestHooks.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

// 与 gpuCheck3D 同口径的轻量光照 UBO（天空盒不消费直射光，仅占位 pass 参数）。
GN3d::sLIGHT_UBO makeLight() {
    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));
    light.ambientLight[0] = light.ambientLight[1] = light.ambientLight[2] = light.ambientLight[3] = 1.0f;
    light.shadowParams[0] = 2048.0f;
    light.shadowParams[1] = 1.0f;
    return light;
}

// 同源 setup：天文 + 天气 + 大气 + 雾 + 夜空 + 曝光（镜像 skyShowcase::applySky）。
// auroraOverride < 0 用天气预设值；>= 0 强制覆盖（用于极光开/关对照）。
void setupSky(double jd, float lat, const GN3d::WeatherState &w, const GNg::sVEC3 &camPos,
              float camH, float time, float auroraOverride) {
    GN3d::sSKY_CLOCK_INPUT cin;
    cin.julianDay = jd;
    cin.latitudeDeg = lat;
    const GN3d::sCELESTIAL_STATE cel = GN3d::computeCelestialState(cin);

    GN3d::sATMOSPHERE_PARAMS base = GN3d::makeDefaultAtmosphereParams();
    GN3d::sATMOSPHERE_WEATHER_INPUT win{w.cloudCoverage, w.fog, w.sunIntensity};
    const GN3d::sATMOSPHERE_PARAMS atmo = GN3d::mapWeatherToAtmosphere(base, win);

    std::vector<float> lut(256 * 64 * 4);
    GN3d::computeTransmittanceLut(atmo, 256, 64, lut.data());

    GN3d::sSKY_ENV_INPUT ein;
    ein.celestial = cel;
    ein.weather = w;
    ein.atmosphere = atmo;
    ein.transmittanceLut = lut.data();
    ein.lutWidth = 256;
    ein.lutHeight = 64;
    ein.cameraHeight = camH;
    const GN3d::sSKY_ENVIRONMENT env = GN3d::deriveSkyEnvironment(ein);

    // 天空主参数（ horizon/zenith 随昼夜）
    GNg::VkSkyParams sky;
    sky.sunDirection[0] = cel.sunDir.x;
    sky.sunDirection[1] = cel.sunDir.y;
    sky.sunDirection[2] = cel.sunDir.z;
    sky.sunIntensity = env.sunLightIntensity / 12.0f;
    const float nv = env.nightVis;
    sky.horizonColor[0] = env.fogColor.x / 1.8f;
    sky.horizonColor[1] = env.fogColor.y / 1.8f;
    sky.horizonColor[2] = env.fogColor.z / 1.8f;
    sky.zenithColor[0] = 0.16f * (1 - nv) + 0.0002f * nv;
    sky.zenithColor[1] = 0.32f * (1 - nv) + 0.0003f * nv;
    sky.zenithColor[2] = 0.62f * (1 - nv) + 0.0008f * nv;
    sky.cloudCoverage = w.cloudCoverage;
    sky.cloudSharpness = w.cloudSharpness;
    sky.timeSeconds = time;
    sky.windX = w.windX;
    sky.windZ = w.windZ;
    sky.atmosphereMix = 1.0f;
    sky.atmosphereIntensity = 1.8f;
    GNg::GN_VkSetSky(sky);
    const float sunDir[3] = {cel.sunDir.x, cel.sunDir.y, cel.sunDir.z};
    GNg::GN_VkSetAtmosphere(atmo, sunDir);

    // 雾（空气透视开）
    GNg::sFOG_UBO fog;
    std::memset(&fog, 0, sizeof(fog));
    fog.aColor[0] = env.fogColor.x;
    fog.aColor[1] = env.fogColor.y;
    fog.aColor[2] = env.fogColor.z;
    fog.aColor[3] = 1.0f;
    fog.aParams[0] = 0.0005f + w.fog * 0.006f;
    fog.aParams[1] = 0.15f;
    fog.aParams[3] = 0.9f;
    fog.aAtmosphere[0] = cel.sunDir.x;
    fog.aAtmosphere[1] = cel.sunDir.y;
    fog.aAtmosphere[2] = cel.sunDir.z;
    fog.aAtmosphere[3] = atmo.sunIntensity;
    fog.aAtmosphere2[0] = atmo.groundRadius;
    fog.aAtmosphere2[1] = atmo.atmosphereRadius;
    fog.aAtmosphere2[2] = camH;
    fog.aAtmosphere2[3] = 1.0f;
    GNg::GN_VkSetFog(fog);

    // 夜空层
    GNg::sNIGHT_SKY_PARAMS ns;
    float m[9];
    GN3d::celestialWorldToEq(cel, lat, m);
    for (int k = 0; k < 3; ++k) {
        ns.aWorldToEq0[k] = m[k];
        ns.aWorldToEq1[k] = m[3 + k];
        ns.aWorldToEq2[k] = m[6 + k];
    }
    ns.aNight[0] = nv;
    ns.aNight[1] = 0.15f;
    ns.aNight[2] = 1.0f;
    ns.aNight[3] = time;
    ns.aMoon[0] = cel.moonDir.x;
    ns.aMoon[1] = cel.moonDir.y;
    ns.aMoon[2] = cel.moonDir.z;
    ns.aMoon[3] = 0.008f;
    ns.aMoon2[0] = cel.moonIlluminated;
    ns.aMoon2[1] = 0.6f;
    ns.aMoon2[2] = 0.0045f;
    const float moonUp = std::max(0.0f, std::min(1.0f, (cel.moonAltitude / 0.0174533f + 2.0f) / 10.0f));
    ns.aMoon2[3] = cel.moonIlluminated * moonUp * 0.6f;
    ns.aAurora[0] = auroraOverride >= 0.0f ? auroraOverride : env.aurora;
    ns.aAurora[1] = time;
    ns.aSun[0] = cel.sunDir.x;
    ns.aSun[1] = cel.sunDir.y;
    ns.aSun[2] = cel.sunDir.z;
    ns.aCamera[0] = camPos.x;
    ns.aCamera[1] = camPos.y;
    ns.aCamera[2] = camPos.z;
    ns.aCamera[3] = camH / (atmo.atmosphereRadius - atmo.groundRadius);
    ns.aFlags[0] = w.cloudCoverage * 0.7f + std::max(w.rain, w.snow) * 0.6f;
    ns.aFlags[1] = 1.0f;
    ns.aFlags[2] = atmo.groundRadius;
    GNg::GN_VkSetNightSky(ns);

    // 开环夜曝光（引擎极光路径验收口径；demo 闭环逻辑另由 skyShowcase 覆盖）。
    GNg::GN_VkSetExposure(env.exposureEV);
    GNg::GN_VkSetBloom(0.10f, 2.0f, 0.5f);
}

// 仰视相机渲染天空盒一帧，回读整帧。eye 略高、目标上前方 ⇒ 视方向 +y 看天。
bool renderSky(const GNg::sVEC3 &eye, std::vector<uint8_t> &pixels, int &w, int &h) {
    const GNg::sVEC3 target = {eye.x, eye.y + 6.0f, eye.z - 18.0f};
    const GNg::sVEC3 up = {0.0f, 1.0f, 0.0f};
    GNg::sMAT44 view, proj, vp;
    GNg::Mat44LookAtRH(&view, &eye, &target, &up);
    w = (int)Extent().width;
    h = (int)Extent().height;
    const float aspect = h > 0 ? (float)w / (float)h : 1.0f;
    GNg::Mat44PerspectiveVK(&proj, 1.0821f, aspect, 0.1f, 3000.0f); // 62° fov
    GNg::Mat44Mul(&vp, &proj, &view);

    const GN3d::sLIGHT_UBO light = makeLight();
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPass(&vp, &eye, &light, sizeof(light));
    GNg::GN_VkDrawSkybox(&vp);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    return ReadSwapchain(0, 0, w, h, pixels);
}

// 上半 2/3 绿主导极光像素计数（g 明显高于 r/b 且足够亮）。阈值线性域。
long countAurora(const std::vector<uint8_t> &pixels, int w, int h, float gMin, float dom) {
    long n = 0;
    for (int y = 0; y < h * 2 / 3; ++y) {
        for (int x = 0; x < w; ++x) {
            const sFLOAT_PIXEL p = SampleSwapchain(pixels, w, x, y);
            if (p.g > gMin && p.g > p.r + dom && p.g > p.b + dom) ++n;
        }
    }
    return n;
}

// 上半天空非黑像素（星/气辉/月/大气）。
long countLit(const std::vector<uint8_t> &pixels, int w, int h, float thr) {
    long n = 0;
    for (int y = 0; y < h * 2 / 3; ++y) {
        for (int x = 0; x < w; ++x) {
            const sFLOAT_PIXEL p = SampleSwapchain(pixels, w, x, y);
            if (p.r > thr || p.g > thr || p.b > thr) ++n;
        }
    }
    return n;
}

// 极夜场景：67°N，2026-01-03 21:00 UTC（与 skyShowcase seg2 同 jd0，太阳深落地平线下 nightVis≈1）。
const double kPolarNightJd = GN3d::julianDayFromUtc(2026, 1, 3, 21, 0, 0.0);
const float kPolarLat = 67.0f;
const GNg::sVEC3 kEye = {0.0f, 2.0f, 0.0f};

void reportDay() {
    GN3d::WeatherState w = GN3d::weatherPresetState(GN3d::WeatherPreset::CLEAR);
    // 正午：jd 取春分正午附近，45°N 太阳高挂。
    setupSky(2451545.0 + 80.0, 45.0f, w, kEye, 2.0f, 0.0f, -1.0f);
    std::vector<uint8_t> pixels;
    int wpx = 0, hpx = 0;
    if(!renderSky(kEye, pixels, wpx, hpx)) {
        ReportFail("sky.day", "frame or readback failed");
        return;
    }
    const long lit = countLit(pixels, wpx, hpx, 0.05f);
    const long total = (long)wpx * (hpx * 2 / 3);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "upperLit=%ld/%ld (expect > 50%%)", lit, total);
    if(lit > total / 2) ReportPass("sky.day", detail);
    else ReportFail("sky.day", detail);
}

void reportNight() {
    GN3d::WeatherState w = GN3d::weatherPresetState(GN3d::WeatherPreset::AURORA_NIGHT);
    setupSky(kPolarNightJd, kPolarLat, w, kEye, 2.0f, 0.0f, 0.0f); // aurora=0 隔离夜空
    std::vector<uint8_t> pixels;
    int wpx = 0, hpx = 0;
    if(!renderSky(kEye, pixels, wpx, hpx)) {
        ReportFail("sky.night", "frame or readback failed");
        return;
    }
    const long lit = countLit(pixels, wpx, hpx, 0.01f);
    const long total = (long)wpx * (hpx * 2 / 3);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "upperLit=%ld/%ld (expect > 1%% stars/airglow)", lit, total);
    if(lit > total / 100) ReportPass("sky.night", detail);
    else ReportFail("sky.night", detail);
}

void reportAurora() {
    GN3d::WeatherState w = GN3d::weatherPresetState(GN3d::WeatherPreset::AURORA_NIGHT);
    setupSky(kPolarNightJd, kPolarLat, w, kEye, 2.0f, 0.0f, 0.8f);
    std::vector<uint8_t> pixels;
    int wpx = 0, hpx = 0;
    if(!renderSky(kEye, pixels, wpx, hpx)) {
        ReportFail("sky.aurora", "frame or readback failed");
        return;
    }
    const long green = countAurora(pixels, wpx, hpx, 0.04f, 0.02f);
    const long total = (long)wpx * (hpx * 2 / 3);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "auroraGreen=%ld/%ld (expect > 2%%)", green, total);
    if(green > total / 50) ReportPass("sky.aurora", detail);
    else ReportFail("sky.aurora", detail);
}

void reportAuroraDelta() {
    GN3d::WeatherState w = GN3d::weatherPresetState(GN3d::WeatherPreset::AURORA_NIGHT);
    std::vector<uint8_t> on, off;
    int wOn = 0, hOn = 0, wOff = 0, hOff = 0;
    setupSky(kPolarNightJd, kPolarLat, w, kEye, 2.0f, 0.0f, 0.8f);
    const bool onOk = renderSky(kEye, on, wOn, hOn);
    setupSky(kPolarNightJd, kPolarLat, w, kEye, 2.0f, 0.0f, 0.0f);
    const bool offOk = renderSky(kEye, off, wOff, hOff);
    if(!onOk || !offOk) {
        ReportFail("sky.auroraDelta", "frame or readback failed");
        return;
    }
    const long greenOn = countAurora(on, wOn, hOn, 0.04f, 0.02f);
    const long greenOff = countAurora(off, wOff, hOff, 0.04f, 0.02f);
    const long delta = greenOn - greenOff;
    const long total = (long)wOn * (hOn * 2 / 3);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "on=%ld off=%ld delta=%ld/%ld (expect delta > 2%%)",
                  greenOn, greenOff, delta, total);
    if(delta > total / 50) ReportPass("sky.auroraDelta", detail);
    else ReportFail("sky.auroraDelta", detail);
}

// 天空站点改了全局曝光/夜空/雾/天空/bloom，末尾必须恢复默认，否则后续 decal/layer/shader
// 站点会被夜曝光 EV≈7（128×）曝白（实测 8 站 RGBA=1,1,1）。
void resetSkyState() {
    GNg::GN_VkSetExposure(0.0f);
    GNg::GN_VkSetBloom(0.0f, 2.0f, 0.5f);
    GNg::sNIGHT_SKY_PARAMS ns; // 默认 nightVis=0/enable=0 ⇒ 夜空层零贡献
    GNg::GN_VkSetNightSky(ns);
    GNg::sFOG_UBO fog;
    std::memset(&fog, 0, sizeof(fog)); // density=0 关雾
    GNg::GN_VkSetFog(fog);
    GNg::VkSkyParams sky; // 默认天空
    GNg::GN_VkSetSky(sky);
}

} // namespace

void RunSkyChecks() {
    if(!EngineReady()) {
        ReportSkip("sky.setup", "GN_Vk not initialized");
        return;
    }
    if(!Pipe(GNg::eTEST_PIPE_SKYBOX)) {
        ReportSkip("sky.setup", "skyboxPipeline missing (see pipe.skybox)");
        return;
    }
    reportDay();
    reportNight();
    reportAurora();
    reportAuroraDelta();
    resetSkyState();
}

} // namespace GpuCheck