// tests/skyShowcase/main.cpp — 天空管线 v2 真实场景验收（SKY_PIPELINE_PLAN P6）。
//
// 山谷营地场景：程序化地形 + 木屋 + 松林 + 岩石 + 篝火（夜間主局部光）。
// 三段验收（30fps，逐帧 PNG → make skyShowcaseVideo 编码 mp4）：
//   cycle   360帧：2026-01-03 45°N 24h 昼夜 timelapse（日出→正午→日落→星夜满月→黎明）
//   weather 270帧：雨(昼)→雪(黄昏)→雾(夜)，时间连续推进 10:00→20:00
//   aurora  180帧：67°N 极夜边缘 21:00→23:00，极光 + 微雪 + 满月
// 每帧：天文时钟 → 天气 → 环境快照 → 天空/大气/雾/夜空/光照/曝光 同源接线。
#include <GN.h>
#include "GN_3Dmath.h"
#include "GN_3Dmodel.h"
#include "GN_3Dlight.h"
#include "GN_3Dcamera.h"
#include "GN_ShadowCascade.h"
#include "GN_Spatial.h"
#include "skyClock.h"
#include "skyEnvironment.h"
#include "weather.h"
#include "atmosphereParams.h"

#include <png.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// PreFrame 回调指针（GN_Init.cpp 全局）：BeginFrame 会开 2D pass，故 IBL 重烘只能挂
// 在 PreFrame（pass 前 GPU 安全窗口）。引擎未提供公开 setter，此处 extern 挂钩。
extern void (*GT_pFuncPreFrame)(unsigned int);

namespace {

int gWidth = 1280, gHeight = 720, gFrames = 810;
const char *gOutDir = ".local/video/sky-frames";
int gOnlySeg = -1; // -1=全部；0/1/2=单段
float gTime = 0.0f;

GN3d::cLIGHT *gLight = nullptr;
GN3d::cCAMERA gCamera;
std::vector<GN3d::cMODEL *> gModels;
std::vector<GN3d::cMODEL *> gCasters;
GN3d::sSHADOW_STATE gShadow;
GN3d::WeatherSystem gWeather;
GN3d::sAABB gCasterBox;
GN3d::cMODEL *gWindow = nullptr;
GN3d::cMODEL *gFlame = nullptr;
int gSunSlot = -1, gMoonSlot = -1, gFireSlot = -1;

GN3d::cPARTICLE_SYSTEM gRain, gSnow;
std::vector<GN3d::sPARTICLE> gRainDraw, gSnowDraw;
std::vector<float> gLut;
GN3d::sATMOSPHERE_PARAMS gLutParams;
bool gLutValid = false;
int gLastPreset = -1;
int gLastSeg = -1;
uint32_t gFrameInSeg = 0;
int gFrameIndex = 0;
bool gPendingRebake = false;
void preFrame(unsigned int nTime); // 定义在文件尾（onFrame 旁）

struct SegDef {
    int frames;
    float lat;
    double jd0;
    double jdPerFrame;
    float yaw0;
};
// 静态初始化（main 在 AppInit 之前就要读段长）。
SegDef gSegs[3] = {
    {360, 45.0f, 0, 1.0 / 360, 0.6f},
    {270, 45.0f, 0, 10.0 / 24 / 270, 2.2f},
    {180, 67.0f, 0, 2.0 / 24 / 180, 3.14159f},
};
GN3d::sSKY_ENVIRONMENT gEnv; // applySky 每帧写入；云/降水接线复用

// ── 地形高度（营地中心平整）──
float hash2(float x, float y) {
    float s = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f;
    return s - std::floor(s);
}
float vnoise(float x, float y) {
    float ix = std::floor(x), iy = std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    float a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}
float terrainH(float x, float z) {
    float h = (vnoise(x * 0.008f, z * 0.008f) - 0.5f) * 16.0f +
              (vnoise(x * 0.03f + 7.0f, z * 0.03f) - 0.5f) * 3.0f;
    float r = std::sqrt(x * x + z * z);
    float flat = r < 18.0f ? 0.0f : (r > 45.0f ? 1.0f : (r - 18.0f) / 27.0f);
    flat = flat * flat * (3 - 2 * flat);
    return h * flat;
}

// ── 建模工具（顶点布局 11 float：pos3 normal3 color3 uv2，同 lightLab）──
GN3d::cMODEL *makeCyl(float rTop, float rBot, float h, int slices, float r, float g, float b) {
    GN3d::cMODEL *m = new GN3d::cMODEL();
    std::memcpy(m->aName, "Cyl", sizeof("Cyl"));
    m->aMeshCount = 1;
    m->aMeshes = new GN3d::sMESH[1];
    GN3d::sMESH &mesh = m->aMeshes[0];
    mesh.aDiffuse[0] = r; mesh.aDiffuse[1] = g; mesh.aDiffuse[2] = b;
    mesh.aShininess = 16.0f;
    const float PI = 3.14159265f;
    int vc = 2 * (slices + 1) + 2 * (slices + 2), ic = slices * 6 + 2 * slices * 3;
    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];
    int vi = 0;
    auto put = [&](float x, float y, float z, float nx, float ny, float nz) {
        int o = vi * 11;
        v[o] = x; v[o + 1] = y; v[o + 2] = z;
        v[o + 3] = nx; v[o + 4] = ny; v[o + 5] = nz;
        v[o + 6] = 1; v[o + 7] = 1; v[o + 8] = 1; v[o + 9] = 0; v[o + 10] = 0;
        return vi++;
    };
    for (int ring = 0; ring < 2; ++ring) {
        float y = ring == 0 ? 0.0f : h, rad = ring == 0 ? rBot : rTop;
        for (int j = 0; j <= slices; ++j) {
            float th = 2 * PI * j / slices, c = std::cos(th), s = std::sin(th);
            put(c * rad, y, s * rad, c, 0.3f, s);
        }
    }
    int ii = 0;
    for (int j = 0; j < slices; ++j) {
        int b0 = j, b1 = j + 1, t0 = slices + 1 + j, t1 = slices + 2 + j;
        idx[ii++] = b0; idx[ii++] = t0; idx[ii++] = b1;
        idx[ii++] = b1; idx[ii++] = t0; idx[ii++] = t1;
    }
    for (int cap = 0; cap < 2; ++cap) {
        float y = cap == 0 ? 0.0f : h, rad = cap == 0 ? rBot : rTop;
        float ny = cap == 0 ? -1.0f : 1.0f;
        int ctr = put(0, y, 0, 0, ny, 0), first = vi;
        for (int j = 0; j <= slices; ++j) {
            float th = 2 * PI * j / slices;
            put(std::cos(th) * rad, y, std::sin(th) * rad, 0, ny, 0);
        }
        for (int j = 0; j < slices; ++j) {
            if (cap == 0) { idx[ii++] = ctr; idx[ii++] = first + j + 1; idx[ii++] = first + j; }
            else { idx[ii++] = ctr; idx[ii++] = first + j; idx[ii++] = first + j + 1; }
        }
    }
    mesh.aVertices = v; mesh.aIndices = idx;
    mesh.aVertexCount = (uint32_t)vc; mesh.aIndexCount = (uint32_t)ic;
    m->computeWorldAABB();
    return m;
}

GN3d::cMODEL *box(float sx, float sy, float sz, float r, float g, float b, float shin = 16.0f) {
    GN3d::cMODEL *m = GN3d::CreateCubeModel(1.0f, r, g, b);
    m->SetScale(sx, sy, sz);
    m->aMeshes[0].aShininess = shin;
    return m;
}

void place(GN3d::cMODEL *m, float x, float y, float z, bool caster = true) {
    m->SetPosition(x, y, z);
    m->computeWorldAABB();
    gModels.push_back(m);
    if (caster) { gCasters.push_back(m); gCasterBox.Expand(m->aWorldAABB); }
}

void setDiffuse(GN3d::cMODEL *m, float r, float g, float b) {
    m->aMeshes[0].aDiffuse[0] = r; m->aMeshes[0].aDiffuse[1] = g; m->aMeshes[0].aDiffuse[2] = b;
}

void buildTerrain() {
    const int N = 80;
    const float S = 500.0f;
    GN3d::cMODEL *m = new GN3d::cMODEL();
    std::memcpy(m->aName, "Terrain", sizeof("Terrain"));
    m->aMeshCount = 1;
    m->aMeshes = new GN3d::sMESH[1];
    GN3d::sMESH &mesh = m->aMeshes[0];
    mesh.aDiffuse[0] = 0.15f; mesh.aDiffuse[1] = 0.19f; mesh.aDiffuse[2] = 0.12f;
    mesh.aShininess = 8.0f;
    int vc = (N + 1) * (N + 1), ic = N * N * 6;
    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];
    auto H = [&](int i, int j) {
        return terrainH((i - N / 2.0f) * S / N, (j - N / 2.0f) * S / N);
    };
    int vi = 0;
    for (int j = 0; j <= N; ++j) {
        for (int i = 0; i <= N; ++i) {
            float x = (i - N / 2.0f) * S / N, z = (j - N / 2.0f) * S / N;
            float dx = H(i + 1, j) - H(i - 1 < 0 ? 0 : i - 1, j);
            float dz = H(i, j + 1 > N ? N : j + 1) - H(i, j - 1 < 0 ? 0 : j - 1);
            float nx = -dx, ny = 2.0f * S / N, nz = -dz;
            float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            int o = vi * 11;
            v[o] = x; v[o + 1] = H(i, j); v[o + 2] = z;
            v[o + 3] = nx / nl; v[o + 4] = ny / nl; v[o + 5] = nz / nl;
            v[o + 6] = 1; v[o + 7] = 1; v[o + 8] = 1; v[o + 9] = 0; v[o + 10] = 0;
            ++vi;
        }
    }
    int ii = 0;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            int a = j * (N + 1) + i, b = a + 1, c = a + N + 1, d = c + 1;
            idx[ii++] = a; idx[ii++] = c; idx[ii++] = b;
            idx[ii++] = b; idx[ii++] = c; idx[ii++] = d;
        }
    mesh.aVertices = v; mesh.aIndices = idx;
    mesh.aVertexCount = (uint32_t)vc; mesh.aIndexCount = (uint32_t)ic;
    m->computeWorldAABB();
    gModels.push_back(m); // 地形只承接阴影，不投影
}

void buildScene() {
    buildTerrain();
    // 冰 pond（营地旁，镜面高光反射天空/月光）
    GN3d::cMODEL *pond = makeCyl(7.0f, 7.0f, 0.06f, 40, 0.04f, 0.06f, 0.09f);
    pond->aMeshes[0].aShininess = 160.0f;
    place(pond, 10.0f, 0.01f, 8.0f, false);
    // 木屋
    GN3d::cMODEL *walls = box(4.0f, 2.6f, 3.2f, 0.24f, 0.17f, 0.11f, 12.0f);
    place(walls, -6.0f, 1.3f, -4.0f);
    GNg::sQUAT q;
    GNg::sVEC3 ax{1, 0, 0};
    GNg::QuatFromAxisAngle(&q, &ax, 0.62f);
    GN3d::cMODEL *roofL = box(4.6f, 0.12f, 2.3f, 0.13f, 0.10f, 0.08f, 8.0f);
    roofL->SetRotation(q);
    place(roofL, -6.0f, 3.35f, -4.85f);
    GNg::QuatFromAxisAngle(&q, &ax, -0.62f);
    GN3d::cMODEL *roofR = box(4.6f, 0.12f, 2.3f, 0.13f, 0.10f, 0.08f, 8.0f);
    roofR->SetRotation(q);
    place(roofR, -6.0f, 3.35f, -3.15f);
    gWindow = box(0.75f, 0.75f, 0.06f, 0.05f, 0.04f, 0.03f, 64.0f);
    place(gWindow, -5.2f, 1.5f, -2.36f, false);
    GN3d::cMODEL *door = box(0.8f, 1.7f, 0.06f, 0.10f, 0.07f, 0.05f, 8.0f);
    place(door, -6.9f, 0.85f, -2.36f, false);
    // 松林
    const float treePos[][2] = {{-14, 6}, {-18, -8}, {-10, 14}, {4, -16}, {16, -10},
                                {20, 4}, {14, 16}, {-2, 20}, {-22, 2}, {8, 22},
                                {-16, -18}, {24, -14}, {-26, 12}, {28, 10}};
    for (int i = 0; i < 14; ++i) {
        float x = treePos[i][0], z = treePos[i][1], y = terrainH(x, z);
        float sc = 0.8f + hash2(x, z) * 0.6f;
        GN3d::cMODEL *trunk = makeCyl(0.14f * sc, 0.2f * sc, 1.4f * sc, 8, 0.16f, 0.11f, 0.07f);
        place(trunk, x, y, z);
        for (int k = 0; k < 3; ++k) {
            float r = (1.7f - k * 0.45f) * sc, h = 2.0f * sc;
            GN3d::cMODEL *cone = makeCyl(0.0f, r, h, 10, 0.05f, 0.11f + k * 0.01f, 0.05f);
            place(cone, x, y + (1.1f + k * 1.25f) * sc, z);
        }
    }
    // 岩石
    for (int i = 0; i < 7; ++i) {
        float a = i * 0.9f + 0.4f, r = 9.0f + hash2(i, 3.0f) * 12.0f;
        float x = std::cos(a) * r, z = std::sin(a) * r;
        GN3d::cMODEL *rock = GN3d::CreateSphereModel(0.5f + hash2(i, 7.0f) * 0.6f, 10,
                                                     0.22f, 0.22f, 0.23f);
        rock->SetScale(1.0f, 0.6f, 1.2f);
        place(rock, x, terrainH(x, z) + 0.1f, z);
    }
    // 篝火：石圈 + 柴 + 发光火焰
    for (int i = 0; i < 8; ++i) {
        float a = i * 0.785f;
        GN3d::cMODEL *st = GN3d::CreateSphereModel(0.16f, 8, 0.25f, 0.24f, 0.24f);
        place(st, 2.0f + std::cos(a) * 0.6f, 0.08f, 2.0f + std::sin(a) * 0.6f, false);
    }
    for (int i = 0; i < 3; ++i) {
        GN3d::cMODEL *log = makeCyl(0.07f, 0.07f, 0.7f, 6, 0.14f, 0.09f, 0.05f);
        GNg::sVEC3 tilt{std::cos(i * 1.05f), 0.35f, std::sin(i * 1.05f)};
        GNg::QuatFromAxisAngle(&q, &tilt, 1.35f);
        log->SetRotation(q);
        place(log, 2.0f, 0.12f, 2.0f, false);
    }
    gFlame = GN3d::CreateSphereModel(0.2f, 12, 0.0f, 0.0f, 0.0f);
    gFlame->SetScale(1.0f, 1.5f, 1.0f);
    place(gFlame, 2.0f, 0.35f, 2.0f, false);
}

void initLights() {
    gLight = new GN3d::cLIGHT();
    gSunSlot = gLight->AddDirectional(GNg::sVEC3{0, -1, 0}, GNg::sVEC3{1, 1, 1}, 2.5f, true);
    gMoonSlot = gLight->AddDirectional(GNg::sVEC3{0, -1, 0}, GNg::sVEC3{0.62f, 0.72f, 1.0f}, 0.0f, false);
    gFireSlot = gLight->AddPoint(GNg::sVEC3{2.0f, 0.7f, 2.0f}, 18.0f,
                                 GNg::sVEC3{1.0f, 0.55f, 0.2f}, 0.05f, false, 0.2f);
    gLight->SetAmbient(GNg::sVEC3{0.25f, 0.28f, 0.35f}, 1.0f);
}

// ── 降水发射器（相机跟随体积 + 循环回收；段切换时按当前色调重建 + 预热）──
void createEmitters(const GNg::sVEC3 &camPos, const GNg::sVEC3 &tint) {
    GNg::sVEC3 origin{camPos.x, camPos.y + 12.0f, camPos.z};
    GN3d::sPARTICLE_EMITTER_DESC rain;
    rain.aOrigin = origin;
    rain.aDirection = {0, -1, 0};
    rain.aSpread = 0.06f;
    rain.aSpeedMin = 25.0f; rain.aSpeedMax = 35.0f;
    rain.aRate = 0.0f;
    rain.aMaxParticles = 7000;
    rain.aLifeMin = 1.1f; rain.aLifeMax = 1.5f;
    rain.aGravity = {0, -9.81f, 0};
    rain.aDrag = 0.0f;
    rain.aColorStart = {0.55f * tint.x, 0.6f * tint.y, 0.68f * tint.z, 0.32f};
    rain.aColorEnd = {0.55f * tint.x, 0.6f * tint.y, 0.68f * tint.z, 0.18f};
    rain.aBoxHalfExtent = {32, 16, 32};
    rain.aSizeMin = 0.02f; rain.aSizeMax = 0.05f;
    rain.aWindResponse = 0.6f;
    rain.aShape = GN3d::ParticleShape::BOX;
    rain.aSpreadSpawnPhase = true;
    gRain.create(rain);
    gRain.setRecycleBox(origin, {32, 16, 32});

    GN3d::sPARTICLE_EMITTER_DESC snow = rain;
    snow.aSpread = 0.25f;
    snow.aSpeedMin = 1.5f; snow.aSpeedMax = 3.0f;
    snow.aMaxParticles = 4500;
    snow.aLifeMin = 9.0f; snow.aLifeMax = 13.0f;
    snow.aGravity = {0, -1.5f, 0};
    snow.aDrag = 0.6f;
    snow.aColorStart = {0.97f * tint.x, 0.98f * tint.y, 1.0f * tint.z, 0.9f};
    snow.aColorEnd = {0.97f * tint.x, 0.98f * tint.y, 1.0f * tint.z, 0.5f};
    snow.aBoxHalfExtent = {36, 18, 36};
    snow.aSizeMin = 0.03f; snow.aSizeMax = 0.08f;
    snow.aWindResponse = 0.4f;
    gSnow.create(snow);
    gSnow.setRecycleBox(origin, {36, 18, 36});
    for (int i = 0; i < 40; ++i) { gRain.update(0.05f); gSnow.update(0.05f); } // 预热到稳态
}

// ── 云块（世界固定 12 块；夜间由环境快照喂月光环境色）──
void drawClouds(const GNg::sMAT44 &vp, const GNg::sVEC3 &camPos,
                const GN3d::sCELESTIAL_STATE &cel, const GN3d::sSKY_ENVIRONMENT &env,
                float coverage) {
    static GNg::sCLOUD_CUBE_INSTANCE inst[32];
    static bool init = false;
    if (!init) {
        for (int i = 0; i < 12; ++i) {
            float a = i * 0.52f + 0.3f, r = 180.0f + (i * 37) % 160;
            inst[i].aCenter[0] = std::cos(a) * r;
            inst[i].aCenter[1] = 235.0f + (i % 3) * 15.0f;
            inst[i].aCenter[2] = std::sin(a) * r;
            inst[i].aHalfSize = 45.0f + (i * 13) % 35;
        }
        init = true;
    }
    for (int i = 0; i < 12; ++i)
        inst[i].aAlpha = (0.25f + 0.65f * coverage) * (1.0f - 0.35f * env.nightVis);
    // 阴天云盖：coverage 高时铺一片 4×5 网格云块（正半边长）。
    // 密度只依赖世界坐标 ⇒ 邻盒噪声连续、叠成整片云层；不用负半边长 deck 大盒
    // （软渲染下公里级大盒不 rasterize，2026-11-29 实测）。
    // "像层不像板"：盒心高度交错 + 灰 tint + 随 coverage 平滑淡入（避免阈值处突然弹出白片）。
    // 已知边界：lavapipe 下云块可见性对距离/尺寸敏感（>~400m 或过近都可能不画），
    // 故网格跟随相机、尺寸取实测可见组合；真 GPU 上应改世界固定 + 更大覆盖。
    uint32_t cloudCount = 12;
    if (coverage > 0.45f) {
        const float fade = coverage * 0.8f *
                           std::min(1.0f, std::max(0.0f, (coverage - 0.45f) / 0.35f));
        for (int gz = 0; gz < 5; ++gz)
            for (int gx = 0; gx < 4; ++gx) {
                GNg::sCLOUD_CUBE_INSTANCE &d = inst[cloudCount++];
                d.aCenter[0] = camPos.x + (gx - 1.5f) * 240.0f;
                d.aCenter[1] = 260.0f + ((gx * 7 + gz * 13) % 3) * 25.0f;
                d.aCenter[2] = camPos.z + (gz - 2.0f) * 240.0f;
                d.aHalfSize = 150.0f;
                d.aTint[0] = d.aTint[1] = d.aTint[2] = 0.70f;
                d.aAlpha = fade;
            }
    }
    GNg::sCLOUD_CUBE_PARAMS p;
    p.aViewProj = vp;
    p.aCameraPos = camPos;
    p.aSunDir = cel.sunDir;
    p.aSunIntensity = env.sunLightIntensity / 12.0f;
    p.aAmbient = {env.ambientColor.x * 2.5f + 0.62f * env.moonLightIntensity * 0.12f,
                  env.ambientColor.y * 2.5f + 0.72f * env.moonLightIntensity * 0.12f,
                  env.ambientColor.z * 2.5f + 1.0f * env.moonLightIntensity * 0.12f};
    p.aFogColor = env.fogColor;
    // 云在雾层之上：云的距离雾密度取地面的 15%，否则 400m+ 的云盖 τ>1 被染成天空雾色、
    // 整片"消失"或成白板（2026-11-29 实测）。
    p.aFogDensity = 0.0005f + gWeather.state().fog * 0.006f;
    p.aOvercast = coverage * 0.7f;
    p.aInstances = inst;
    p.aCount = cloudCount;
    GNg::GN_VkDrawCloudCubes(p);
}

void appendAlive(const GN3d::cPARTICLE_SYSTEM &sys, std::vector<GN3d::sPARTICLE> &out) {
    out.clear();
    const GN3d::sPARTICLE *p = sys.particles();
    for (uint32_t i = 0; i < sys.capacity(); ++i)
        if (sys.alive(i)) out.push_back(p[i]);
}

void submitPrecip(const GNg::sMAT44 &vp, const GNg::sVEC3 &right, const GNg::sVEC3 &up,
                  const std::vector<GN3d::sPARTICLE> &parts, float streak) {
    if (parts.empty()) return;
    GNg::sPRECIP_DRAW_PARAMS p;
    p.aViewProj = vp;
    p.aCameraRight = right;
    p.aCameraUp = up;
    p.aParticles = parts.data();
    p.aCount = (uint32_t)parts.size();
    p.aStreakScale = streak;
    p.aAlphaScale = 1.0f;
    GNg::GN_VkDrawPrecipitation(p);
}

// ── 每帧环境接线：时钟 → 天气 → 快照 → 天空/大气/雾/夜空/光照/曝光 ──
void applySky(double jd, float lat, const GNg::sVEC3 &camPos, float camH) {
    GN3d::sSKY_CLOCK_INPUT cin;
    cin.julianDay = jd;
    cin.latitudeDeg = lat;
    const GN3d::sCELESTIAL_STATE cel = GN3d::computeCelestialState(cin);
    const GN3d::WeatherState &w = gWeather.state();

    GN3d::sATMOSPHERE_PARAMS base = GN3d::makeDefaultAtmosphereParams();
    GN3d::sATMOSPHERE_WEATHER_INPUT win{w.cloudCoverage, w.fog, w.sunIntensity};
    const GN3d::sATMOSPHERE_PARAMS atmo = GN3d::mapWeatherToAtmosphere(base, win);
    // CPU 透射率 LUT 缓存（雾色物理积分用；参数变化才重建）
    if (!gLutValid || std::memcmp(&atmo, &gLutParams, sizeof(atmo)) != 0) {
        gLut.resize(256 * 64 * 4);
        GN3d::computeTransmittanceLut(atmo, 256, 64, gLut.data());
        gLutParams = atmo;
        gLutValid = true;
    }
    GN3d::sSKY_ENV_INPUT ein;
    ein.celestial = cel;
    ein.weather = w;
    ein.atmosphere = atmo;
    ein.transmittanceLut = gLut.data();
    ein.lutWidth = 256; ein.lutHeight = 64;
    ein.cameraHeight = camH;
    const GN3d::sSKY_ENVIRONMENT env = GN3d::deriveSkyEnvironment(ein);
    gEnv = env;

    // 天空主参数（地平线/天顶色随昼夜，保证地平线以下回落与雾同源）
    GNg::VkSkyParams sky;
    sky.sunDirection[0] = cel.sunDir.x; sky.sunDirection[1] = cel.sunDir.y; sky.sunDirection[2] = cel.sunDir.z;
    sky.sunIntensity = env.sunLightIntensity / 12.0f;
    const GN3d::WeatherOutput wout = gWeather.output();
    const float nv = env.nightVis;
    sky.horizonColor[0] = env.fogColor.x / 1.8f;
    sky.horizonColor[1] = env.fogColor.y / 1.8f;
    sky.horizonColor[2] = env.fogColor.z / 1.8f;
    sky.zenithColor[0] = wout.sky.zenithColor.x * (1 - nv) + 0.0002f * nv;
    sky.zenithColor[1] = wout.sky.zenithColor.y * (1 - nv) + 0.0003f * nv;
    sky.zenithColor[2] = wout.sky.zenithColor.z * (1 - nv) + 0.0008f * nv;
    sky.cloudCoverage = w.cloudCoverage;
    sky.cloudSharpness = w.cloudSharpness;
    sky.timeSeconds = gTime;
    sky.windX = w.windX; sky.windZ = w.windZ;
    sky.atmosphereMix = 1.0f;
    sky.atmosphereIntensity = 1.8f;
    GNg::GN_VkSetSky(sky);
    const float sunDir[3] = {cel.sunDir.x, cel.sunDir.y, cel.sunDir.z};
    GNg::GN_VkSetAtmosphere(atmo, sunDir);

    // 雾（空气透视开）
    GNg::sFOG_UBO fog;
    std::memset(&fog, 0, sizeof(fog));
    fog.aColor[0] = env.fogColor.x; fog.aColor[1] = env.fogColor.y; fog.aColor[2] = env.fogColor.z;
    fog.aColor[3] = 1.0f;
    fog.aParams[0] = 0.0005f + w.fog * 0.006f;
    fog.aParams[1] = 0.15f;
    fog.aParams[3] = 0.9f;
    fog.aAtmosphere[0] = cel.sunDir.x; fog.aAtmosphere[1] = cel.sunDir.y; fog.aAtmosphere[2] = cel.sunDir.z;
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
    ns.aNight[3] = gTime;
    ns.aMoon[0] = cel.moonDir.x; ns.aMoon[1] = cel.moonDir.y; ns.aMoon[2] = cel.moonDir.z;
    ns.aMoon[3] = 0.008f;
    ns.aMoon2[0] = cel.moonIlluminated;
    ns.aMoon2[1] = 0.6f;
    ns.aMoon2[2] = 0.0045f;
    const float moonUp = std::max(0.0f, std::min(1.0f, (cel.moonAltitude / 0.0174533f + 2.0f) / 10.0f));
    ns.aMoon2[3] = cel.moonIlluminated * moonUp * 0.6f;
    ns.aAurora[0] = env.aurora;
    ns.aAurora[1] = gTime;
    ns.aSun[0] = cel.sunDir.x; ns.aSun[1] = cel.sunDir.y; ns.aSun[2] = cel.sunDir.z;
    ns.aCamera[0] = camPos.x; ns.aCamera[1] = camPos.y; ns.aCamera[2] = camPos.z;
    ns.aCamera[3] = camH / (atmo.atmosphereRadius - atmo.groundRadius);
    ns.aFlags[0] = wout.sky.cloudCoverage * 0.7f + std::max(w.rain, w.snow) * 0.6f;
    ns.aFlags[1] = 1.0f;
    ns.aFlags[2] = atmo.groundRadius;
    GNg::GN_VkSetNightSky(ns);

    // 光照 + 曝光
    gLight->SetDirection(gSunSlot, {-cel.sunDir.x, -cel.sunDir.y, -cel.sunDir.z});
    gLight->SetColor(gSunSlot, env.sunLightColor);
    gLight->SetIntensity(gSunSlot, env.sunLightIntensity);
    gLight->SetDirection(gMoonSlot, {-cel.moonDir.x, -cel.moonDir.y, -cel.moonDir.z});
    gLight->SetIntensity(gMoonSlot, env.moonLightIntensity);
    gLight->SetAmbient(env.ambientColor, 1.0f);
    // 曝光 = min(开环 ramp, 闭环实测)。闭环用烘焙 SH9 L0 减去夜底偏移（月晕/气辉解析底
    // ≈0.02）反解 EV：暮光时 SH9 陈旧/偏亮会把开环 ramp 的 ×128 拉回实测水平，消除地面
    // 过曝纯白。但闭环会把**深夜**曝光也压低（夜 SH9 L0 偏亮于 0.02 底），连带压暗极光/星空
    // （0dd16e1 回归：极光 G213→G76）。故闭环仅在地面过曝风险时段（昼/暮光，nightVis 低）
    // 生效，深夜（nightVis→1）淡出回开环夜曝光，保住极光帘幕亮度。
    float ev = env.exposureEV;
    const float envLuma = GNg::GN_VkEnvironmentLuma();
    if (envLuma > 1.0e-5f) {
        const float closed = std::log2(0.18f / fmaxf(envLuma - 0.02f, 1.0e-5f));
        const float capped = std::min(ev, std::min(7.0f, std::max(0.0f, closed)));
        const float t = fminf(1.0f, fmaxf(0.0f, (nv - 0.5f) / 0.4f));
        const float nightFade = t * t * (3.0f - 2.0f * t); // 深夜淡出闭环
        ev = capped + (ev - capped) * nightFade;
    }
    GNg::GN_VkSetExposure(ev);
    GNg::GN_VkSetBloom(0.10f, 2.0f, 0.5f);

    // 篝火闪烁 + 窗光（夜）——强度按夜曝光口径标定（EV+7 放大 128×）
    float fl = 0.8f + 0.2f * std::sin(gTime * 13.0f) + 0.1f * std::sin(gTime * 31.0f);
    gLight->SetIntensity(gFireSlot, 0.05f * fl);
    setDiffuse(gFlame, 0.08f * fl, 0.035f * fl, 0.008f * fl);
    setDiffuse(gWindow, 0.004f + 0.02f * nv, 0.003f + 0.012f * nv, 0.002f + 0.004f * nv);
}

int segOfFrame(int f) {
    if (gOnlySeg >= 0) return gOnlySeg;
    if (f < gSegs[0].frames) return 0;
    if (f < gSegs[0].frames + gSegs[1].frames) return 1;
    return 2;
}

int presetOfFrame(int seg, uint32_t local) {
    if (seg == 0) return (int)GN3d::WeatherPreset::CLEAR;
    if (seg == 2) return (int)GN3d::WeatherPreset::AURORA_NIGHT;
    if (local < 90) return (int)GN3d::WeatherPreset::RAIN;
    if (local < 180) return (int)GN3d::WeatherPreset::SNOW;
    return (int)GN3d::WeatherPreset::FOG;
}

bool writePng(const char *path, const unsigned char *rgba, int width, int height) {
    FILE *file = std::fopen(path, "wb");
    if (!file) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png_create_info_struct(png);
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info); std::fclose(file); return false;
    }
    png_init_io(png, file);
    png_set_IHDR(png, info, (png_uint_32)width, (png_uint_32)height, 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, 3);
    png_write_info(png, info);
    std::vector<png_byte> row((size_t)width * 3u);
    for (int y = 0; y < height; ++y) {
        const unsigned char *src = rgba + (size_t)y * (size_t)width * 4u;
        for (int x = 0; x < width; ++x) {
            row[(size_t)x * 3u + 0u] = src[(size_t)x * 4u + 0u];
            row[(size_t)x * 3u + 1u] = src[(size_t)x * 4u + 1u];
            row[(size_t)x * 3u + 2u] = src[(size_t)x * 4u + 2u];
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(file);
    return true;
}

} // namespace

extern "C" {

GN_CALL void AppInit() {
    gCamera.Init();
    buildScene();
    initLights();
    // 启用 split-sum IBL（SH9 + 预滤波 cubemap）：GI=0 的旧分支会采样启动时的
    // 静态白天 cubemap，夜晚会把地面照白（2026-11-29 标定教训）。重烘后才与天空同源。
    GNg::GN_VkSetGIIntensity(1.0f, 1.0f);
    GT_pFuncPreFrame = preFrame; // IBL 重烘挂 pass 前安全窗口
    gWeather.reset(GN3d::WeatherPreset::CLEAR);
    createEmitters({0, 5, 30}, {1, 1, 1});
    std::fprintf(stderr, "[skyShowcase] %zu 模型 / %zu 投影体\n", gModels.size(), gCasters.size());
}

GN_CALL void AppUnInit() {
    for (size_t i = 0; i < gModels.size(); ++i) delete gModels[i];
    gModels.clear(); gCasters.clear();
    delete gLight; gLight = nullptr;
}

GN_CALL void AppRun(unsigned int nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(unsigned int nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(unsigned int nTime) {
    (void)nTime;
    if (!gLight) return;
    const int seg = segOfFrame(gFrameIndex);
    const SegDef &sd = gSegs[seg];
    const uint32_t local = gFrameInSeg;
    const double jd = sd.jd0 + sd.jdPerFrame * local;

    // 段/预设切换：天气过渡 + 发射器重建（IBL 重烘在 applySky 之后，保证烘到当帧天空）
    const int preset = presetOfFrame(seg, local);
    bool rebakeNow = false;
    if (seg != gLastSeg || preset != gLastPreset) {
        gWeather.setPreset((GN3d::WeatherPreset)preset, 1.5f);
        gLastSeg = seg;
        gLastPreset = preset;
        rebakeNow = true;
    }
    gWeather.update(1.0f / 30.0f);

    // 相机：绕营地缓移，略仰视看天
    const float aspect = (float)gWidth / (float)gHeight;
    float yaw = sd.yaw0 + local * 0.0006f;
    gCamera.SetOrbit(GNg::sVEC3{0, 9, 0}, 30.0f, yaw, -0.12f);
    gCamera.SetFov(62.0f);
    gCamera.SetNF(0.1f, 3000.0f);
    GNg::sMAT44 view, proj, vp;
    if (!gCamera.BuildViewProj(aspect, &view, &proj, &vp)) return;
    const GNg::sVEC3 eye = gCamera.GetCoordV();
    const GNg::sVEC3 right{view.m[0], view.m[4], view.m[8]};
    const GNg::sVEC3 up{view.m[1], view.m[5], view.m[9]};

    applySky(jd, sd.lat, eye, eye.y);

    // 太阳 CSM（日落后跳过）
    GN3d::sSKY_CLOCK_INPUT cin;
    cin.julianDay = jd; cin.latitudeDeg = sd.lat;
    const GN3d::sCELESTIAL_STATE cel = GN3d::computeCelestialState(cin);
    if (cel.sunAltitude > -0.03f && gCasterBox.IsValid()) {
        GN3d::sSHADOW_FIT_DESC desc;
        desc.aCameraView = view;
        desc.aCameraPos = eye;
        desc.aFovYRad = gCamera.aFovY * GN3d::CAMERA_DEG_TO_RAD;
        desc.aAspect = aspect;
        desc.aLightDirection = {-cel.sunDir.x, -cel.sunDir.y, -cel.sunDir.z};
        desc.aCasterBox = gCasterBox;
        desc.aCatchMargin = 6.0f;
        desc.aClampToGround = true;
        desc.aCascadeCount = 3;
        desc.aShadowMapSize = 1024;
        desc.aSplitLambda = 0.5f;
        desc.aTexelSnapping = true;
        desc.aEngineCascadeLayers = GNg::GN_VkShadowCascadeCount();
        GN3d::fitShadowState(desc, gLight, &gShadow);
    } else {
        gShadow.Clear();
    }

    // 降水：相机跟随 + 风 + 速率
    const GN3d::WeatherOutput wout = gWeather.output();
    GNg::sVEC3 origin{eye.x, eye.y + 12.0f, eye.z};
    gRain.setOrigin(origin);
    gRain.setRecycleBox(origin, {32, 16, 32});
    gRain.setRate(wout.precipitation.rainRate);
    gRain.setWind(wout.precipitation.wind, 0.6f);
    gSnow.setOrigin(origin);
    gSnow.setRecycleBox(origin, {36, 18, 36});
    gSnow.setRate(wout.precipitation.snowRate);
    gSnow.setWind(wout.precipitation.wind, 0.4f);
    gRain.update(1.0f / 30.0f);
    gSnow.update(1.0f / 30.0f);

    // IBL 重烘挂起到 AppRun（无 render pass 活跃时才允许重烘；用上一帧天空参数）
    if (rebakeNow || local % 10 == 0) gPendingRebake = true; // 闭环曝光需密重烘跟踪暮光

    GNg::cRENDER_FRAME frame;
    if (gShadow.aValid)
        frame.ShadowPass(gCasters.data(), (uint32_t)gCasters.size(), gShadow.aLightViewProj, gShadow.aCount);
    GNg::sRENDER_FRAME_DESC desc;
    desc.aViewProj = &vp;
    desc.aCameraPos = &eye;
    desc.aLightUBO = gLight->GetUBO();
    desc.aLightUBOSize = sizeof(GN3d::sLIGHT_UBO);
    desc.aDrawSkybox = true;
    if (!frame.Begin(desc)) return;
    for (size_t i = 0; i < gModels.size(); ++i) gModels[i]->DrawPBRSorted(eye);
    drawClouds(vp, eye, cel, gEnv, gWeather.state().cloudCoverage);
    appendAlive(gRain, gRainDraw);
    appendAlive(gSnow, gSnowDraw);
    submitPrecip(vp, right, up, gRainDraw, 20.0f);
    submitPrecip(vp, right, up, gSnowDraw, 1.0f);
    frame.End();

    gTime += 1.0f / 30.0f;
    ++gFrameInSeg;
    ++gFrameIndex;
    if (gOnlySeg < 0 && gFrameInSeg >= (uint32_t)sd.frames) gFrameInSeg = 0;
}

} // extern "C"

namespace {
// PreFrame（pass 前 GPU 安全窗口）：执行挂起的 IBL 重烘，用上一帧天空参数。
void preFrame(unsigned int nTime) {
    (void)nTime;
    if (gPendingRebake) {
        GNg::GN_VkRebakeEnvironment();
        gPendingRebake = false;
    }
}
void onFrame(int index) {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) return;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/frame_%05d.png", gOutDir, index);
    writePng(path, rgba, w, h);
    GN_GrabFrameFree(rgba);
    if (index % 30 == 0) std::fprintf(stderr, "[skyShowcase] 帧 %d/%d\n", index, gFrames);
}
} // namespace

int main(int argc, char **argv) {
    gSegs[0].jd0 = GN3d::julianDayFromUtc(2026, 1, 3, 5, 0, 0.0);
    gSegs[1].jd0 = GN3d::julianDayFromUtc(2026, 1, 3, 10, 0, 0.0);
    gSegs[2].jd0 = GN3d::julianDayFromUtc(2026, 1, 3, 21, 0, 0.0);
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) gOutDir = argv[++i];
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) gFrames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--size") == 0 && i + 2 < argc) { gWidth = std::atoi(argv[++i]); gHeight = std::atoi(argv[++i]); }
        else if (std::strcmp(argv[i], "--seg") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            if (!std::strcmp(s, "cycle")) gOnlySeg = 0;
            else if (!std::strcmp(s, "weather")) gOnlySeg = 1;
            else if (!std::strcmp(s, "aurora")) gOnlySeg = 2;
        }
    }
    // 单段模式：帧数取该段长度（除非显式 --frames）
    if (gOnlySeg >= 0 && gFrames == 810) gFrames = gSegs[gOnlySeg].frames;
    if (gFrames < 1) gFrames = 1;
    char cmd[512];
    std::snprintf(cmd, sizeof(cmd), "mkdir -p '%s' && rm -f '%s'/*.png", gOutDir, gOutDir);
    if (std::system(cmd) != 0) std::fprintf(stderr, "[skyShowcase] 清理目录失败\n");
    std::fprintf(stderr, "[skyShowcase] %dx%d，%d 帧，seg=%d → %s\n", gWidth, gHeight, gFrames, gOnlySeg, gOutDir);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    if (!GN_StartRunHeadless((short)gWidth, (short)gHeight, gFrames, onFrame)) {
        std::fprintf(stderr, "[skyShowcase] 初始化失败\n");
        return 2;
    }
    std::printf("[skyShowcase] 完成：%d 帧\n", gFrames);
    return 0;
}
