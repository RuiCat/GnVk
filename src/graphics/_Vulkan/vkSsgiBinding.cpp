// vkSsgiBinding.cpp — SSGI 的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3-6）。
// 核心在 modules/vkSsgi.cpp（V1，34 个 ssgi* 资源/状态字段已迁出引擎全局上下文）；
// 本文件负责：GI UBO 启用位读取、逆矩阵（引擎数学）、延迟 binding13=denoised 合成接线、
// 资源句柄包组装（G-Buffer 三视图 + GI/Light UBO）、管线契约翻译与帧状态。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkSsgi.h"
#include "vkDescUtil.h" // V0：延迟 binding13 单像写入
#include "giParams.h"
#include "GN_3Dlight.h"

#include <cstddef>
#include <cstdio>

namespace GNg {
namespace {

sSsgi gSsgi;

VkPipeline ssgiPipeCreate(const sSsgiPipeReq &req, void * /*user*/) {
    GN3d::sPIPELINE_DESC desc;
    desc.aKind = GN3d::ePIPE_GRAPHICS;
    desc.aVertSpv = req.aVertSpv;
    desc.aVertSize = req.aVertSize;
    desc.aFragSpv = req.aFragSpv;
    desc.aFragSize = req.aFragSize;
    desc.aRenderPass = req.aRenderPass;
    desc.aSubpass = 0;
    desc.aLayout = req.aLayout;
    desc.aDepthTest = false;
    desc.aDepthWrite = false;
    desc.aDepthStencil = false;
    desc.aCullBack = false;
    desc.aFrontFace = VK_FRONT_FACE_CLOCKWISE;
    desc.aBlend = GN3d::eBLEND_NONE;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = VK_SAMPLE_COUNT_1_BIT;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    desc.aViewport = VkViewport{0.0f, 0.0f, (float)req.aWidth, (float)req.aHeight, 0.0f, 1.0f};
    desc.aScissor = VkRect2D{{0, 0}, {req.aWidth, req.aHeight}};
    desc.aCustomBlend = false;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(!pipe) {
        fprintf(stderr, "[GN_Vk] SSGI 管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

sSsgiInputs makeInputs() {
    sSsgiInputs in;
    in.aNormalView = GN_Vk.gNormalRoughView;
    in.aDepthView = GN_Vk.gDepthView;
    in.aAlbedoView = GN_Vk.gAlbedoMetalView;
    in.aGiUbo = GN_Vk.giUBOBuffer;
    in.aGiUboSize = (uint32_t)sizeof(GN3d::sGI_UBO);
    in.aLightUbo = GN_Vk.lightBuffer3D;
    in.aLightUboSize = (uint32_t)sizeof(GN3d::sLIGHT_UBO);
    return in;
}

// 延迟布局 binding13 = 去噪后的 SSGI（半分辨率，线性上采样）。
void wireDeferredGi() {
    vkWriteDescriptorImage(GN_Vk.device, GN_Vk.deferredLightDescriptorSet, 13,
                           ssgiSampler(&gSsgi), ssgiDenoisedView(&gSsgi),
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

} // namespace

void init3DSsgi() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    const GN3d::sSSGI_UBO ubo = GN3d::makeDefaultSsgiUbo();
    ssgiInit(&gSsgi, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool, width, height,
             (uint32_t)sizeof(ubo), &ubo, makeInputs(), ssgiPipeCreate, nullptr);
    wireDeferredGi();
}

void destroy3DSsgi() {
    ssgiDestroy(&gSsgi);
}

void recreate3DSsgiTargets() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    ssgiRecreateTargets(&gSsgi, width, height, makeInputs());
    wireDeferredGi();
}

bool isSsgiEnabled() {
    if(GN_Vk.giUBOMemory == VK_NULL_HANDLE) return false;
    float intensity = 0.0f; // GI UBO envParams[3]：indirect(16)+aoParams(16)+envParams.x/y/z 共 44 B 偏移
    void *mapped = nullptr;
    vkMapMemory(GN_Vk.device, GN_Vk.giUBOMemory, 0, sizeof(GN3d::sGI_UBO), 0, &mapped);
    if(mapped) {
        memcpy(&intensity, (const char *)mapped + 44, sizeof(float));
        vkUnmapMemory(GN_Vk.device, GN_Vk.giUBOMemory);
    }
    return intensity > 0.0f;
}

// 把 SSGI shader 的开关位写进 sSSGI_UBO.params[0]（0=关，1=开）。
// GI UBO.envParams.w 仍负责“是否执行 pass + 合成权重”；两份 UBO 必须在
// GN_VkSetSsgiStrength 里同步，否则 shader 会永远 early-out。
void setSsgiEnabled(float strength) {
    ssgiSetEnabled(&gSsgi, strength, (uint32_t)offsetof(GN3d::sSSGI_UBO, params));
}

// P3：开关 SSGI 时域累积（默认关）。开启需时域管线就绪；切换时历史失效。
void GN_VkSetSsgiTemporal(bool enabled) {
    ssgiSetTemporal(&gSsgi, enabled);
}

bool GN_VkSsgiTemporalActive() {
    return ssgiTemporalActive(&gSsgi);
}

void updateSsgiUniforms(const sMAT44 &viewProj) {
    sMAT44 inverse;
    Mat44Inverse(&inverse, &viewProj);
    ssgiUpdateUniforms(&gSsgi, viewProj.m, inverse.m,
                       (uint32_t)offsetof(GN3d::sSSGI_UBO, screen));
}

void recordSsgiPasses(VkCommandBuffer cb) {
    ssgiRecord(&gSsgi, cb, GN_Vk.aDeferredViewProj.m);
}

// 访问器（vk3dPasses 就绪 / guard 规范集 / renderQueue NEAREST 采样器 / rtGiPass GI 源）。
bool ssgiPipelineReady() { return ssgiReady(&gSsgi); }
VkDescriptorSet ssgiCanonicalDescriptorSet() { return ssgiDescriptorSet(&gSsgi); }
VkImageView ssgiDenoisedViewForGi() { return ssgiDenoisedView(&gSsgi); }
VkSampler ssgiSamplerForGi() { return ssgiSampler(&gSsgi); }
VkSampler ssgiNearestSamplerForGi() { return ssgiNearestSampler(&gSsgi); }

} // namespace GNg
