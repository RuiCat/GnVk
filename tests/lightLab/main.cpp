// tests/lightLab/main.cpp — 光源效果实验室：白炽灯 / 灯管 / 霓虹灯
//
// 三个工位并排，依次点亮，展示不同光源的真实特性：
//   * 白炽灯（incandescent）：钨丝暖光，慢热渐亮（色温由暗红→暖橙），柔和辉光。
//   * 灯管（tube）：荧光冷白线性光，启动 characteristic 闪烁（blink-blink→稳定）。
//   * 霓虹灯（neon）：饱和彩色发光管（粉/青/绿），强 bloom 辉光 + 彩色光投射 + 微颤。
//
// --mode {incandescent,tube,neon,showcase}（默认 showcase 轮播）。
// 输出：逐帧 PNG → make lightLabVideo / lightLabNeon 等调 ffmpeg 编码 mp4。
#include <GN.h>
#include "GN_3Dmath.h"
#include "GN_3Dmodel.h"
#include "GN_3Dlight.h"

#include <png.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int gWidth = 1280, gHeight = 720, gFrames = 360;
const char *gOutDir = ".local/video/lightLab-frames";
bool gVerbose = false;
float gTime = 0.0f;

enum eMode { INCANDESCENT = 0, TUBE = 1, NEON = 2, SHOWCASE = 3 };
eMode gMode = SHOWCASE;

GN3d::cLIGHT *gLight = nullptr;
GN3d::cCAMERA gCamera;
std::vector<GN3d::cMODEL *> gModels;
std::vector<GN3d::cMODEL *> gCasters;

// 各工位发光体（逐帧改 aDiffuse 做发光动画）
GN3d::cMODEL *gFilament = nullptr;     // 白炽灯钨丝
GN3d::cMODEL *gTubeGlow = nullptr;     // 灯管发光体
std::vector<GN3d::cMODEL *> gNeon;     // 霓虹管
int gIncSlot = -1, gTubeSlot = -1;
int gNeonSlot[3] = {-1, -1, -1};

const float kIncFull = 4.5f, kTubeFull = 4.0f, kNeonFull = 3.2f;
const GNg::sVEC3 kWarm{1.0f, 0.58f, 0.24f};
const GNg::sVEC3 kCool{0.82f, 0.92f, 1.0f};
const GNg::sVEC3 kNeonCol[3] = {{1.0f, 0.18f, 0.55f}, {0.15f, 0.95f, 1.0f}, {0.30f, 1.0f, 0.35f}};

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

GN3d::cMODEL *makeCyl(float rTop, float rBot, float h, int slices, float r, float g, float b,
                      bool capTop, bool capBot) {
    GN3d::cMODEL *m = new GN3d::cMODEL();
    std::memcpy(m->aName, "Cyl", sizeof("Cyl"));
    m->aMeshCount = 1;
    m->aMeshes = new GN3d::sMESH[1];
    GN3d::sMESH &mesh = m->aMeshes[0];
    mesh.aDiffuse[0] = r; mesh.aDiffuse[1] = g; mesh.aDiffuse[2] = b;
    mesh.aShininess = 24.0f;
    const float PI = 3.14159265358979f;
    int sideV = 2 * (slices + 1), sideI = slices * 6;
    int capV = (capTop ? slices + 2 : 0) + (capBot ? slices + 2 : 0);
    int capI = (capTop ? slices * 3 : 0) + (capBot ? slices * 3 : 0);
    int vc = sideV + capV, ic = sideI + capI;
    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];
    float ny = rBot - rTop, nl = std::sqrt(h * h + ny * ny);
    if (nl < 1e-5f) nl = 1e-5f;
    int vi = 0;
    auto put = [&](float x, float y, float z, float nx, float nyy, float nz) {
        int o = vi * 11;
        v[o] = x; v[o + 1] = y; v[o + 2] = z;
        v[o + 3] = nx; v[o + 4] = nyy; v[o + 5] = nz;
        v[o + 6] = 1; v[o + 7] = 1; v[o + 8] = 1; v[o + 9] = 0; v[o + 10] = 0;
        return vi++;
    };
    for (int ring = 0; ring < 2; ++ring) {
        float y = ring == 0 ? 0.0f : h, rad = ring == 0 ? rBot : rTop;
        for (int j = 0; j <= slices; ++j) {
            float th = 2.0f * PI * (float)j / slices, c = std::cos(th), s = std::sin(th);
            put(c * rad, y, s * rad, c * h / nl, ny / nl, s * h / nl);
        }
    }
    int ii = 0;
    for (int j = 0; j < slices; ++j) {
        int b0 = j, b1 = j + 1, t0 = slices + 1 + j, t1 = slices + 2 + j;
        idx[ii++] = b0; idx[ii++] = t0; idx[ii++] = b1;
        idx[ii++] = b1; idx[ii++] = t0; idx[ii++] = t1;
    }
    if (capTop) {
        int ctr = put(0, h, 0, 0, 1, 0), first = vi;
        for (int j = 0; j <= slices; ++j) { float th = 2 * PI * j / slices; put(std::cos(th) * rTop, h, std::sin(th) * rTop, 0, 1, 0); }
        for (int j = 0; j < slices; ++j) { idx[ii++] = ctr; idx[ii++] = first + j; idx[ii++] = first + j + 1; }
    }
    if (capBot) {
        int ctr = put(0, 0, 0, 0, -1, 0), first = vi;
        for (int j = 0; j <= slices; ++j) { float th = 2 * PI * j / slices; put(std::cos(th) * rBot, 0, std::sin(th) * rBot, 0, -1, 0); }
        for (int j = 0; j < slices; ++j) { idx[ii++] = ctr; idx[ii++] = first + j + 1; idx[ii++] = first + j; }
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
    if (caster) gCasters.push_back(m);
}

void setDiffuse(GN3d::cMODEL *m, float r, float g, float b) {
    m->aMeshes[0].aDiffuse[0] = r; m->aMeshes[0].aDiffuse[1] = g; m->aMeshes[0].aDiffuse[2] = b;
}

// 工位中心 X：白炽 -3.2 / 灯管 0 / 霓虹 +3.2
const float kStationX[3] = {-3.2f, 0.0f, 3.2f};

void buildRoom() {
    GN3d::cMODEL *floor = box(20.0f, 0.1f, 12.0f, 0.06f, 0.06f, 0.075f, 64.0f); // 光泽地面（霓虹反射）
    place(floor, 0.0f, -0.05f, 0.0f, false);
    GN3d::cMODEL *wall = box(20.0f, 6.0f, 0.1f, 0.09f, 0.09f, 0.11f, 8.0f);
    place(wall, 0.0f, 3.0f, -2.0f, false);
    // 长 bench
    GN3d::cMODEL *bench = box(11.0f, 0.08f, 1.2f, 0.16f, 0.13f, 0.11f, 20.0f);
    place(bench, 0.0f, 0.72f, 0.0f);
}

void buildIncandescent() {
    const float x = kStationX[0];
    // 吊线 + 灯座 + 玻璃泡 + 钨丝
    GN3d::cMODEL *cord = makeCyl(0.012f, 0.012f, 1.0f, 8, 0.05f, 0.05f, 0.05f, false, false);
    place(cord, x, 2.0f, 0.0f, false);
    GN3d::cMODEL *socket = makeCyl(0.05f, 0.04f, 0.10f, 16, 0.12f, 0.10f, 0.08f, true, true);
    place(socket, x, 1.90f, 0.0f);
    // 灯泡发光体（不投影：点光在其内部，若投影会自遮挡全黑）
    gFilament = GN3d::CreateSphereModel(0.14f, 20, 0.0f, 0.0f, 0.0f);
    gFilament->aMeshes[0].aShininess = 128.0f;
    place(gFilament, x, 1.72f, 0.0f, false);
    // 台面小物件（被暖光照亮）
    GN3d::cMODEL *obj = GN3d::CreateSphereModel(0.12f, 18, 0.55f, 0.40f, 0.30f);
    place(obj, x + 0.3f, 0.88f, 0.2f);
}

void buildTube() {
    const float x = kStationX[1];
    // 吊线 ×2 + 灯管外壳 + 发光体 + 端盖
    for (int s = -1; s <= 1; s += 2) {
        GN3d::cMODEL *w = makeCyl(0.008f, 0.008f, 0.6f, 6, 0.05f, 0.05f, 0.05f, false, false);
        place(w, x + s * 0.6f, 2.3f, 0.0f, false);
    }
    GN3d::cMODEL *housing = box(1.5f, 0.06f, 0.10f, 0.20f, 0.20f, 0.22f, 40.0f);
    place(housing, x, 2.28f, 0.0f);
    gTubeGlow = makeCyl(0.045f, 0.045f, 1.4f, 20, 0.0f, 0.0f, 0.0f, true, true);
    // 横放：绕 Z 转 90°
    GNg::sQUAT q; GNg::sVEC3 az{0, 0, 1}; GNg::QuatFromAxisAngle(&q, &az, 1.5707963f);
    gTubeGlow->SetRotation(q);
    place(gTubeGlow, x - 0.7f, 2.22f, 0.0f);
    // 台面物体（被冷白光照亮）
    GN3d::cMODEL *obj = box(0.3f, 0.2f, 0.2f, 0.5f, 0.5f, 0.55f, 30.0f);
    place(obj, x, 0.86f, 0.1f);
}

void buildNeon() {
    const float x = kStationX[2];
    // 背板
    GN3d::cMODEL *board = box(1.8f, 1.4f, 0.05f, 0.04f, 0.04f, 0.05f, 8.0f);
    place(board, x, 1.7f, -1.9f, false);
    // 三根霓虹管（粉/青/绿），水平略错落
    const float ny[3] = {2.05f, 1.70f, 1.35f};
    const float nl[3] = {1.3f, 1.0f, 1.3f};
    for (int i = 0; i < 3; ++i) {
        GN3d::cMODEL *tube = makeCyl(0.035f, 0.035f, nl[i], 16, 0.0f, 0.0f, 0.0f, true, true);
        GNg::sQUAT q; GNg::sVEC3 az{0, 0, 1}; GNg::QuatFromAxisAngle(&q, &az, 1.5707963f);
        tube->SetRotation(q);
        place(tube, x - nl[i] * 0.5f, ny[i], -1.82f, false);
        gNeon.push_back(tube);
    }
}

void initLights() {
    gLight = new GN3d::cLIGHT();
    gLight->AddDirectional(GNg::sVEC3{0.2f, -0.9f, 0.3f}, GNg::sVEC3{0.3f, 0.34f, 0.45f}, 0.04f, false);
    // 白炽灯（暖点光 + cube shadow）
    gIncSlot = gLight->AddPoint(GNg::sVEC3{kStationX[0], 1.72f, 0.0f}, 7.0f, kWarm, 0.0f, true, 0.12f);
    // 灯管（冷白点光 + cube shadow）
    gTubeSlot = gLight->AddPoint(GNg::sVEC3{kStationX[1], 2.15f, 0.0f}, 8.0f, kCool, 0.0f, true, 0.20f);
    // 霓虹三色点光（不投影，辉光为主）
    const float ny[3] = {2.05f, 1.70f, 1.35f};
    for (int i = 0; i < 3; ++i)
        gNeonSlot[i] = gLight->AddPoint(GNg::sVEC3{kStationX[2], ny[i], -1.6f}, 5.0f, kNeonCol[i], 0.0f, false, 0.15f);
    gLight->SetAmbient(GNg::sVEC3{0.020f, 0.022f, 0.030f}, 1.0f);
    gLight->ClearCubeShadowRanges();
}

float smooth01(float f) { f = f < 0 ? 0 : (f > 1 ? 1 : f); return f * f * (3 - 2 * f); }

// 当前激活工位（showcase 按时间轮播）
int activeStation() {
    if (gMode != SHOWCASE) return (int)gMode;
    if (gTime < 4.0f) return 0;
    if (gTime < 8.0f) return 1;
    return 2;
}
float stationTime() {
    if (gMode != SHOWCASE) return gTime;
    return gTime - 4.0f * activeStation();
}

void animateLights() {
    int st = activeStation();
    float t = stationTime();
    // 全部先熄灭
    gLight->SetIntensity(gIncSlot, 0.0f);
    gLight->SetIntensity(gTubeSlot, 0.0f);
    for (int i = 0; i < 3; ++i) gLight->SetIntensity(gNeonSlot[i], 0.0f);
    setDiffuse(gFilament, 0, 0, 0);
    setDiffuse(gTubeGlow, 0, 0, 0);
    for (int i = 0; i < 3; ++i) setDiffuse(gNeon[i], 0, 0, 0);

    if (st == 0) {
        // 白炽灯慢热：色温 暗红→暖橙，强度 smoothstep
        float heat = smooth01(t / 2.0f);
        float inten = kIncFull * heat;
        gLight->SetIntensity(gIncSlot, inten);
        float cr = 1.0f, cg = 0.30f + 0.30f * heat, cb = 0.08f + 0.16f * heat;
        gLight->SetColor(gIncSlot, GNg::sVEC3{cr, cg, cb});
        setDiffuse(gFilament, 3.5f * heat, 2.0f * heat * (0.5f + 0.5f * heat), 0.7f * heat * heat);
        GNg::GN_VkSetBloom(0.45f, 0.85f, 0.4f);
        GNg::GN_VkSetExposure(0.35f);
    } else if (st == 1) {
        // 灯管启动闪烁：0-0.2 灭，0.2-1.3 多次 blink，>1.3 稳定
        float on;
        if (t < 0.2f) on = 0.0f;
        else if (t < 1.3f) {
            float f = t - 0.2f;
            on = (std::sin(f * 38.0f) > 0.2f || std::sin(f * 13.0f) > 0.6f) ? 0.85f : 0.05f;
        } else on = 1.0f + 0.015f * std::sin(t * 120.0f); // 稳定 + 微纹波
        float inten = kTubeFull * on;
        gLight->SetIntensity(gTubeSlot, inten);
        setDiffuse(gTubeGlow, 2.6f * on, 2.9f * on, 3.2f * on);
        GNg::GN_VkSetBloom(0.35f, 0.9f, 0.35f);
        GNg::GN_VkSetExposure(0.30f);
    } else {
        // 霓虹：快速点亮 + 微颤，三色饱和
        float buzz = 1.0f + 0.05f * std::sin(t * 90.0f) + 0.03f * std::sin(t * 233.0f);
        float start = smooth01(t / 0.4f);
        if (t < 0.4f && std::sin(t * 60.0f) < -0.3f) start *= 0.3f; // 点亮闪烁
        for (int i = 0; i < 3; ++i) {
            float inten = kNeonFull * start * buzz;
            gLight->SetIntensity(gNeonSlot[i], inten);
            setDiffuse(gNeon[i], kNeonCol[i].x * 4.0f * start, kNeonCol[i].y * 4.0f * start,
                       kNeonCol[i].z * 4.0f * start);
        }
        GNg::GN_VkSetBloom(0.85f, 0.55f, 0.5f);
        GNg::GN_VkSetExposure(0.10f);
    }
}

bool buildCamera(float aspect, GNg::sMAT44 &viewProj, GNg::sMAT44 &view, GNg::sVEC3 &eye) {
    int st = activeStation();
    float t = stationTime();
    float cx = kStationX[st];
    float az = 0.0f, el = 0.18f, dist = 3.0f, cy = 1.4f;
    if (st == 0) { cy = 1.5f; dist = 2.4f; az = 0.25f * std::sin(t * 0.4f); }
    else if (st == 1) { cy = 1.6f; dist = 3.0f; el = 0.10f; az = 0.2f * std::sin(t * 0.3f); }
    else { cy = 1.7f; dist = 3.2f; el = 0.05f; az = 0.3f * std::sin(t * 0.35f); }
    gCamera.SetOrbit(GNg::sVEC3{cx, cy, 0.0f}, dist, az, el);
    gCamera.SetFov(45.0f);
    gCamera.SetNF(0.05f, 60.0f);
    GNg::sMAT44 projection;
    if (!gCamera.BuildViewProj(aspect, &view, &projection, &viewProj)) return false;
    eye = gCamera.GetCoordV();
    return true;
}

} // namespace

extern "C" {

GN_CALL void AppInit() {
    gCamera.Init();
    buildRoom();
    buildIncandescent();
    buildTube();
    buildNeon();
    initLights();
    GNg::GN_VkSetEnvironmentLighting(GN3d::eENV_LIGHTING_INDOOR_UNIFORM, 0.03f);
    std::fprintf(stderr, "[lightLab] 模式 %d，%zu 模型，工位 X=%.1f/%.1f/%.1f\n", (int)gMode,
                 gModels.size(), kStationX[0], kStationX[1], kStationX[2]);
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
    animateLights();

    const float aspect = (float)gWidth / (float)gHeight;
    GNg::sMAT44 view, viewProj;
    GNg::sVEC3 eye;
    if (!buildCamera(aspect, viewProj, view, eye)) return;

    // cube shadow（白炽/灯管投影；霓虹不投影）
    const float cubeNear = 0.05f, cubeFar = 9.0f;
    gLight->AssignCubeShadowLayers(cubeNear, cubeFar, 2u);
    GNg::GN_VkResetCubeShadowLightCount();
    for (int i = 0; i < (int)GN_MAX_LIGHTS; ++i) {
        const int32_t layer = (int32_t)gLight->GetUBO()->cubeShadowRange[i][2];
        if (layer < 0) continue;
        const float *lp4 = gLight->GetUBO()->lights[i].position;
        GNg::sVEC3 lp{lp4[0], lp4[1], lp4[2]};
        if (!GNg::GN_VkCubeShadowBeginForLight((uint32_t)layer, lp, cubeNear, cubeFar)) continue;
        for (uint32_t face = 0; face < 6; ++face) {
            GNg::GN_VkCubeShadowFaceBegin(lp, face, cubeNear, cubeFar);
            for (size_t c = 0; c < gCasters.size(); ++c) gCasters[c]->DrawShadow();
            GNg::GN_VkCubeShadowFaceEnd();
        }
        GNg::GN_VkCubeShadowEnd();
    }

    GNg::cRENDER_FRAME frame;
    GNg::sRENDER_FRAME_DESC desc;
    desc.aViewProj = &viewProj;
    desc.aCameraPos = &eye;
    desc.aLightUBO = gLight->GetUBO();
    desc.aLightUBOSize = sizeof(GN3d::sLIGHT_UBO);
    desc.aDrawSkybox = false;
    if (!frame.Begin(desc)) return;
    for (size_t i = 0; i < gModels.size(); ++i) gModels[i]->DrawPBRSorted(eye);
    frame.End();

    gTime += 1.0f / 30.0f;
}

} // extern "C"

namespace {
void onFrame(int index) {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) return;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/frame_%05d.png", gOutDir, index);
    writePng(path, rgba, w, h);
    GN_GrabFrameFree(rgba);
    if (index % 30 == 0) std::fprintf(stderr, "[lightLab] 帧 %d/%d\n", index, gFrames);
}
} // namespace

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) gOutDir = argv[++i];
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) gFrames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--size") == 0 && i + 2 < argc) { gWidth = std::atoi(argv[++i]); gHeight = std::atoi(argv[++i]); }
        else if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (!std::strcmp(m, "incandescent")) gMode = INCANDESCENT;
            else if (!std::strcmp(m, "tube")) gMode = TUBE;
            else if (!std::strcmp(m, "neon")) gMode = NEON;
            else gMode = SHOWCASE;
        } else if (std::strcmp(argv[i], "--verbose") == 0) gVerbose = true;
    }
    if (gMode != SHOWCASE && gFrames == 360) gFrames = 150; // 单模式默认 5s
    if (gFrames < 1) gFrames = 1;
    char cmd[512];
    std::snprintf(cmd, sizeof(cmd), "mkdir -p '%s' && rm -f '%s'/*.png", gOutDir, gOutDir);
    if (std::system(cmd) != 0) std::fprintf(stderr, "[lightLab] 清理目录失败\n");
    std::fprintf(stderr, "[lightLab] %dx%d，%d 帧，模式 %d → %s\n", gWidth, gHeight, gFrames, (int)gMode, gOutDir);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    if (!GN_StartRunHeadless((short)gWidth, (short)gHeight, gFrames, onFrame)) {
        std::fprintf(stderr, "[lightLab] 初始化失败\n");
        return 2;
    }
    std::printf("[lightLab] 完成：%d 帧\n", gFrames);
    return 0;
}