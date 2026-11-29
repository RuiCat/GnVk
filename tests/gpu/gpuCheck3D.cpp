// P1b 3D 站点验收实现：用 identity VP 的全屏四边形固定绕序/深度，逐站点回读像素与深度。
#include "gpuCheck3D.h"
#include "gpuTestHooks.h"

#include <GN.h>
#include "gpuPbrCompat.h" // D4：canonical PBR drop-in
#include "GN_Vk.h"
#include "GN_3Dlight.h"
#include "giParams.h" // G2a：srgbDecode（G-Buffer 附件 1 为 RGBA8_SRGB）
#include "postParams.h" // L1：POST UBO（曝光/色调映射）
#include "atmosphereParams.h" // L4c：大气 LUT CPU 期望值

#include "gpuCheckReport.h"
#include "gpuPixelRead.h"
#include "vkRtTemporal.h"
#include "vkRtGi.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GpuCheck {
namespace {

const float kColorTolerance = 0.02f;
const uint32_t kQuadIndexAB[6] = {0, 1, 2, 0, 2, 3};
const uint32_t kQuadIndexBA[6] = {0, 2, 1, 0, 3, 2};

struct sQUAD {
    GNg::VkVertex3D verts[4];
};

void MakeQuad(sQUAD &quad, float z) {
    std::memset(&quad, 0, sizeof(quad));
    const float xs[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const float ys[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    for(int i = 0; i < 4; ++i) {
        quad.verts[i].px = xs[i];
        quad.verts[i].py = ys[i];
        quad.verts[i].pz = z;
        quad.verts[i].nx = 0.0f;
        quad.verts[i].ny = 0.0f;
        quad.verts[i].nz = 1.0f;
        quad.verts[i].tx = 1.0f; // G-Buffer 顶点着色器对零切线 normalize 会得到 NaN
        quad.verts[i].ty = 0.0f;
        quad.verts[i].tz = 0.0f;
        quad.verts[i].u = (i == 1 || i == 2) ? 1.0f : 0.0f;
        quad.verts[i].v = (i >= 2) ? 1.0f : 0.0f;
    }
}

GN3d::sLIGHT_UBO MakeLight(bool withSun) {
    GN3d::sLIGHT_UBO light;
    std::memset(&light, 0, sizeof(light));
    light.ambientLight[0] = 1.0f;
    light.ambientLight[1] = 1.0f;
    light.ambientLight[2] = 1.0f;
    light.ambientLight[3] = 1.0f;
    light.shadowParams[0] = 2048.0f; // L3c：阴影图分辨率（旧 shadowMapSize 已并入 shadowParams）
    light.shadowParams[1] = 1.0f;    // 本站点用单级阴影
    if(withSun) {
        light.lightCount = 1.0f;
        light.lights[0].color[0] = 1.0f;
        light.lights[0].color[1] = 1.0f;
        light.lights[0].color[2] = 1.0f;
        light.lights[0].color[3] = 1.0f;
        light.lights[0].position[3] = 0.0f; // 方向光
        light.lights[0].direction[0] = 0.0f;
        light.lights[0].direction[1] = 0.0f;
        light.lights[0].direction[2] = -1.0f;
        light.lights[0].direction[3] = 0.0f; // 无阴影采样
        light.lights[0].attenuation[0] = 1.0f;
    }
    return light;
}

bool BeginFrame() {
    return GNg::GN_VkBeginFrame();
}

void EndFrameAndWait() {
    GNg::GN_VkEndFrame();
    vkQueueWaitIdle(Queue());
}

bool ReadCenter(std::vector<uint8_t> &pixels, sFLOAT_PIXEL &center) {
    const uint32_t width = Extent().width;
    const uint32_t height = Extent().height;
    if(!ReadSwapchain(0, 0, (int)width, (int)height, pixels)) return false;
    center = SampleSwapchain(pixels, (int)width, (int)(width / 2), (int)(height / 2));
    return true;
}

const char *PixelText(const sFLOAT_PIXEL &p) {
    static char text[128];
    std::snprintf(text, sizeof(text), "RGBA=%.3f,%.3f,%.3f,%.3f", p.r, p.g, p.b, p.a);
    return text;
}

bool CheckNonClear(const char *name, const sFLOAT_PIXEL &p) {
    const float maxChannel = p.r > p.g ? (p.r > p.b ? p.r : p.b) : (p.g > p.b ? p.g : p.b);
    if(maxChannel > 0.04f) {
        ReportPass(name, PixelText(p));
        return true;
    }
    ReportFail(name, PixelText(p));
    return false;
}

bool CheckGreen(const char *name, const sFLOAT_PIXEL &p) {
    if(std::fabs(p.r) <= kColorTolerance && std::fabs(p.g - 1.0f) <= kColorTolerance &&
       std::fabs(p.b) <= kColorTolerance) {
        ReportPass(name, PixelText(p));
        return true;
    }
    ReportFail(name, PixelText(p));
    return false;
}

bool CheckForwardClear(const char *name, const sFLOAT_PIXEL &p) {
    // 前向 pass 的 clear = 线性 (0.05,0.05,0.1)。
    if(std::fabs(p.r - 0.05f) <= kColorTolerance && std::fabs(p.g - 0.05f) <= kColorTolerance &&
       std::fabs(p.b - 0.1f) <= kColorTolerance) {
        ReportPass(name, PixelText(p));
        return true;
    }
    ReportFail(name, PixelText(p));
    return false;
}

bool CheckBlack(const char *name, const sFLOAT_PIXEL &p) {
    if(p.r <= kColorTolerance && p.g <= kColorTolerance && p.b <= kColorTolerance) {
        ReportPass(name, PixelText(p));
        return true;
    }
    ReportFail(name, PixelText(p));
    return false;
}

void RunForwardChecks(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                      const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_3D_FORWARD)) {
        ReportSkip("3d.forward", "pipeline3D missing (see pipe.3d.forward)");
        return;
    }
    sQUAD quad;
    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;

    MakeQuad(quad, 0.5f);
    if(BeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3D(quad.verts, 4, kQuadIndexBA, 6, &model, 0.0f, 1.0f, 0.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) CheckGreen("3d.forward", pixel);
        else ReportFail("3d.forward", "swapchain readback failed");
    } else {
        ReportFail("3d.forward", "GN_VkBeginFrame failed");
    }

    // AB 绕序在前向管线（CCW 正面 + 正视口）应被背面剔除，只剩 clear 色。
    if(BeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3D(quad.verts, 4, kQuadIndexAB, 6, &model, 1.0f, 0.0f, 0.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) CheckForwardClear("3d.forward.cull", pixel);
        else ReportFail("3d.forward.cull", "swapchain readback failed");
    } else {
        ReportFail("3d.forward.cull", "GN_VkBeginFrame failed");
    }

    // 深度 LESS：后绘制的近平面应覆盖先绘制的远平面。
    sQUAD nearQuad;
    sQUAD farQuad;
    MakeQuad(nearQuad, 0.3f);
    MakeQuad(farQuad, 0.7f);
    if(BeginFrame()) {
        GNg::GN_VkBegin3DPass(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3D(farQuad.verts, 4, kQuadIndexBA, 6, &model, 1.0f, 0.0f, 0.0f);
        GNg::GN_VkDraw3D(nearQuad.verts, 4, kQuadIndexBA, 6, &model, 0.0f, 1.0f, 0.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) CheckGreen("3d.forward.depth", pixel);
        else ReportFail("3d.forward.depth", "swapchain readback failed");
    } else {
        ReportFail("3d.forward.depth", "GN_VkBeginFrame failed");
    }
}

void RunShadowCheck(const GNg::sMAT44 &identity, const GNg::sMAT44 &model) {
    if(!Pipe(GNg::eTEST_PIPE_SHADOW)) {
        ReportSkip("3d.shadow", "shadowPipeline missing (see pipe.3d.shadow)");
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    if(!BeginFrame()) {
        ReportFail("3d.shadow", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkShadowPassBegin(&identity);
    GNg::GN_VkShadowDraw(quad.verts, 4, kQuadIndexAB, 6, &model);
    GNg::GN_VkShadowPassEnd();
    EndFrameAndWait();

    std::vector<float> depth;
    if(!ReadDepthImage(Hooks().shadowImage, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                       Hooks().shadowMapSize, Hooks().shadowMapSize, depth)) {
        ReportFail("3d.shadow", "depth readback failed");
        return;
    }
    const uint32_t size = Hooks().shadowMapSize;
    const float center = depth[(size / 2) * size + size / 2];
    char detail[128];
    std::snprintf(detail, sizeof(detail), "shadowDepth=%.3f expected~0.5", center);
    if(center > 0.3f && center < 0.7f) ReportPass("3d.shadow", detail);
    else ReportFail("3d.shadow", detail);
}

void RunPbrChecks(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                  const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_3D_PBR)) {
        ReportSkip("3d.pbr", "pipelinePBR missing (see pipe.3d.pbr)");
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;

    if(BeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        DrawPbrCanonical(quad.verts, 4, kQuadIndexBA, 6, &model, 1.0f, 0.0f, 0.0f,
                            0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) CheckNonClear("3d.pbr", pixel);
        else ReportFail("3d.pbr", "swapchain readback failed");
    } else {
        ReportFail("3d.pbr", "GN_VkBeginFrame failed");
    }

    if(BeginFrame()) {
        GNg::GN_VkBegin3DPassPBR(&identity, &eye, &light, sizeof(light));
        DrawPbrCanonical(quad.verts, 4, kQuadIndexAB, 6, &model, 1.0f, 0.0f, 0.0f,
                            0.9f, 0.0f, 1.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) CheckBlack("3d.pbr.cull", pixel);
        else ReportFail("3d.pbr.cull", "swapchain readback failed");
    } else {
        ReportFail("3d.pbr.cull", "GN_VkBeginFrame failed");
    }
}

// 直接用 G-Buffer 管线绘制：绕开 GN_VkDraw3D_GBuffer 在命令缓冲录制中更新已绑定
// 描述符集的路径问题（该问题会让部分驱动把整条命令缓冲判为无效）。
void DrawGBufferQuadRaw(const sQUAD &quad, const GNg::sMAT44 &model,
                        float albedoR, float albedoG, float albedoB,
                        float roughness, float metallic, float ao) {
    const VkDevice device = Dev();
    VkCommandBuffer cb = CmdBuf();
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, Pipe(GNg::eTEST_PIPE_GBUFFER));
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, Hooks().gBufferPipelineLayout,
                            0, 1, &Hooks().gBufferDescriptorSet, 0, 0);

    GNg::VkModelPushConstPBR pc;
    std::memset(&pc, 0, sizeof(pc));
    std::memcpy(pc.model, model.m, sizeof(pc.model));
    pc.albedo[0] = albedoR;
    pc.albedo[1] = albedoG;
    pc.albedo[2] = albedoB;
    pc.albedo[3] = 1.0f;
    pc.pbrParams[0] = roughness;
    pc.pbrParams[1] = metallic;
    pc.pbrParams[2] = ao;
    vkCmdPushConstants(cb, Hooks().gBufferPipelineLayout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);

    void *mapped = 0;
    vkMapMemory(device, Hooks().vertexMemory3D, 0, sizeof(quad.verts), 0, &mapped);
    std::memcpy(mapped, quad.verts, sizeof(quad.verts));
    vkUnmapMemory(device, Hooks().vertexMemory3D);
    // G-Buffer 管线 frontFace=CCW；identity VP（无 Y 翻转）下 BA 才是帧缓冲 CCW ⇒ 正面。
    vkMapMemory(device, Hooks().indexMemory3D, 0, sizeof(kQuadIndexBA), 0, &mapped);
    std::memcpy(mapped, kQuadIndexBA, sizeof(kQuadIndexBA));
    vkUnmapMemory(device, Hooks().indexMemory3D);

    VkDeviceSize vertexOffset = 0;
    vkCmdBindVertexBuffers(cb, 0, 1, &Hooks().vertexBuffer3D, &vertexOffset);
    vkCmdBindIndexBuffer(cb, Hooks().indexBuffer3D, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cb, 6, 1, 0, 0, 0);
}

void RunDeferredChecks(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                       const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_GBUFFER) || !Pipe(GNg::eTEST_PIPE_DEFERRED_LIGHT)) {
        ReportSkip("3d.deferred", "gBuffer/deferredLight pipeline missing");
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;

    if(!BeginFrame()) {
        ReportFail("3d.deferred", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPassDeferred(&identity, &eye, &light, sizeof(light));
    DrawGBufferQuadRaw(quad, model, 0.9f, 0.1f, 0.2f, 0.5f, 0.0f, 1.0f);
    // G2b/G4：延迟路径的可选 pass（默认 GI UBO 开关为 0 时两者直接返回，不改变本用例结果）。
    // 放在 DeferredLighting 之前，保证桌面验收开启 SSAO/SSGI 时真的有调用点。
    GNg::GN_VkSSAOPass();
    GNg::GN_VkSSGIPass();
    GNg::GN_VkUpdateProbes(); // G5b-2：探针每帧更新入口（weight=0 时直接返回，no-op）
    GNg::GN_VkDeferredLighting(&identity, &eye, &light, sizeof(light));
    EndFrameAndWait();

    if(ReadCenter(pixels, pixel)) CheckNonClear("3d.deferred.light", pixel);
    else ReportFail("3d.deferred.light", "swapchain readback failed");

    std::vector<uint8_t> albedo;
    // G2a：附件 1 = RGBA8_SRGB（4 B/px）；读取原始 sRGB 字节后用 srgbDecode 还原线性值比较。
    if(!ReadColorImage(Hooks().gAlbedoMetalImage, VK_FORMAT_R8G8B8A8_SRGB,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       Extent().width, Extent().height,
                       albedo)) {
        ReportFail("3d.deferred.gbuffer", "albedo readback failed");
        return;
    }
    const uint32_t width = Extent().width;
    const size_t offset = ((size_t)(Extent().height / 2) * width +
                           width / 2) * 4u;
    const float r = GN3d::srgbDecode((float)albedo[offset + 0] / 255.0f);
    const float g = GN3d::srgbDecode((float)albedo[offset + 1] / 255.0f);
    const float b = GN3d::srgbDecode((float)albedo[offset + 2] / 255.0f);
    char detail[160];
    std::snprintf(detail, sizeof(detail), "gbufferAlbedo=%.3f,%.3f,%.3f expected~0.9,0.1,0.2",
                  r, g, b);
    if(std::fabs(r - 0.9f) < 0.01f && std::fabs(g - 0.1f) < 0.01f &&
       std::fabs(b - 0.2f) < 0.01f) {
        ReportPass("3d.deferred.gbuffer", detail);
    } else {
        ReportFail("3d.deferred.gbuffer", detail);
    }
}

void RunCompositeCheck(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                       const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_COMPOSITE) || !Pipe(GNg::eTEST_PIPE_3D_PBR)) {
        ReportSkip("3d.composite", "composite/PBR pipeline missing");
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    if(!BeginFrame()) {
        ReportFail("3d.composite", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPassPBR_HDR(&identity, &eye, &light, sizeof(light));
    DrawPbrCanonical(quad.verts, 4, kQuadIndexBA, 6, &model, 1.0f, 0.0f, 0.0f, 0.9f, 0.0f, 1.0f);
    GNg::GN_VkEnd3DPass();
    GNg::GN_VkCompositeToSwapchain();
    EndFrameAndWait();

    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;
    if(ReadCenter(pixels, pixel)) CheckNonClear("3d.composite", pixel);
    else ReportFail("3d.composite", "swapchain readback failed");
}

void RunSkyboxCheck(const GNg::sMAT44 &identity, const GNg::sVEC3 &eye,
                    const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_SKYBOX)) {
        ReportSkip("3d.skybox", "skyboxPipeline missing (see pipe.skybox)");
        return;
    }
    // 天空盒用真实透视 VP：identity 会让立方体落在远平面之外，读回只剩 clear 色。
    GNg::sVEC3 target = {0.0f, 0.0f, 0.0f};
    GNg::sVEC3 up = {0.0f, 1.0f, 0.0f};
    GNg::sMAT44 view;
    GNg::Mat44LookAtRH(&view, &eye, &target, &up);
    GNg::sMAT44 proj;
    GNg::Mat44PerspectiveVK(&proj, 0.785398f, 640.0f / 480.0f, 0.1f, 100.0f);
    GNg::sMAT44 vp;
    GNg::Mat44Mul(&vp, &proj, &view);
    (void)identity;
    if(!BeginFrame()) {
        ReportFail("3d.skybox", "GN_VkBeginFrame failed");
        return;
    }
    GNg::GN_VkBegin3DPass(&vp, &eye, &light, sizeof(light));
    GNg::GN_VkDrawSkybox(&vp);
    GNg::GN_VkEnd3DPass();
    EndFrameAndWait();

    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;
    if(!ReadCenter(pixels, pixel)) {
        ReportFail("3d.skybox", "swapchain readback failed");
        return;
    }
    char detail[128];
    std::snprintf(detail, sizeof(detail), "skybox RGBA=%.3f,%.3f,%.3f", pixel.r, pixel.g, pixel.b);
    const float maxChannel = pixel.r > pixel.g ? (pixel.r > pixel.b ? pixel.r : pixel.b)
                                               : (pixel.g > pixel.b ? pixel.g : pixel.b);
    const float diff = std::fabs(pixel.r - 0.05f) + std::fabs(pixel.g - 0.05f) +
                       std::fabs(pixel.b - 0.1f);
    if(maxChannel > 0.02f && diff > 0.05f) ReportPass("3d.skybox", detail);
    else ReportFail("3d.skybox", detail);
}

// L1：后处理数值断言——线性 1.0 的绿色四边形经不同 tonemap 后的中心像素。
// 期望值来自 postParams.cpp 的 CPU 参考公式（ACES(1)=2.54/3.16、Reinhard(1)=0.5、ACES(2)=10.1/11.04）。
void RunPostChecks(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                   const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_COMPOSITE)) {
        ReportSkip("3d.post.aces", "compositePipeline missing (see pipe.3d.composite)");
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;

    const auto expectGreen = [&](const char *name, const GN3d::sPOST_UBO &post, float expected) {
        GNg::GN_VkSetPost(post);
        if(!BeginFrame()) {
            ReportFail(name, "GN_VkBeginFrame failed");
            return;
        }
        GNg::GN_VkBegin3DPass(&identity, &eye, &light, sizeof(light));
        GNg::GN_VkDraw3D(quad.verts, 4, kQuadIndexBA, 6, &model, 0.0f, 1.0f, 0.0f);
        GNg::GN_VkEnd3DPass();
        EndFrameAndWait();
        if(!ReadCenter(pixels, pixel)) {
            ReportFail(name, "swapchain readback failed");
            return;
        }
        char detail[160];
        std::snprintf(detail, sizeof(detail), "g=%.4f expected=%.4f", pixel.g, expected);
        if(std::fabs(pixel.g - expected) <= 0.012f) ReportPass(name, detail);
        else ReportFail(name, detail);
    };

    GN3d::sPOST_UBO aces = GN3d::makeDefaultPostUbo();
    aces.bloomIntensity = 0.0f; // 关 Bloom，只验 tonemap
    aces.exposure = 1.0f;
    aces.tonemapMode = GN3d::eTONEMAP_ACES;
    expectGreen("3d.post.aces", aces, 2.54f / 3.16f);

    GN3d::sPOST_UBO reinhard = aces;
    reinhard.tonemapMode = GN3d::eTONEMAP_REINHARD;
    expectGreen("3d.post.reinhard", reinhard, 0.5f);

    GN3d::sPOST_UBO exposure = aces;
    exposure.exposure = 2.0f; // ACES(2)
    expectGreen("3d.post.exposure", exposure, 10.1f / 11.04f);

    // 恢复回归档，避免影响后续站点。
    GNg::GN_VkSetPost(GN3d::makeLegacyPostUbo());
}

// L4c：大气 LUT 上传校验——回读透射率纹理，与 CPU 期望值逐点比较；sky-view 中心项需有限。
void RunAtmosphereLutCheck() {
    VkImage trans = VK_NULL_HANDLE;
    VkImage sky = VK_NULL_HANDLE;
    if(!GNg::GN_VkGetAtmosphereLut(&trans, &sky)) {
        ReportSkip("atmo.lut", "atmosphere LUT not ready");
        return;
    }
    const uint32_t tw = (uint32_t)GN3d::ATMOSPHERE_TRANSMITTANCE_WIDTH;
    const uint32_t th = (uint32_t)GN3d::ATMOSPHERE_TRANSMITTANCE_HEIGHT;
    std::vector<uint8_t> bytes;
    if(!ReadColorImage(trans, VK_FORMAT_R16G16B16A16_SFLOAT,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, tw, th, bytes)) {
        ReportFail("atmo.lut", "transmittance readback failed");
        return;
    }
    GN3d::sATMOSPHERE_PARAMS params = GN3d::makeDefaultAtmosphereParams();
    std::vector<float> expected((size_t)tw * (size_t)th * 4u, 0.0f);
    if(!GN3d::computeTransmittanceLut(params, (int)tw, (int)th, expected.data())) {
        ReportFail("atmo.lut", "CPU transmittance LUT failed");
        return;
    }
    const uint32_t points[3][2] = {{1u, 1u}, {tw / 2u, th / 2u}, {tw - 2u, th - 2u}};
    float maxError = 0.0f;
    for(int i = 0; i < 3; ++i) {
        const uint32_t x = points[i][0];
        const uint32_t y = points[i][1];
        const size_t offset = ((size_t)y * (size_t)tw + (size_t)x) * 8u;
        if(offset + 2u > bytes.size()) continue;
        uint16_t half = 0;
        std::memcpy(&half, bytes.data() + offset, sizeof(half));
        const float gpuValue = GpuCheck::HalfToFloat(half);
        const float cpuValue = expected[((size_t)y * (size_t)tw + (size_t)x) * 4u];
        const float error = std::fabs(gpuValue - cpuValue);
        if(error > maxError) maxError = error;
    }

    // L4：sky-view LUT 的 GPU 数值 vs CPU 参考（与 init 相同的 45° 太阳；容差 2%）。
    std::vector<uint8_t> skyBytes;
    bool skyFinite = false;
    float skyMaxErr = 0.0f;
    const uint32_t sw = (uint32_t)GN3d::ATMOSPHERE_SKYVIEW_LUT_WIDTH;
    const uint32_t sh = (uint32_t)GN3d::ATMOSPHERE_SKYVIEW_LUT_HEIGHT;
    if(ReadColorImage(sky, VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                      sw, sh, skyBytes) &&
       skyBytes.size() >= (size_t)sw * sh * 8u) {
        std::vector<float> skyCpu((size_t)sw * (size_t)sh * 4u, 0.0f);
        const float sun[3] = {0.5f, 0.70710678f, 0.5f};
        if(GN3d::computeSkyViewLut(params, expected.data(), (int)tw, (int)th, sun, (int)sw, (int)sh,
                                   skyCpu.data())) {
            skyFinite = true;
            const uint32_t points[3][2] = {{sw / 8u, sh / 8u},
                                           {sw / 2u, sh / 2u},
                                           {sw - 9u, sh - 9u}};
            for(int i = 0; i < 3; ++i) {
                const size_t texel = ((size_t)points[i][1] * sw + points[i][0]);
                for(int c = 0; c < 3; ++c) {
                    uint16_t half = 0;
                    std::memcpy(&half, skyBytes.data() + texel * 8u + (size_t)c * 2u, sizeof(half));
                    const float gpuValue = GpuCheck::HalfToFloat(half);
                    const float cpuValue = skyCpu[texel * 4u + (size_t)c];
                    if(!std::isfinite(gpuValue) || !std::isfinite(cpuValue)) {
                        skyFinite = false;
                        continue;
                    }
                    if(cpuValue <= 1.0e-4f) continue;
                    const float rel = std::fabs(gpuValue - cpuValue) / cpuValue;
                    if(rel > skyMaxErr) skyMaxErr = rel;
                }
            }
        }
    }
    char skyDetail[160];
    std::snprintf(skyDetail, sizeof(skyDetail), "skyMaxRelErr=%.4f", skyMaxErr);
    if(!skyFinite) ReportSkip("atmo.skyview", "sky-view readback/CPU reference failed");
    else if(skyMaxErr <= 0.02f) ReportPass("atmo.skyview", skyDetail);
    else ReportFail("atmo.skyview", skyDetail);

    char detail[160];
    std::snprintf(detail, sizeof(detail), "transMaxErr=%.5f sky=%s", maxError,
                  skyFinite ? "finite" : "bad");
    if(maxError <= 0.02f && skyFinite) ReportPass("atmo.lut", detail);
    else ReportFail("atmo.lut", detail);
}

// L3c：4 级 CSM 接线就绪性（按层内容读回需桌面 GPU；此处断言级数与阴影图存在）。
void RunShadowCascadeCheck() {
    const uint32_t count = GNg::GN_VkShadowCascadeCount();
    char detail[128];
    std::snprintf(detail, sizeof(detail), "cascadeCount=%u shadowImage=%s", count,
                  Hooks().shadowImage != VK_NULL_HANDLE ? "ready" : "missing");
    if(count == 4u && Hooks().shadowImage != VK_NULL_HANDLE) ReportPass("3d.shadow.cascades", detail);
    else ReportFail("3d.shadow.cascades", detail);
}

} // namespace

// P3：时域 SSGI 端到端验收 —— 开启 SSGI + 时域，连续 4 帧静态场景，
// 验证时域路径在 lavapipe 上无崩溃/校验错误且输出有效（非 clear），开关状态正确。
void RunSsgiTemporalCheck(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                          const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!Pipe(GNg::eTEST_PIPE_GBUFFER) || !Pipe(GNg::eTEST_PIPE_DEFERRED_LIGHT)) {
        ReportSkip("3d.ssgi.temporal", "gBuffer/deferredLight pipeline missing");
        return;
    }
    GNg::GN_VkSetSsgiStrength(1.0f);
    GNg::GN_VkSetSsgiTemporal(true);
    if(!GNg::GN_VkSsgiTemporalActive()) {
        ReportSkip("3d.ssgi.temporal", "temporal pipeline unavailable");
        GNg::GN_VkSetSsgiStrength(0.0f);
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    std::vector<uint8_t> pixels;
    sFLOAT_PIXEL pixel;
    bool ok = false;
    for(int f = 0; f < 4; ++f) {
        if(!BeginFrame()) break;
        GNg::GN_VkBegin3DPassDeferred(&identity, &eye, &light, sizeof(light));
        DrawGBufferQuadRaw(quad, model, 0.9f, 0.1f, 0.2f, 0.5f, 0.0f, 1.0f);
        GNg::GN_VkSSAOPass();
        GNg::GN_VkSSGIPass();
        GNg::GN_VkDeferredLighting(&identity, &eye, &light, sizeof(light));
        EndFrameAndWait();
        if(ReadCenter(pixels, pixel)) ok = true;
    }
    GNg::GN_VkSetSsgiTemporal(false);
    GNg::GN_VkSetSsgiStrength(0.0f);
    if(ok) CheckNonClear("3d.ssgi.temporal", pixel);
    else ReportFail("3d.ssgi.temporal", "frame/readback failed");
}

// 引擎通用时域累积模块验收：合成缓冲（静态相机 + 均匀历史），running-mean 应降噪。
void RunRtTemporalCheck() {
    if(!EngineReady()) {
        ReportSkip("rt.temporal", "engine not ready");
        return;
    }
    const int N = 64;
    if(!GNg::GN_VkRtTemporalCreate(N, N)) {
        ReportSkip("rt.temporal", "temporal module unavailable");
        return;
    }
    struct Buf {
        VkBuffer b = VK_NULL_HANDLE;
        VkDeviceMemory m = VK_NULL_HANDLE;
        void *map = nullptr;
    };
    auto mkBuf = [&](VkDeviceSize size, Buf &out) {
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = size;
        bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vkCreateBuffer(Dev(), &bci, nullptr, &out.b);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(Dev(), out.b, &req);
        VkPhysicalDeviceMemoryProperties props;
        vkGetPhysicalDeviceMemoryProperties(PhysDev(), &props);
        uint32_t type = UINT32_MAX;
        for(uint32_t i = 0; i < props.memoryTypeCount; ++i) {
            if((req.memoryTypeBits & (1u << i)) &&
               (props.memoryTypes[i].propertyFlags &
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                   (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
                type = i;
                break;
            }
        }
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = type;
        vkAllocateMemory(Dev(), &mai, nullptr, &out.m);
        vkBindBufferMemory(Dev(), out.b, out.m, 0);
        vkMapMemory(Dev(), out.m, 0, size, 0, &out.map);
    };
    const VkDeviceSize colorBytes = (VkDeviceSize)N * N * 16u;
    const VkDeviceSize depthBytes = (VkDeviceSize)N * N * 4u;
    Buf curColor, curWorld, histColor, histDepth, outColor, outDepth;
    mkBuf(colorBytes, curColor);
    mkBuf(colorBytes, curWorld);
    mkBuf(colorBytes, histColor);
    mkBuf(depthBytes, histDepth);
    mkBuf(colorBytes, outColor);
    mkBuf(depthBytes, outDepth);
    float *cc = (float *)curColor.map;
    float *cw = (float *)curWorld.map;
    float *hc = (float *)histColor.map;
    float *hd = (float *)histDepth.map;
    const float base = 0.5f;
    for(int y = 0; y < N; ++y) {
        for(int x = 0; x < N; ++x) {
            const int i = y * N + x;
            const float noise = 0.2f * std::sin(x * 1.3f + y * 0.7f);
            cc[i * 4 + 0] = base + noise;
            cc[i * 4 + 1] = base + noise;
            cc[i * 4 + 2] = base + noise;
            cc[i * 4 + 3] = 1.0f;
            // 前平行平面世界点：静态相机下重投影回同像素（tanHalf=aspect=1, z=0.5）。
            cw[i * 4 + 0] = (2.0f * (x + 0.5f) / N - 1.0f) * 0.5f;
            cw[i * 4 + 1] = (1.0f - 2.0f * (y + 0.5f) / N) * 0.5f;
            cw[i * 4 + 2] = 0.5f;
            cw[i * 4 + 3] = 1.0f;
            hc[i * 4 + 0] = base;
            hc[i * 4 + 1] = base;
            hc[i * 4 + 2] = base;
            hc[i * 4 + 3] = 16.0f; // 累积 16 样本 → alpha=1/17
            hd[i] = 0.5f;
        }
    }
    GNg::sRtTemporalParams params{};
    params.eye[2] = 1.0f;
    params.fwd[2] = -1.0f;
    params.right[0] = 1.0f;
    params.up[1] = 1.0f;
    params.prevEye[2] = 1.0f;
    params.prevFwd[2] = -1.0f;
    params.prevRight[0] = 1.0f;
    params.prevUp[1] = 1.0f;
    params.cam[0] = 1.0f;
    params.cam[1] = 1.0f;
    params.cam[2] = (float)N;
    params.cam[3] = (float)N;
    params.flags[0] = 1.0f; // historyValid
    params.flags[2] = 1.0f; // clampEnable
    GNg::GN_VkRtTemporalSetInputs(curColor.b, curWorld.b, histColor.b, histDepth.b, outColor.b,
                                  outDepth.b);
    GNg::GN_VkRtTemporalSetParams(&params);
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = CmdPool();
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(Dev(), &cai, &cb);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    GNg::GN_VkRtTemporalRecord(cb);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    vkQueueSubmit(Queue(), 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(Queue());
    const float *oc = (const float *)outColor.map;
    double curVar = 0.0, outVar = 0.0;
    for(int i = 0; i < N * N; ++i) {
        const float cd = cc[i * 4] - base;
        const float od = oc[i * 4] - base;
        curVar += cd * cd;
        outVar += od * od;
    }
    curVar /= (N * N);
    outVar /= (N * N);
    const double ratio = outVar > 1e-12 ? curVar / outVar : 0.0;
    char detail[128];
    std::snprintf(detail, sizeof(detail), "curVar=%.5f outVar=%.5f noiseReduction=%.1fx", curVar,
                  outVar, ratio);
    if(ratio >= 4.0) ReportPass("rt.temporal", detail);
    else ReportFail("rt.temporal", detail);
    vkFreeCommandBuffers(Dev(), CmdPool(), 1, &cb);
    auto freeBuf = [&](Buf &b) {
        vkUnmapMemory(Dev(), b.m);
        vkDestroyBuffer(Dev(), b.b, nullptr);
        vkFreeMemory(Dev(), b.m, nullptr);
    };
    freeBuf(curColor);
    freeBuf(curWorld);
    freeBuf(histColor);
    freeBuf(histDepth);
    freeBuf(outColor);
    freeBuf(outDepth);
    GNg::GN_VkRtTemporalDestroy();
}

// 引擎 RT-GI 链路组装验收：建一个四边形场景，跑 trace→时域→空域全链路并回读。
// lavapipe 引擎设备支持 ray-query（与 Cornell 独立设备崩溃无关）；无 ray-query 时优雅降级。
void RunRtGiCheck() {
    if(!EngineReady()) {
        ReportSkip("rt.gi", "engine not ready");
        return;
    }
    if(!GNg::GN_VkRayQuerySupported()) {
        const bool created = GNg::GN_VkRtGiCreate(64, 64);
        if(!created) ReportPass("rt.gi.graceful", "no ray-query → Create=false (degraded)");
        else ReportFail("rt.gi.graceful", "Create succeeded without ray-query support");
        if(created) GNg::GN_VkRtGiDestroy();
        return;
    }
    // 建四边形场景（z=0.5，法线 +Z，材质 0）。
    const float positions[12] = {-1, -1, 0.5f, 1, -1, 0.5f, 1, 1, 0.5f, -1, 1, 0.5f};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::GN_VkRayQueryBeginScene();
    GNg::GN_VkRayQueryAddMesh(positions, normals, indices, 4, 6, 0);
    const bool sceneOk = GNg::GN_VkRayQueryEndScene();
    if(!sceneOk) {
        ReportSkip("rt.gi", "AS build unavailable on this device");
        GNg::GN_VkRayQueryDestroyScene();
        return;
    }
    const bool created = GNg::GN_VkRtGiCreate(64, 64);
    if(!created) {
        ReportFail("rt.gi", "RtGiCreate failed with scene + ray-query");
        GNg::GN_VkRayQueryDestroyScene();
        return;
    }
    GNg::sRtGiParams params{};
    params.eye[2] = 1.0f;
    params.fwd[2] = -1.0f;
    params.right[0] = 1.0f;
    params.up[1] = 1.0f;
    params.cam[0] = 1.0f;
    params.cam[1] = 1.0f;
    params.cam[2] = 64.0f;
    params.cam[3] = 64.0f;
    params.sunDir[0] = 0.3f;
    params.sunDir[1] = 0.8f;
    params.sunDir[2] = 0.5f;
    params.sunDir[3] = 1.0f;
    params.misc[0] = 4.0f; // sampleCount
    params.misc[2] = 2.0f; // bounces
    params.misc[3] = 1.0f; // skyIntensity
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = CmdPool();
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cb;
    vkAllocateCommandBuffers(Dev(), &cai, &cb);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    GNg::GN_VkRtGiRender(cb, &params, 3, 0.5f, 0.5f, 1.0f);
    vkEndCommandBuffer(cb);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    vkQueueSubmit(Queue(), 1, &si, VK_NULL_HANDLE);
    vkQueueWaitIdle(Queue());
    const uint32_t *pixels = (const uint32_t *)GNg::GN_VkRtGiOutputMapped();
    int nonBlack = 0;
    if(pixels) {
        for(int i = 0; i < 64 * 64; ++i) {
            if((pixels[i] & 0x00FFFFFFu) != 0) ++nonBlack;
        }
    }
    char detail[96];
    std::snprintf(detail, sizeof(detail), "full chain trace→temporal→denoise, nonBlack=%d/4096",
                  nonBlack);
    if(nonBlack > 64 * 64 / 2) ReportPass("rt.gi", detail);
    else ReportFail("rt.gi", detail);
    vkFreeCommandBuffers(Dev(), CmdPool(), 1, &cb);
    GNg::GN_VkRtGiDestroy();
    GNg::GN_VkRayQueryDestroyScene();
}

// P0.1：RT-GI 引擎 pass 接入延迟路径——构建场景 AS → 启用 → 延迟帧内调 GN_VkRtGiPass。
void RunRtGiPassCheck(const GNg::sMAT44 &identity, const GNg::sMAT44 &model,
                      const GNg::sVEC3 &eye, const GN3d::sLIGHT_UBO &light) {
    if(!EngineReady() || !GNg::GN_VkRayQuerySupported()) {
        ReportSkip("rt.giPass", "no engine/ray-query");
        return;
    }
    if(!Pipe(GNg::eTEST_PIPE_GBUFFER) || !Pipe(GNg::eTEST_PIPE_DEFERRED_LIGHT)) {
        ReportSkip("rt.giPass", "gBuffer/deferredLight pipeline missing");
        return;
    }
    const float positions[12] = {-1, -1, 0.5f, 1, -1, 0.5f, 1, 1, 0.5f, -1, 1, 0.5f};
    const float normals[12] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    GNg::GN_VkRayQueryBeginScene();
    GNg::GN_VkRayQueryAddMesh(positions, normals, indices, 4, 6, 0);
    if(!GNg::GN_VkRayQueryEndScene()) {
        ReportSkip("rt.giPass", "AS build unavailable");
        GNg::GN_VkRayQueryDestroyScene();
        return;
    }
    sQUAD quad;
    MakeQuad(quad, 0.5f);
    if(!BeginFrame()) {
        ReportFail("rt.giPass", "GN_VkBeginFrame failed");
        GNg::GN_VkRayQueryDestroyScene();
        return;
    }
    GNg::GN_VkSetRtGiEnabled(true);
    GNg::GN_VkBegin3DPassDeferred(&identity, &eye, &light, sizeof(light));
    DrawGBufferQuadRaw(quad, model, 0.9f, 0.1f, 0.2f, 0.5f, 0.0f, 1.0f);
    GNg::GN_VkSSAOPass();
    GNg::GN_VkSSGIPass();
    GNg::GN_VkRtGiPass(&identity, &eye); // P0.1：RT-GI 替换 SSGI 的 GI 源
    GNg::GN_VkDeferredLighting(&identity, &eye, &light, sizeof(light));
    EndFrameAndWait();

    // 验证 RT-GI 链路确实产出了非黑画面（pass 内部已跑 trace→时域→空域）。
    int nonBlack = 0;
    const uint32_t *pixels = (const uint32_t *)GNg::GN_VkRtGiOutputMapped();
    const uint32_t w = Extent().width, h = Extent().height;
    if(pixels) {
        for(uint32_t i = 0; i < w * h; ++i)
            if((pixels[i] & 0x00FFFFFFu) != 0) ++nonBlack;
    }
    char detail[96];
    std::snprintf(detail, sizeof(detail), "engine pass trace→temporal→denoise, nonBlack=%d/%u",
                  nonBlack, w * h);
    if(GNg::GN_VkRtGiReady() && nonBlack > 0) ReportPass("rt.giPass", detail);
    else ReportFail("rt.giPass", detail);

    GNg::GN_VkSetRtGiEnabled(false);
    GNg::GN_VkRtGiDestroy();
    GNg::GN_VkRayQueryDestroyScene();
}

void Run3DChecks() {
    GNg::sMAT44 identity;
    GNg::Mat44Identity(&identity);
    GNg::sMAT44 model;
    GNg::Mat44Identity(&model);
    GNg::sVEC3 eye = {0.0f, 0.0f, 1.0f};
    const GN3d::sLIGHT_UBO ambient = MakeLight(false);
    const GN3d::sLIGHT_UBO sun = MakeLight(true);

    RunShadowCheck(identity, model); // 先跑阴影，确保 PBR 采样时深度图布局有效
    RunShadowCascadeCheck();
    RunForwardChecks(identity, model, eye, ambient);
    RunPbrChecks(identity, model, eye, sun);
    RunDeferredChecks(identity, model, eye, sun);
    RunSsgiTemporalCheck(identity, model, eye, sun);
    RunRtTemporalCheck();
    RunRtGiCheck();
    RunRtGiPassCheck(identity, model, eye, sun);
    RunCompositeCheck(identity, model, eye, sun);
    RunAtmosphereLutCheck();

    RunSkyboxCheck(identity, eye, ambient);
    RunPostChecks(identity, model, eye, ambient);
}

} // namespace GpuCheck
