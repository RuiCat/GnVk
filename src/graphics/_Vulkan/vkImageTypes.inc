// GN_mini Vulkan 头片段：sIMAGE 完整定义 + 3D 顶点/UBO/push constant 类型。
// 2026-11-26 自 GN_Vk.h 第 43-189 行 move-only 拆出（REFACTOR_PLAN §13 B4）。
// 由 GN_Vk.h 按原顺序包含；不是独立头文件。
// sIMAGE 完整定义已上提 graphics/GN_ImageTypes.h（B0a ③，解 L2→L3 倒置）。
// 包含点在 GN_VkApi.h 的全局作用域段（本片段在 namespace GNg 内被包含，
// 不能在这里 include 自带 namespace/vulkan.h 的独立头）。

// 补充绘制函数
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int color0, unsigned int color1,
                 unsigned int color2, unsigned int color3,
                 unsigned short blend = 0);
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2);
void ImageDrawEx(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int color, unsigned short blend,
                 float angle = 0, float cx = 0.5f, float cy = 0.5f);
void ImageDrawDitherBlur(sIMAGE *img, int x, int y, int w, int h,
                         unsigned int color, unsigned short tid,
                         unsigned short blend, int blur, float dither);
void Draw2DLine(sIMAGE *img, float x1, float y1, float x2, float y2,
                float width, float center);
void TextDraw(void *textArt, const char *text, int x, int y, int w, int h);

// ── 前向声明 ──────────────────────────────────────────────
struct sIMAGE;
class cVIEW2D;
struct sRECT;
struct sVEC2;

struct sDRAW_RANGE;
struct sVEC3;
struct sMAT44;

// sIMAGE 定义在 GN_2D.h 中，这里只提供 Vulkan 后端实现

// cVIEW2D 定义在 GN_2D.h 中，这里只提供 Vulkan 后端实现

// ═══════════════════════════════════════════════════════════
//  3D 顶点结构 (GN_USING_3D 启用时编译)
// ═══════════════════════════════════════════════════════════
#ifdef GN_USING_3D
struct VkVertex3D {
    float px, py, pz; // 位置
    float nx, ny, nz; // 法线
    float tx, ty, tz; // 切线 (预留)
    float u, v; // UV 坐标
};

// 3D 场景 UBO (每帧更新一次)
struct VkSceneUBO {
    float viewProj[16]; // 摄像机 VP 矩阵 (列主序)
    float cameraPos[4]; // 摄像机世界位置 (w=padding)
    float ambientLight[4]; // 环境光 RGB + 强度
};

// 3D 模型 Push Constant (每个模型不同)
// ── Blinn-Phong 材质布局 (着色器: gn3d.vert/frag) ──
struct alignas(16) VkModelPushConstBP {
    float model[16]; // 模型矩阵 (列主序) — 64 bytes
    float diffuse[4]; // 漫反射 RGBA — 16 bytes
    float specular[4]; // 镜面反射 RGB + shininess — 16 bytes
}; // 96 bytes total, 16-byte aligned

// ── PBR 材质布局 (着色器: gn3d_pbr.vert/frag) ──
// 注意: 与 Blinn-Phong 共用同一 Push Constant 空间但语义不同
struct alignas(16) VkModelPushConstPBR {
    float model[16]; // 模型矩阵 (列主序)
    float albedo[4]; // Albedo RGB + _pad
    float pbrParams[4]; // x=roughness, y=metallic, z=ao, w=alphaCutoff（0=不裁）
    // RGB = 自发光颜色（线性），a = 强度倍率。**不做光照计算，直接加到出射辐射上**
    // （因此在 ACES 之前，>1 的值能被 Bloom 抓住）。默认全 0 = 与旧行为逐位一致。
    float emissive[4]; // 112 bytes total, 16-byte aligned
};
static_assert(sizeof(VkModelPushConstPBR) == 112, "PBR push constant 必须与 ModelPC 逐字段一致（112 B）");

// 向后兼容别名 (Blinn-Phong 是默认)
typedef VkModelPushConstBP VkModelPushConst;

// 天空参数（CPU → 天空 UBO；与 assets/shaders/gn3d_skybox.frag 的 SkyboxUBO 逐字段一致）
// L4：末尾新增 vec4 atmosphereParams（144 B；UBO 总长 64 + 80 = 144）。
struct VkSkyParams {
    float sunDirection[3] = {0.45f, 0.78f, 0.44f};
    float sunIntensity = 1.0f;
    float horizonColor[3] = {0.68f, 0.78f, 0.92f};
    float cloudCoverage = 0.15f;
    float zenithColor[3] = {0.16f, 0.32f, 0.62f};
    float cloudSharpness = 0.6f;
    float timeSeconds = 0.0f;
    float windX = 0.0f;
    float windZ = 0.0f;
    float exposure = 1.0f;
    // L4：x=atmosphereMix (0=解析渐变旧路径, 1=sky-view LUT 大气天空), y=辐亮度倍率, z/w=保留
    float atmosphereMix = 1.0f;
    float atmosphereIntensity = 1.0f;
    float _pad[2] = {0.0f, 0.0f};
};
static_assert(sizeof(VkSkyParams) == 80, "VkSkyParams 必须为 80 字节");

// 夜空层参数（SKY_PIPELINE_PLAN P2–P4；CPU → NightSky UBO，std140 逐 vec4 行，160 B）。
// 与 assets/shaders/skyNight.glsl 的 NightSkyUBO 逐字段一致。
// 默认 nightVis=0 / enable=0 ⇒ 夜空层零贡献，既有画面逐位不变（回归守卫）。
struct sNIGHT_SKY_PARAMS {
    float aWorldToEq0[4] = {1, 0, 0, 0}; // 世界→赤道采样矩阵行 0（skyClock::celestialWorldToEq）
    float aWorldToEq1[4] = {0, 1, 0, 0}; // 行 1
    float aWorldToEq2[4] = {0, 0, 1, 0}; // 行 2
    float aNight[4] = {0, 0.15f, 1.0f, 0}; // x=nightVis, y=星亮度倍率, z=银河倍率, w=闪烁时间
    float aMoon[4] = {0, 1, 0, 0.02f};   // xyz=月亮方向(世界), w=月盘辐亮度
    float aMoon2[4] = {0, 0.0f, 0.0045f, 0}; // x=照亮比, y=地照, z=角半径(rad), w=月光washout
    float aAurora[4] = {0, 0, 0.02f, 3.0f}; // x=强度, y=时间, z=漂移速度, w=帘幕尺度
    float aSun[4] = {0.45f, 0.78f, 0.44f, 0}; // xyz=太阳方向(月面光照用), w=保留
    float aCamera[4] = {0, 0, 0, 0};     // xyz=相机世界位置, w=高度归一化(透射率LUT v)
    float aFlags[4] = {0, 0, 6360000.0f, 0}; // x=overcast, y=enable, z=地面半径(m), w=保留
};
static_assert(sizeof(sNIGHT_SKY_PARAMS) == 160, "sNIGHT_SKY_PARAMS 必须为 160 字节");
#endif // GN_USING_3D

// B7-1（2026-11-26）：VkVertex 完整定义在 vkInternal.h；这里前向声明供 GN_VkContext 指针成员用。
struct VkVertex;

// B7-1：pass 内延迟纹理上传项（原 vkInternal.h 定义迁入，GN_VkContext.s2DRes 数组成员需要完整类型）
struct sPendingUpload {
    sIMAGE *img;
    unsigned char *data;
    int w, h, fmt;
};

// B7-2（2026-11-26）：3D 动态缓冲退休表条目（原 vk3dShutdown.cpp 匿名命名空间定义迁入，
// GN_VkContext.aRetired3DBuffers 成员需要完整类型）。扩容时旧缓冲先入表，
// 只在 GN_VkBeginFrame 的 vkWaitForFences 之后释放（防同帧 UAF，见 vk3dShutdown.cpp）。
struct sRETIRED_3D_BUFFER {
    VkBuffer aBuffer;
    VkDeviceMemory aMemory;
    uint64_t aRetireTick; // 退休时的帧同步点序号
};
