// tests/glassCup/main.cpp — 玻璃杯半透明渲染测试场景
//
// 展示 eALPHA_BLEND 透明管线的多层叠加：
//   * 玻璃杯壁（低不透明度 + 极低粗糙度 → 镜面高光）
//   * 杯内液体（半透明有色 → 透出后方物体 + 液面反射）
//   * 冰块（不透明，透过玻璃/液体可见）
//   * 搅拌棒（不透明，斜插出杯口）
//   * 桌面后方物件（透过玻璃可见，验证混合顺序）
//
// 暖色主光 + 冷色补光；相机缓速绕杯旋转。
// 输出：逐帧 PNG → make glassCupVideo 调 ffmpeg 编码 mp4。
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
const char *gOutDir = ".local/video/glassCup-frames";
float gTime = 0.0f;

GN3d::cLIGHT *gLight = nullptr;
GN3d::cCAMERA gCamera;
std::vector<GN3d::cMODEL *> gModels;
std::vector<GN3d::cMODEL *> gCasters;
std::vector<GN3d::sMATERIAL *> gMats;

// ── PNG 输出 ──────────────────────────────────────────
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

// ── 材质工厂 ──────────────────────────────────────────
GN3d::sMATERIAL *newMat() {
    GN3d::sMATERIAL *m = new GN3d::sMATERIAL();
    gMats.push_back(m);
    return m;
}

// ── 几何工厂 ──────────────────────────────────────────
GN3d::cMODEL *makeBox(float sx, float sy, float sz, float r, float g, float b, float shin = 16.0f) {
    GN3d::cMODEL *m = GN3d::CreateCubeModel(1.0f, r, g, b);
    m->SetScale(sx, sy, sz);
    m->aMeshes[0].aShininess = shin;
    return m;
}

// 开口圆筒（杯壁）：只有侧面 + 底面，无顶面。
// rIn/rOut = 内/外半径，h = 高度，wall = 壁厚（外半径 - 内半径）。
GN3d::cMODEL *makeOpenCup(float rOut, float rIn, float h, int slices,
                          float r, float g, float b) {
    GN3d::cMODEL *m = new GN3d::cMODEL();
    std::memcpy(m->aName, "Cup", sizeof("Cup"));
    m->aMeshCount = 1;
    m->aMeshes = new GN3d::sMESH[1];
    GN3d::sMESH &mesh = m->aMeshes[0];
    mesh.aDiffuse[0] = r; mesh.aDiffuse[1] = g; mesh.aDiffuse[2] = b;

    const float PI = 3.14159265358979f;
    // 顶点布局：外壁 2 ring + 内壁 2 ring + 底面（外环 + 中心）= 4*(slices+1) + slices+2
    int vc = 4 * (slices + 1) + (slices + 2);
    // 外壁 + 内壁各 slices*6（每片 2 三角形），底面 slices*3（每片 1 三角形）
    int ic = slices * 15;
    float *v = new float[vc * 11];
    uint32_t *idx = new uint32_t[ic];
    int vi = 0, ii = 0;

    auto put = [&](float x, float y, float z, float nx, float ny, float nz) {
        int o = vi * 11;
        v[o] = x; v[o + 1] = y; v[o + 2] = z;
        v[o + 3] = nx; v[o + 4] = ny; v[o + 5] = nz;
        v[o + 6] = 1; v[o + 7] = 1; v[o + 8] = 1;
        v[o + 9] = 0; v[o + 10] = 0;
        return vi++;
    };

    // 外壁：底 ring → 顶 ring（法线向外）
    for (int ring = 0; ring < 2; ++ring) {
        float y = ring == 0 ? 0.0f : h;
        for (int j = 0; j <= slices; ++j) {
            float th = 2.0f * PI * j / slices;
            float c = std::cos(th), s = std::sin(th);
            put(c * rOut, y, s * rOut, c, 0.0f, s);
        }
    }
    for (int j = 0; j < slices; ++j) {
        int b0 = j, b1 = j + 1, t0 = slices + 1 + j, t1 = slices + 2 + j;
        idx[ii++] = b0; idx[ii++] = t0; idx[ii++] = b1;
        idx[ii++] = b1; idx[ii++] = t0; idx[ii++] = t1;
    }

    // 内壁：顶 ring → 底 ring（法线向内，绕序反转）
    int innerBase = vi;
    for (int ring = 0; ring < 2; ++ring) {
        float y = ring == 0 ? h : 0.0f; // 先顶后底（反转绕序）
        for (int j = 0; j <= slices; ++j) {
            float th = 2.0f * PI * j / slices;
            float c = std::cos(th), s = std::sin(th);
            put(c * rIn, y, s * rIn, -c, 0.0f, -s);
        }
    }
    for (int j = 0; j < slices; ++j) {
        int b0 = innerBase + j, b1 = innerBase + j + 1;
        int t0 = innerBase + slices + 1 + j, t1 = innerBase + slices + 2 + j;
        idx[ii++] = b0; idx[ii++] = t0; idx[ii++] = b1;
        idx[ii++] = b1; idx[ii++] = t0; idx[ii++] = t1;
    }

    // 底面：外环 + 中心（法线向下）
    int bottomBase = vi;
    put(0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f);
    for (int j = 0; j <= slices; ++j) {
        float th = 2.0f * PI * j / slices;
        put(std::cos(th) * rOut, 0.0f, std::sin(th) * rOut, 0.0f, -1.0f, 0.0f);
    }
    for (int j = 0; j < slices; ++j) {
        idx[ii++] = bottomBase;
        idx[ii++] = bottomBase + j + 2;
        idx[ii++] = bottomBase + j + 1;
    }

    mesh.aVertices = v; mesh.aIndices = idx;
    mesh.aVertexCount = (uint32_t)vi; mesh.aIndexCount = (uint32_t)ii;
    m->computeWorldAABB();
    return m;
}

// 实心圆柱（液体 / 棒 / 灯座通用）
GN3d::cMODEL *makeCyl(float rTop, float rBot, float h, int slices,
                      float r, float g, float b) {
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

// ── 场景放置 ──────────────────────────────────────────
void place(GN3d::cMODEL *m, float x, float y, float z, bool caster = true) {
    m->SetPosition(x, y, z);
    m->computeWorldAABB();
    gModels.push_back(m);
    if (caster) gCasters.push_back(m);
}

// 玻璃杯：透明壁 + 液体 + 冰块 + 搅拌棒
//   cupX/cupY/cupZ = 杯底中心位置
//   cupR = 杯外半径，cupH = 杯高
void buildGlassCup(float cupX, float cupY, float cupZ, float cupR, float cupH) {
    const float wallThick = cupR * 0.06f;
    const float rIn = cupR - wallThick;

    // 玻璃杯壁（BLEND 透明，不投影）
    GN3d::sMATERIAL *glass = newMat();
    glass->aAlphaMode = GN3d::eALPHA_BLEND;
    glass->aOpacity = 0.14f;
    glass->aDiffuse = GNg::sVEC3{0.90f, 0.93f, 0.97f};
    glass->aRoughness = 0.02f;
    glass->aMetallic = 0.0f;
    glass->aSpecular = GNg::sVEC3{1.0f, 1.0f, 1.0f};
    glass->aShininess = 200.0f;
    GN3d::cMODEL *cup = makeOpenCup(cupR, rIn, cupH, 32, 0.90f, 0.93f, 0.97f);
    cup->aMeshes[0].aMaterial = glass;
    place(cup, cupX, cupY, cupZ, false);

    // 液体（橙汁：半透明有色，不投影）
    const float liquidH = cupH * 0.65f;
    const float liquidR = rIn - 0.005f; // 略小于内径避免穿墙
    GN3d::sMATERIAL *juice = newMat();
    juice->aAlphaMode = GN3d::eALPHA_BLEND;
    juice->aOpacity = 0.45f;
    juice->aDiffuse = GNg::sVEC3{0.82f, 0.45f, 0.12f};
    juice->aRoughness = 0.15f;
    juice->aMetallic = 0.0f;
    juice->aSpecular = GNg::sVEC3{0.6f, 0.5f, 0.3f};
    juice->aShininess = 64.0f;
    GN3d::cMODEL *liquid = makeCyl(liquidR, liquidR, liquidH, 28, 0.82f, 0.45f, 0.12f);
    liquid->aMeshes[0].aMaterial = juice;
    place(liquid, cupX, cupY, cupZ, false);

    // 冰块（不透明，浮在液面上方，透过玻璃可见）
    for (int i = 0; i < 3; ++i) {
        float ang = i * 2.094f; // 120° 间隔
        float dx = std::cos(ang) * liquidR * 0.5f;
        float dz = std::sin(ang) * liquidR * 0.5f;
        float iceSize = cupR * 0.18f;
        GN3d::sMATERIAL *ice = newMat();
        ice->aDiffuse = GNg::sVEC3{0.80f, 0.88f, 0.92f};
        ice->aRoughness = 0.08f;
        ice->aMetallic = 0.0f;
        ice->aSpecular = GNg::sVEC3{0.9f, 0.9f, 0.95f};
        ice->aShininess = 128.0f;
        GN3d::cMODEL *cube = makeBox(iceSize, iceSize, iceSize, 0.80f, 0.88f, 0.92f, 128.0f);
        cube->aMeshes[0].aMaterial = ice;
        GNg::sQUAT cubeRot;
        GNg::QuatFromEuler(&cubeRot, ang, ang * 0.5f, 0.0f);
        cube->SetRotation(cubeRot);
        place(cube, cupX + dx, cupY + liquidH - iceSize * 0.3f, cupZ + dz, false);
    }

    // 搅拌棒（不透明细圆柱，斜插出杯口）
    GN3d::sMATERIAL *stick = newMat();
    stick->aDiffuse = GNg::sVEC3{0.85f, 0.72f, 0.45f};
    stick->aRoughness = 0.6f;
    stick->aMetallic = 0.0f;
    stick->aShininess = 32.0f;
    float stickLen = cupH * 1.5f;
    GN3d::cMODEL *stirrer = makeCyl(0.012f, 0.012f, stickLen, 8, 0.85f, 0.72f, 0.45f);
    stirrer->aMeshes[0].aMaterial = stick;
    GNg::sQUAT stickRot;
    GNg::QuatFromEuler(&stickRot, 0.0f, 0.4f, 0.3f);
    stirrer->SetRotation(stickRot);
    // 棒底在杯底附近，棒顶斜出杯口
    float stickMidY = cupY + cupH * 0.5f;
    place(stirrer, cupX + cupR * 0.2f, stickMidY, cupZ + cupR * 0.15f, false);
}

void buildScene() {
    // 桌面（暖木色）
    GN3d::cMODEL *table = makeBox(8.0f, 0.1f, 4.0f, 0.35f, 0.22f, 0.12f, 24.0f);
    place(table, 0.0f, 0.0f, 0.0f);

    // 背景墙（冷灰）
    GN3d::cMODEL *wall = makeBox(12.0f, 6.0f, 0.1f, 0.15f, 0.16f, 0.20f, 8.0f);
    place(wall, 0.0f, 2.8f, -2.5f, false);

    // 玻璃杯（桌面中央偏左）
    const float cupR = 0.32f, cupH = 0.85f;
    const float cupX = -0.3f, cupY = 0.05f, cupZ = 0.0f;
    buildGlassCup(cupX, cupY, cupZ, cupR, cupH);

    // 杯后方物件（透过玻璃可见，验证混合顺序）
    // 书本
    GN3d::cMODEL *book = makeBox(0.5f, 0.08f, 0.35f, 0.25f, 0.15f, 0.45f, 16.0f);
    place(book, 0.6f, 0.12f, -0.2f);

    // 水果球（橙）
    GN3d::sMATERIAL *orangeMat = newMat();
    orangeMat->aDiffuse = GNg::sVEC3{0.90f, 0.50f, 0.15f};
    orangeMat->aRoughness = 0.5f;
    orangeMat->aShininess = 32.0f;
    GN3d::cMODEL *orange = GN3d::CreateSphereModel(0.12f, 20, 0.90f, 0.50f, 0.15f);
    orange->aMeshes[0].aMaterial = orangeMat;
    orange->aMeshes[0].aShininess = 32.0f;
    place(orange, 0.45f, 0.16f, 0.3f);

    // 第二个玻璃杯（右后方，清水平杯，对比不同液体）
    buildGlassCup(1.2f, 0.05f, -0.4f, 0.22f, 0.55f);
    // 把第二个杯里的液体改成清水色（覆盖最后创建的液体材质）
    // — 简化：第二个杯直接用同样的橙汁，但更小、位置靠后，视觉上做对比即可。
}

void initLights() {
    gLight = new GN3d::cLIGHT();
    // 暖色主光（左上前方）
    gLight->AddDirectional(GNg::sVEC3{-0.4f, -0.8f, 0.35f},
                           GNg::sVEC3{1.0f, 0.85f, 0.65f}, 0.8f, true);
    // 冷色补光（右后方，无阴影）
    gLight->AddDirectional(GNg::sVEC3{0.5f, -0.3f, -0.6f},
                           GNg::sVEC3{0.35f, 0.40f, 0.55f}, 0.25f, false);
    gLight->SetAmbient(GNg::sVEC3{0.04f, 0.045f, 0.055f}, 1.0f);
    gLight->ClearCubeShadowRanges();
}

float smooth01(float f) { f = f < 0 ? 0 : (f > 1 ? 1 : f); return f * f * (3 - 2 * f); }

bool buildCamera(float aspect, GNg::sMAT44 &viewProj, GNg::sMAT44 &view, GNg::sVEC3 &eye) {
    // 缓速绕杯旋转，俯角略向下
    float az = 0.45f + 0.35f * std::sin(gTime * 0.25f);
    float elev = 0.15f + 0.05f * std::sin(gTime * 0.15f);
    gCamera.SetOrbit(GNg::sVEC3{0.1f, 0.4f, 0.0f}, 2.2f, az, elev);
    gCamera.SetFov(42.0f);
    gCamera.SetNF(0.05f, 30.0f);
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
    GNg::GN_VkSetEnvironmentLighting(GN3d::eENV_LIGHTING_INDOOR_UNIFORM, 0.06f);
    GNg::GN_VkSetExposure(0.45f);
    GNg::GN_VkSetBloom(0.35f, 0.75f, 0.40f);
    std::fprintf(stderr, "[glassCup] 玻璃杯场景就绪：%zu 模型，%zu 材质\n",
                 gModels.size(), gMats.size());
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

    const float aspect = (float)gWidth / (float)gHeight;
    GNg::sMAT44 view, viewProj;
    GNg::sVEC3 eye;
    if (!buildCamera(aspect, viewProj, view, eye)) return;

    GNg::cRENDER_FRAME frame;
    GNg::sRENDER_FRAME_DESC desc;
    desc.aViewProj = &viewProj;
    desc.aCameraPos = &eye;
    desc.aLightUBO = gLight->GetUBO();
    desc.aLightUBOSize = sizeof(GN3d::sLIGHT_UBO);
    desc.aDrawSkybox = false;
    if (!frame.Begin(desc)) return;
    // DrawPBRSorted 两趟：先 OPAQUE（桌面/冰块/搅拌棒/书/水果），
    // 再 BLEND 远→近（玻璃壁 → 液体），透明混合正确。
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
    if (index % 30 == 0) std::fprintf(stderr, "[glassCup] 帧 %d/%d\n", index, gFrames);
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
    if (std::system(cmd) != 0) std::fprintf(stderr, "[glassCup] 清理目录失败\n");
    std::fprintf(stderr, "[glassCup] %dx%d，%d 帧 → %s\n", gWidth, gHeight, gFrames, gOutDir);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    if (!GN_StartRunHeadless((short)gWidth, (short)gHeight, gFrames, onFrame)) {
        std::fprintf(stderr, "[glassCup] 初始化失败\n");
        return 2;
    }
    std::printf("[glassCup] 完成：%d 帧\n", gFrames);
    return 0;
}
