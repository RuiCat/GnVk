// tests/glassBulb/main.cpp — 半透明玻璃白炽灯（BLEND 透明管线演示）
//
// 展示引擎 eALPHA_BLEND 透明渲染：玻璃壳（低不透明度+低粗糙度，镜面高光）包裹
// 内部发光钨丝（aEmissive×aEmissiveIntensity 驱动 bloom）。旁置磨砂灯泡对比不透明度。
// 暖色点光带 cube shadow；玻璃为非 OPAQUE，不投影（避免点光自遮挡）。
//
// 输出：逐帧 PNG → make glassBulbVideo 调 ffmpeg 编码 mp4。
#include <GN.h>
#include "GN_3Dmath.h"
#include "GN_3Dmodel.h"
#include "GN_3Dmaterial.h"
#include "GN_3Dlight.h"

#include <png.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int gWidth = 1280, gHeight = 720, gFrames = 240;
const char *gOutDir = ".local/video/glassBulb-frames";
float gTime = 0.0f;

GN3d::cLIGHT *gLight = nullptr;
GN3d::cCAMERA gCamera;
std::vector<GN3d::cMODEL *> gModels;
std::vector<GN3d::cMODEL *> gCasters;
std::vector<GN3d::sMATERIAL *> gMats;
int gLampSlot = -1;

GN3d::sMATERIAL *gFilamentMat = nullptr;   // 钨丝发光（逐帧调强度）
GN3d::sMATERIAL *gFilamentMat2 = nullptr;  // 磨砂灯泡钨丝
GNg::sVEC3 gBulbPos{0.0f, 1.5f, 0.0f};
const float kFull = 5.0f;
const GNg::sVEC3 kWarm{1.0f, 0.60f, 0.26f};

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

GN3d::sMATERIAL *newMat() {
    GN3d::sMATERIAL *m = new GN3d::sMATERIAL();
    gMats.push_back(m);
    return m;
}

GN3d::cMODEL *makeCyl(float rTop, float rBot, float h, int slices, float r, float g, float b) {
    GN3d::cMODEL *m = new GN3d::cMODEL();
    std::memcpy(m->aName, "Cyl", sizeof("Cyl"));
    m->aMeshCount = 1;
    m->aMeshes = new GN3d::sMESH[1];
    GN3d::sMESH &mesh = m->aMeshes[0];
    mesh.aDiffuse[0] = r; mesh.aDiffuse[1] = g; mesh.aDiffuse[2] = b;
    const float PI = 3.14159265358979f;
    int vc = 2 * (slices + 1) + 2 * (slices + 2), ic = slices * 6 + 2 * slices * 3;
    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];
    float ny = rBot - rTop, nl = std::sqrt(h * h + ny * ny);
    if (nl < 1e-5f) nl = 1e-5f;
    int vi = 0;
    auto put = [&](float x, float y, float z, float nx, float nyy, float nz) {
        int o = vi * 11;
        v[o] = x; v[o + 1] = y; v[o + 2] = z; v[o + 3] = nx; v[o + 4] = nyy; v[o + 5] = nz;
        v[o + 6] = 1; v[o + 7] = 1; v[o + 8] = 1; v[o + 9] = 0; v[o + 10] = 0;
        return vi++;
    };
    for (int ring = 0; ring < 2; ++ring) {
        float y = ring == 0 ? 0.0f : h, rad = ring == 0 ? rBot : rTop;
        for (int j = 0; j <= slices; ++j) {
            float th = 2 * PI * j / slices, c = std::cos(th), s = std::sin(th);
            put(c * rad, y, s * rad, c * h / nl, ny / nl, s * h / nl);
        }
    }
    int ii = 0;
    for (int j = 0; j < slices; ++j) {
        int b0 = j, b1 = j + 1, t0 = slices + 1 + j, t1 = slices + 2 + j;
        idx[ii++] = b0; idx[ii++] = t0; idx[ii++] = b1;
        idx[ii++] = b1; idx[ii++] = t0; idx[ii++] = t1;
    }
    int ctr = put(0, h, 0, 0, 1, 0), first = vi;
    for (int j = 0; j <= slices; ++j) { float th = 2 * PI * j / slices; put(std::cos(th) * rTop, h, std::sin(th) * rTop, 0, 1, 0); }
    for (int j = 0; j < slices; ++j) { idx[ii++] = ctr; idx[ii++] = first + j; idx[ii++] = first + j + 1; }
    ctr = put(0, 0, 0, 0, -1, 0); first = vi;
    for (int j = 0; j <= slices; ++j) { float th = 2 * PI * j / slices; put(std::cos(th) * rBot, 0, std::sin(th) * rBot, 0, -1, 0); }
    for (int j = 0; j < slices; ++j) { idx[ii++] = ctr; idx[ii++] = first + j + 1; idx[ii++] = first + j; }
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

// 玻璃灯泡：透明壳（BLEND）+ 内部发光钨丝。glassOpacity 控制清玻璃/磨砂。
void buildBulb(float x, float y, float z, float radius, float glassOpacity, float glassRough,
               GN3d::sMATERIAL *filamentMat) {
    // 玻璃壳（透明，不投影）
    GN3d::sMATERIAL *glass = newMat();
    glass->aAlphaMode = GN3d::eALPHA_BLEND;
    glass->aOpacity = glassOpacity;
    glass->aDiffuse = GNg::sVEC3{0.92f, 0.94f, 0.97f};
    glass->aRoughness = glassRough;
    glass->aMetallic = 0.0f;
    glass->aSpecular = GNg::sVEC3{1.0f, 1.0f, 1.0f};
    glass->aShininess = 128.0f;
    GN3d::cMODEL *shell = GN3d::CreateSphereModel(radius, 28, 0.9f, 0.92f, 0.95f);
    shell->aMeshes[0].aMaterial = glass;
    place(shell, x, y, z, false);
    // 钨丝（发光，不投影）
    GN3d::cMODEL *fil = GN3d::CreateSphereModel(radius * 0.32f, 16, 1.0f, 0.7f, 0.4f);
    fil->aMeshes[0].aMaterial = filamentMat;
    place(fil, x, y, z, false);
    // 灯座 + 吊线
    GN3d::cMODEL *socket = makeCyl(radius * 0.35f, radius * 0.3f, radius * 0.5f, 16, 0.15f, 0.13f, 0.10f);
    place(socket, x, y + radius * 0.95f, z);
    GN3d::cMODEL *cord = makeCyl(0.012f, 0.012f, 1.2f, 8, 0.05f, 0.05f, 0.05f);
    place(cord, x, y + radius * 1.4f, z, false);
}

void buildScene() {
    // 桌面 + 背景墙
    GN3d::cMODEL *table = box(6.0f, 0.08f, 3.0f, 0.22f, 0.15f, 0.10f, 24.0f);
    place(table, 0.0f, 0.70f, 0.0f);
    GN3d::cMODEL *wall = box(10.0f, 5.0f, 0.1f, 0.10f, 0.10f, 0.12f, 8.0f);
    place(wall, 0.0f, 2.5f, -1.8f, false);
    GN3d::cMODEL *floor = box(10.0f, 0.1f, 6.0f, 0.07f, 0.07f, 0.08f, 40.0f);
    place(floor, 0.0f, -0.05f, 0.0f, false);

    // 钨丝发光材质（逐帧调强度）
    gFilamentMat = newMat();
    gFilamentMat->aDiffuse = GNg::sVEC3{1.0f, 0.7f, 0.4f};
    gFilamentMat->aEmissive = GNg::sVEC3{1.0f, 0.62f, 0.28f};
    gFilamentMat->aEmissiveIntensity = 0.0f;
    gFilamentMat2 = newMat();
    gFilamentMat2->aDiffuse = GNg::sVEC3{1.0f, 0.7f, 0.4f};
    gFilamentMat2->aEmissive = GNg::sVEC3{1.0f, 0.62f, 0.28f};
    gFilamentMat2->aEmissiveIntensity = 0.0f;

    // 清玻璃灯泡（左，opacity 0.16 低粗糙度高光）+ 磨砂灯泡（右，opacity 0.55 高粗糙度）
    buildBulb(-0.7f, 1.5f, 0.0f, 0.30f, 0.16f, 0.05f, gFilamentMat);
    buildBulb(0.7f, 1.5f, 0.0f, 0.30f, 0.55f, 0.45f, gFilamentMat2);
    gBulbPos = GNg::sVEC3{-0.7f, 1.5f, 0.0f};

    // 桌面物件（被暖光照亮，展示玻璃透光）
    GN3d::cMODEL *ball = GN3d::CreateSphereModel(0.14f, 20, 0.55f, 0.45f, 0.35f);
    ball->aMeshes[0].aShininess = 64.0f;
    place(ball, -0.2f, 0.88f, 0.4f);
    GN3d::cMODEL *bk = box(0.3f, 0.05f, 0.22f, 0.30f, 0.20f, 0.40f, 16.0f);
    place(bk, 0.4f, 0.77f, 0.3f);
}

void initLights() {
    gLight = new GN3d::cLIGHT();
    gLight->AddDirectional(GNg::sVEC3{0.2f, -0.9f, 0.3f}, GNg::sVEC3{0.3f, 0.34f, 0.45f}, 0.05f, false);
    gLampSlot = gLight->AddPoint(gBulbPos, 7.0f, kWarm, 0.0f, true, 0.10f);
    gLight->SetAmbient(GNg::sVEC3{0.025f, 0.028f, 0.038f}, 1.0f);
    gLight->ClearCubeShadowRanges();
}

float smooth01(float f) { f = f < 0 ? 0 : (f > 1 ? 1 : f); return f * f * (3 - 2 * f); }

bool buildCamera(float aspect, GNg::sMAT44 &viewProj, GNg::sMAT44 &view, GNg::sVEC3 &eye) {
    float az = 0.35f * std::sin(gTime * 0.35f);
    gCamera.SetOrbit(GNg::sVEC3{0.0f, 1.4f, 0.0f}, 2.6f, az, 0.12f);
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
    buildScene();
    initLights();
    GNg::GN_VkSetEnvironmentLighting(GN3d::eENV_LIGHTING_INDOOR_UNIFORM, 0.04f);
    GNg::GN_VkSetExposure(0.30f);
    GNg::GN_VkSetBloom(0.55f, 0.80f, 0.45f);
    std::fprintf(stderr, "[glassBulb] 玻璃白炽灯就绪：%zu 模型，%zu 材质\n", gModels.size(), gMats.size());
}

GN_CALL void AppUnInit() {
    for (size_t i = 0; i < gModels.size(); ++i) delete gModels[i];
    gModels.clear(); gCasters.clear();
    for (size_t i = 0; i < gMats.size(); ++i) delete gMats[i];
    gMats.clear();
    delete gLight; gLight = nullptr;
}

GN_CALL void AppRun(unsigned int nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(unsigned int nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(unsigned int nTime) {
    (void)nTime;
    if (!gLight) return;
    // 慢热渐亮 + 微颤
    float heat = smooth01(gTime / 2.0f);
    float inten = kFull * heat * (1.0f + 0.02f * std::sin(gTime * 8.0f));
    gLight->SetIntensity(gLampSlot, inten);
    gFilamentMat->aEmissiveIntensity = 6.0f * heat;
    gFilamentMat2->aEmissiveIntensity = 5.0f * heat;

    const float aspect = (float)gWidth / (float)gHeight;
    GNg::sMAT44 view, viewProj;
    GNg::sVEC3 eye;
    if (!buildCamera(aspect, viewProj, view, eye)) return;

    const float cubeNear = 0.05f, cubeFar = 8.0f;
    gLight->AssignCubeShadowLayers(cubeNear, cubeFar, 1u);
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
    // DrawPBRSorted 内部两趟：先 OPAQUE，再 BLEND 远→近（玻璃正确混合）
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
    if (index % 30 == 0) std::fprintf(stderr, "[glassBulb] 帧 %d/%d\n", index, gFrames);
}
} // namespace

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--out") == 0 && i + 1 < argc) gOutDir = argv[++i];
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) gFrames = std::atoi(argv[++i]);
        else if (std::strcmp(argv[i], "--size") == 0 && i + 2 < argc) { gWidth = std::atoi(argv[++i]); gHeight = std::atoi(argv[++i]); }
    }
    if (gFrames < 1) gFrames = 1;
    char cmd[512];
    std::snprintf(cmd, sizeof(cmd), "mkdir -p '%s' && rm -f '%s'/*.png", gOutDir, gOutDir);
    if (std::system(cmd) != 0) std::fprintf(stderr, "[glassBulb] 清理目录失败\n");
    std::fprintf(stderr, "[glassBulb] %dx%d，%d 帧 → %s\n", gWidth, gHeight, gFrames, gOutDir);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    if (!GN_StartRunHeadless((short)gWidth, (short)gHeight, gFrames, onFrame)) {
        std::fprintf(stderr, "[glassBulb] 初始化失败\n");
        return 2;
    }
    std::printf("[glassBulb] 完成：%d 帧\n", gFrames);
    return 0;
}