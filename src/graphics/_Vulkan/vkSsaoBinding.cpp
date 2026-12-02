// vkSsaoBinding.cpp — SSAO 的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3-5）。
// 核心在 modules/vkSsao.cpp（V1，21 个 ssao* 资源已迁出 GN_VkContext）；本文件负责：
// GI UBO 启用位读取（giParams 契约）、逆矩阵（引擎数学）、延迟 binding12=blurAO 合成接线、
// 管线契约翻译与帧状态。旧内部接口签名不变；guard/passes 经访问器取核心资源。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkSsao.h"
#include "vkDescUtil.h" // V0：延迟 binding12 单像写入
#include "giParams.h"

#include <cstdio>

namespace GNg {
namespace {

sSsao gSsao;

VkPipeline ssaoPipeCreate(const sSsaoPipeReq &req, void * /*user*/) {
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
        fprintf(stderr, "[GN_Vk] SSAO 管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

// 延迟布局 binding12 = blurAO（G2b 合成用）。
void wireDeferredAo() {
    vkWriteDescriptorImage(GN_Vk.device, GN_Vk.deferredLightDescriptorSet, 12,
                           ssaoSampler(&gSsao), ssaoBlurView(&gSsao),
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

} // namespace

void init3DSsao() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    const GN3d::sSSAO_UBO ubo = GN3d::makeDefaultSsaoUbo();
    ssaoInit(&gSsao, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool, width, height,
             (uint32_t)sizeof(ubo), &ubo, GN_Vk.gNormalRoughView, GN_Vk.gDepthView,
             ssaoPipeCreate, nullptr);
    wireDeferredAo();
}

void destroy3DSsao() {
    ssaoDestroy(&gSsao);
}

void recreate3DSsaoTargets() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    ssaoRecreateTargets(&gSsao, width, height, GN_Vk.gNormalRoughView, GN_Vk.gDepthView);
    wireDeferredAo();
}

bool isSsaoEnabled() {
    if(GN_Vk.giUBOMemory == VK_NULL_HANDLE) return false;
    float enabled = 0.0f; // GI UBO：indirect[4] 的 w（偏移 12）
    void *mapped = nullptr;
    vkMapMemory(GN_Vk.device, GN_Vk.giUBOMemory, 0, sizeof(GN3d::sGI_UBO), 0, &mapped);
    if(mapped) {
        memcpy(&enabled, (const char *)mapped + 12, sizeof(float));
        vkUnmapMemory(GN_Vk.device, GN_Vk.giUBOMemory);
    }
    return enabled > 0.5f;
}

void updateSsaoUniforms(const sMAT44 &viewProj) {
    sMAT44 inverse;
    Mat44Inverse(&inverse, &viewProj);
    ssaoUpdateUniforms(&gSsao, viewProj.m, inverse.m);
}

void recordSsaoPasses(VkCommandBuffer cb) {
    ssaoRecord(&gSsao, cb);
}

// 访问器（vk3dPasses 就绪判断 / vkDescriptorGuard 规范集名单）。
bool ssaoPipelineReady() { return ssaoReady(&gSsao); }
VkDescriptorSet ssaoCanonicalDescriptorSet() { return ssaoDescriptorSet(&gSsao); }

} // namespace GNg
