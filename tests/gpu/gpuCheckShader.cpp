// gpuCheckShader.cpp — P5 外部 SPIR-V 加载/校验/热重载验收。
//
// 覆盖三条：
//   1) shader.external.load：从磁盘加载 gn3d_layer.vert/frag.spv 为程序，经层队列绘制，
//      中心像素 ≈ albedo；
//   2) shader.external.invalid：不存在路径/布局版本不符/空名/重复名 逐条被拒，不注册；
//   3) shader.reload：临时 .spv 加载（绿）→ 改写文件内容为 alt（品红）→ reload，
//      程序对象地址不变、输出跟着变（稳定地址热重载）。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "vkRenderQueue.h"
#include "vkShaderProgramGpu.h"

#include "gpuCheckShader.h"
#include "gpuCheckReport.h"
#include "gpuPixelRead.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

const float kColorTol = 0.05f;
const char *kTmpFrag = "assets/shaders/gn3d_layer_tmp.frag.spv";

bool copyFile(const char *from, const char *to) {
    std::FILE *in = std::fopen(from, "rb");
    if(!in) return false;
    std::FILE *out = std::fopen(to, "wb");
    if(!out) { std::fclose(in); return false; }
    char buf[4096];
    size_t n;
    while((n = std::fread(buf, 1, sizeof(buf), in)) > 0) std::fwrite(buf, 1, n, out);
    std::fclose(in);
    std::fclose(out);
    return true;
}

// 用外部程序画一个 albedo 四边形，回读中心像素到 out[3]。
bool drawExternal(const GN3d::sSHADER_PROGRAM *prog, const float albedo[4], float out[3]) {
    const float verts[12] = {-0.5f, -0.5f, 0.0f, 0.5f, -0.5f, 0.0f,
                             0.5f, 0.5f, 0.0f, -0.5f, 0.5f, 0.0f};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    const GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};

    GN3d::sMATERIAL_INSTANCE mat{};
    mat.aProgram = prog;
    std::memcpy(mat.aUbo.aAlbedo, albedo, 16);
    GN3d::sRENDER_ITEM item{};
    item.aVertices = verts;
    item.aVertexCount = 4;
    item.aIndices = indices;
    item.aIndexCount = 6;
    item.aModelMatrix = identity;
    item.aMaterial = &mat;
    item.aLayerMask = 1u << (uint32_t)GN3d::eLAYER_FORWARD_OPAQUE;

    GN3d::sRENDER_QUEUE queue;
    GN3d::resetRenderQueue(&queue);
    char reason[128];
    if(!GN3d::submitRenderItem(&queue, item, reason, sizeof(reason))) return false;
    if(!GNg::GN_VkBeginFrame()) return false;
    GNg::GN_VkBegin3DPass(&identity, &eye, 0, 0);
    const uint32_t drawn = GNg::GN_VkFlushLayer(queue, GN3d::eLAYER_FORWARD_OPAQUE, identity);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
    if(drawn != 1) return false;
    std::vector<uint8_t> pixels;
    const int width = (int)Extent().width, height = (int)Extent().height;
    if(!ReadSwapchain(0, 0, width, height, pixels)) return false;
    const sFLOAT_PIXEL c = SampleSwapchain(pixels, width, width / 2, height / 2);
    out[0] = c.r; out[1] = c.g; out[2] = c.b;
    return true;
}

bool nearColor(const float c[3], float r, float g, float b) {
    return std::fabs(c[0] - r) <= kColorTol && std::fabs(c[1] - g) <= kColorTol &&
           std::fabs(c[2] - b) <= kColorTol;
}

GN3d::sSHADER_LOAD_DESC makeDesc(const char *name, const char *vert, const char *frag) {
    GN3d::sSHADER_LOAD_DESC desc;
    std::memset(&desc, 0, sizeof(desc));
    desc.aName = name;
    desc.aVertexFormat = GN3d::eVF_STATIC;
    desc.aLayoutVersion = GN3d::kBindingLayoutVersion;
    desc.aEntryCount = 1;
    desc.aEntries[0].aLayer = GN3d::eLAYER_FORWARD_OPAQUE;
    desc.aEntries[0].aVertPath = vert;
    desc.aEntries[0].aFragPath = frag;
    desc.aEntries[0].aPushConstantSize = 80;
    return desc;
}

void reportLoad() {
    GN3d::sSHADER_LOAD_DESC desc =
        makeDesc("ext.layer", "assets/shaders/gn3d_layer.vert.spv", "assets/shaders/gn3d_layer.frag.spv");
    char err[160] = {0};
    if(!GN3d::LoadShaderProgramGpu(desc, err, sizeof(err))) {
        ReportFail("shader.external.load", err);
        return;
    }
    const GN3d::sSHADER_PROGRAM *prog = GN3d::FindShaderProgramGpu("ext.layer");
    const float albedo[4] = {0.7f, 0.3f, 0.2f, 1.0f};
    float c[3] = {0, 0, 0};
    const bool drew = prog && drawExternal(prog, albedo, c);
    char detail[192];
    std::snprintf(detail, sizeof(detail), "prog=%d drew=%d RGBA=%.3f,%.3f,%.3f exp 0.7,0.3,0.2",
                  (int)(prog != nullptr), (int)drew, c[0], c[1], c[2]);
    if(drew && nearColor(c, 0.7f, 0.3f, 0.2f)) ReportPass("shader.external.load", detail);
    else ReportFail("shader.external.load", detail);
    GN3d::UnloadShaderProgramGpu("ext.layer");
}

void reportInvalid() {
    char err[160];
    // 不存在路径
    GN3d::sSHADER_LOAD_DESC bad = makeDesc("ext.bad", "assets/shaders/no_such.vert.spv",
                                           "assets/shaders/gn3d_layer.frag.spv");
    const bool rejectPath = !GN3d::LoadShaderProgramGpu(bad, err, sizeof(err));
    // 布局版本不符
    GN3d::sSHADER_LOAD_DESC badVer = makeDesc("ext.badver", "assets/shaders/gn3d_layer.vert.spv",
                                              "assets/shaders/gn3d_layer.frag.spv");
    badVer.aLayoutVersion = 999;
    const bool rejectVer = !GN3d::LoadShaderProgramGpu(badVer, err, sizeof(err));
    // 空名
    GN3d::sSHADER_LOAD_DESC badName = makeDesc("", "assets/shaders/gn3d_layer.vert.spv",
                                               "assets/shaders/gn3d_layer.frag.spv");
    const bool rejectName = !GN3d::LoadShaderProgramGpu(badName, err, sizeof(err));
    // 重复名（先加载一个合法程序再重名）
    GN3d::sSHADER_LOAD_DESC ok = makeDesc("ext.dup", "assets/shaders/gn3d_layer.vert.spv",
                                          "assets/shaders/gn3d_layer.frag.spv");
    const bool firstOk = GN3d::LoadShaderProgramGpu(ok, err, sizeof(err));
    const bool rejectDup = !GN3d::LoadShaderProgramGpu(ok, err, sizeof(err));
    GN3d::UnloadShaderProgramGpu("ext.dup");
    const bool noneRegistered = !GN3d::FindShaderProgramGpu("ext.bad") &&
                                !GN3d::FindShaderProgramGpu("ext.badver");
    char detail[192];
    std::snprintf(detail, sizeof(detail), "path=%d ver=%d name=%d dup=%d first=%d clean=%d",
                  (int)rejectPath, (int)rejectVer, (int)rejectName, (int)rejectDup, (int)firstOk,
                  (int)noneRegistered);
    if(rejectPath && rejectVer && rejectName && firstOk && rejectDup && noneRegistered)
        ReportPass("shader.external.invalid", detail);
    else ReportFail("shader.external.invalid", detail);
}

void reportReload() {
    // 临时 frag 文件先放 gn3d_layer.frag（输出 albedo）。
    if(!copyFile("assets/shaders/gn3d_layer.frag.spv", kTmpFrag)) {
        ReportFail("shader.reload", "cannot create temp frag");
        return;
    }
    GN3d::sSHADER_LOAD_DESC desc =
        makeDesc("ext.reload", "assets/shaders/gn3d_layer.vert.spv", kTmpFrag);
    char err[160] = {0};
    if(!GN3d::LoadShaderProgramGpu(desc, err, sizeof(err))) {
        ReportFail("shader.reload", err);
        std::remove(kTmpFrag);
        return;
    }
    const GN3d::sSHADER_PROGRAM *before = GN3d::FindShaderProgramGpu("ext.reload");
    const float green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    float c1[3] = {0, 0, 0};
    const bool drew1 = drawExternal(before, green, c1);

    // 改写临时文件内容为 alt（固定品红），reload 应原地换管线、地址不变。
    const bool copied = copyFile("assets/shaders/gn3d_layer_alt.frag.spv", kTmpFrag);
    const bool reloaded = GN3d::ReloadShaderProgramGpu("ext.reload", err, sizeof(err));
    const GN3d::sSHADER_PROGRAM *after = GN3d::FindShaderProgramGpu("ext.reload");
    float c2[3] = {0, 0, 0};
    const bool drew2 = drawExternal(after, green, c2);
    std::remove(kTmpFrag);
    GN3d::UnloadShaderProgramGpu("ext.reload");

    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "stable=%d reload=%d c1=%.2f,%.2f,%.2f (exp 0,1,0) c2=%.2f,%.2f,%.2f (exp 1,0,1)",
                  (int)(before == after), (int)reloaded, c1[0], c1[1], c1[2], c2[0], c2[1], c2[2]);
    if(copied && reloaded && before == after && drew1 && drew2 && nearColor(c1, 0, 1, 0) &&
       nearColor(c2, 1, 0, 1))
        ReportPass("shader.reload", detail);
    else ReportFail("shader.reload", detail);
}

} // namespace

void RunShaderChecks() {
    if(!EngineReady()) {
        ReportSkip("shader.setup", "GN_Vk not initialized");
        return;
    }
    reportLoad();
    reportInvalid();
    reportReload();
    GN3d::ShutdownShaderProgramsGpu();
}

} // namespace GpuCheck