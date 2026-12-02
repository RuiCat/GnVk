// vkCloudCubeDraw.cpp — V1 云块绘制核心（move-only 自根层 vkCloudCube.cpp）。
// 实现要点（与原实现一致）：方块只是包围盒，顶点着色器反转绕序 + CULL_BACK 只画背面，
// 片元在盒内 raymarch；动态 viewport/scissor ⇒ resize 无需重建管线；预乘 alpha 混合。
#include "vkCloudCubeDraw.h"
#include "vkSpvUtil.h"  // V0：SPIR-V 读取
#include "vkDescUtil.h" // V0：UBO 描述符写入

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

// 与 gn3d_cloud_cube.vert/frag 的 CubeUBO 逐字段一致（4240 B）。
struct alignas(16) sCLOUD_CUBE_UBO {
    float aViewProj[16];      // 64 B
    float aCamera[4];         // xyz = 相机世界位置, w = 时间(秒)
    float aSun[4];            // xyz = 指向太阳, w = 强度
    float aAmbient[4];        // rgb = 天空环境色
    float aFog[4];            // rgb = 雾色, w = 密度(1/m)
    float aCount[4];          // x = 实例数, y = 云底高度, z = 阴雨程度
    float aInstances[128 * 4]; // xyz = 中心, w = 半边长
    float aTints[128 * 4];     // rgb = 色调, w = 密度倍率
};
static_assert(sizeof(sCLOUD_CUBE_UBO) == 4240, "sCLOUD_CUBE_UBO 必须为 4240 字节");

void fillCloudCubeUniforms(sCloudCubeDraw *st, const sCloudCubeParamsRaw &params) {
    sCLOUD_CUBE_UBO ubo;
    std::memset(&ubo, 0, sizeof(ubo));
    std::memcpy(ubo.aViewProj, params.aViewProj, sizeof(ubo.aViewProj));
    ubo.aCamera[0] = params.aCameraPos[0];
    ubo.aCamera[1] = params.aCameraPos[1];
    ubo.aCamera[2] = params.aCameraPos[2];
    ubo.aSun[0] = params.aSunDir[0];
    ubo.aSun[1] = params.aSunDir[1];
    ubo.aSun[2] = params.aSunDir[2];
    ubo.aSun[3] = params.aSunIntensity;
    ubo.aAmbient[0] = params.aAmbient[0];
    ubo.aAmbient[1] = params.aAmbient[1];
    ubo.aAmbient[2] = params.aAmbient[2];
    ubo.aFog[0] = params.aFogColor[0];
    ubo.aFog[1] = params.aFogColor[1];
    ubo.aFog[2] = params.aFogColor[2];
    ubo.aFog[3] = params.aFogDensity;
    ubo.aCount[0] = (float)params.aCount;
    ubo.aCount[1] = params.aBaseAltitude; // 全场景统一云底：密度在它以下归零（平底）
    ubo.aCount[2] = params.aOvercast;     // 阴雨程度：压暗云体
    for(uint32_t i = 0; i < params.aCount; ++i) {
        const sCloudCubeInstanceRaw &instance = params.aInstances[i];
        ubo.aInstances[i * 4 + 0] = instance.aCenter[0];
        ubo.aInstances[i * 4 + 1] = instance.aCenter[1];
        ubo.aInstances[i * 4 + 2] = instance.aCenter[2];
        ubo.aInstances[i * 4 + 3] = instance.aHalfSize;
        ubo.aTints[i * 4 + 0] = instance.aTint[0];
        ubo.aTints[i * 4 + 1] = instance.aTint[1];
        ubo.aTints[i * 4 + 2] = instance.aTint[2];
        ubo.aTints[i * 4 + 3] = instance.aAlpha;
    }
    uboBufWrite(&st->aUbo, &ubo, sizeof(ubo));
}

} // namespace

bool cloudCubeCreate(sCloudCubeDraw *st, VkDevice device, VkPhysicalDevice physical,
                     VkDescriptorPool pool, VkRenderPass renderPass,
                     VkSampleCountFlagBits samples, fnCloudCubePipeCreate createPipe, void *user) {
    if(!st || device == VK_NULL_HANDLE || renderPass == VK_NULL_HANDLE ||
       pool == VK_NULL_HANDLE || !createPipe) {
        return false;
    }
    if(st->aPipeline != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aPool = pool;

    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo{}; layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;
    if(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &st->aSetLayout) != VK_SUCCESS) {
        st->aSetLayout = VK_NULL_HANDLE;
        return false;
    }
    VkPipelineLayoutCreateInfo pipelineInfo{}; pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineInfo.setLayoutCount = 1;
    pipelineInfo.pSetLayouts = &st->aSetLayout;
    if(vkCreatePipelineLayout(device, &pipelineInfo, nullptr, &st->aPipelineLayout) != VK_SUCCESS) {
        st->aPipelineLayout = VK_NULL_HANDLE;
        return false;
    }
    if(!uboBufCreate(&st->aUbo, device, physical, sizeof(sCLOUD_CUBE_UBO))) return false;
    std::memset(st->aUbo.aMapped, 0, sizeof(sCLOUD_CUBE_UBO));

    std::vector<uint32_t> vertSpv, fragSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_cloud_cube.vert.spv", &vertSpv) ||
       !vkLoadSpvFile("assets/shaders/gn3d_cloud_cube.frag.spv", &fragSpv)) {
        fprintf(stderr, "[GN_Vk] 立方体云着色器加载失败: gn3d_cloud_cube.vert/frag.spv\n");
        return false;
    }
    VkDescriptorSetAllocateInfo allocInfo{}; allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = pool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &st->aSetLayout;
    if(vkAllocateDescriptorSets(device, &allocInfo, &st->aSet) != VK_SUCCESS) {
        st->aSet = VK_NULL_HANDLE;
        return false;
    }
    vkWriteDescriptorBuffer(device, st->aSet, 0, st->aUbo.aBuffer, 0,
                            (VkDeviceSize)sizeof(sCLOUD_CUBE_UBO), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);

    sCloudCubePipeReq req;
    req.aVertSpv = vertSpv.data();
    req.aVertSize = (uint32_t)(vertSpv.size() * sizeof(uint32_t));
    req.aFragSpv = fragSpv.data();
    req.aFragSize = (uint32_t)(fragSpv.size() * sizeof(uint32_t));
    req.aRenderPass = renderPass;
    req.aLayout = st->aPipelineLayout;
    req.aSamples = samples;
    st->aPipeline = createPipe(req, user);
    return st->aPipeline != VK_NULL_HANDLE;
}

bool cloudCubeDraw(sCloudCubeDraw *st, VkCommandBuffer cb, const sCloudCubeParamsRaw &params,
                   uint32_t width, uint32_t height) {
    if(!st || cb == VK_NULL_HANDLE || st->aPipeline == VK_NULL_HANDLE) return false;
    if(params.aInstances == nullptr || params.aCount == 0 ||
       params.aCount > CLOUD_CUBE_MAX_INSTANCES) {
        return false;
    }
    fillCloudCubeUniforms(st, params);
    VkViewport viewport = {0.0f, 0.0f, (float)width, (float)height, 0.0f, 1.0f};
    VkRect2D scissor = {{0, 0}, {width, height}};
    vkCmdSetViewport(cb, 0, 1, &viewport);
    vkCmdSetScissor(cb, 0, 1, &scissor);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipelineLayout, 0, 1,
                            &st->aSet, 0, nullptr);
    vkCmdDraw(cb, CLOUD_CUBE_VERTEX_COUNT, params.aCount, 0, 0);
    return true;
}

void cloudCubeDestroy(sCloudCubeDraw *st) {
    if(!st) return;
    if(st->aDevice) {
        if(st->aSet != VK_NULL_HANDLE && st->aPool) {
            vkFreeDescriptorSets(st->aDevice, st->aPool, 1, &st->aSet);
        }
        uboBufDestroy(&st->aUbo);
        if(st->aPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, nullptr);
        }
        if(st->aSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(st->aDevice, st->aSetLayout, nullptr);
        }
    }
    st->aSet = VK_NULL_HANDLE;
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aSetLayout = VK_NULL_HANDLE;
    st->aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
}

} // namespace GNg
