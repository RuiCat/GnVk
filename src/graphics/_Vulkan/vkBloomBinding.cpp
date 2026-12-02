// vkBloomBinding.cpp — Bloom 的引擎绑定层（V2 交叉层，VK_LAYER_SPLIT B3 试点）。
// 核心在 modules/vkBloom.cpp（V1，设备/池/视图/POST 参数化 + 管线创建回调）；
// 本文件持全局实例，把 sBloomPipeReq 翻译成引擎 sPIPELINE_DESC 并走 aPipelineCache
// （管线缓存计数与创建行为零变化），并保留 vkInternal.h 的旧内部接口与全部调用方。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkBloom.h"
#include "vkDescUtil.h" // V0：composite binding 3 单像写入

#include <cstdio>

namespace GNg {
namespace {

sBloom gBloom;

// 管线创建回调：vk-纯请求 → 引擎契约（字段与原 createBloomPipeline 逐条对齐）。
VkPipeline bloomPipeCreate(const sBloomPipeReq &req, void * /*user*/) {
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
    desc.aFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    desc.aBlend = req.aAdditiveBlend ? GN3d::eBLEND_ADDITIVE : GN3d::eBLEND_NONE;
    desc.aTopology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    desc.aSamples = VK_SAMPLE_COUNT_1_BIT;
    desc.aColorAttachmentCount = 1;
    desc.aDynamicViewport = false;
    desc.aDynamicScissor = false;
    desc.aViewport = req.aViewport;
    desc.aScissor = req.aScissor;
    desc.aCustomBlend = false;
    VkPipeline pipe = GN_Vk.aPipelineCache.GetOrCreate(desc);
    if(pipe == VK_NULL_HANDLE) {
        fprintf(stderr, "[GN_Vk] Bloom 管线创建失败: %s\n", GN_Vk.aPipelineCache.GetLastError());
    }
    return pipe;
}

} // namespace

bool init3DBloom() {
    if(gBloom.aDownPass != VK_NULL_HANDLE) return true;
    if(!GN_Vk.device || GN_Vk.hdrView == VK_NULL_HANDLE) return false;
    if(!bloomInit(&gBloom, GN_Vk.device, GN_Vk.physicalDevice, GN_Vk.descriptorPool,
                  bloomPipeCreate, nullptr)) {
        return false;
    }
    return recreate3DBloomTargets();
}

void destroy3DBloom() {
    bloomDestroy(&gBloom);
}

bool recreate3DBloomTargets() {
    uint32_t width = 0, height = 0;
    GN_VkGetSwapchainSize(&width, &height);
    if(!bloomRecreateTargets(&gBloom, width, height, GN_Vk.hdrView)) return false;
    // composite binding 3 = bloom level0（sampler 结果图）。
    vkWriteDescriptorImage(GN_Vk.device, GN_Vk.compositeDescriptorSet, 3, gBloom.aSampler,
                           gBloom.aLevels[0].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}

bool isBloomReady() { return bloomReady(&gBloom); }

void recordBloomPasses(VkCommandBuffer cb) {
    if(!isBloomReady()) return;
    GN3d::sPOST_UBO post;
    GN_VkGetPost(&post);
    bloomRecord(cb, &gBloom, post.bloomThreshold, post.bloomKnee, post.exposure);
}

} // namespace GNg
