// vkCloudCubeDraw.h — V1 只依赖 vk 层：云块实例化包围盒绘制核心（UBO + 动态视口 + 一次 draw）。
// VK_LAYER_SPLIT B3-4：自根层 vkCloudCube.cpp 参数化。引擎参数（sCLOUD_CUBE_PARAMS 的
// sMAT44/sVEC3 字段）由绑定层翻译成裸 float；实例数组布局与引擎 sCLOUD_CUBE_INSTANCE
// 逐字段一致（绑定层 static_assert 钉住）。UBO 生命周期复用 V0 vkUboBuf 原语。
#ifndef GN_VK_CLOUD_CUBE_DRAW_H
#define GN_VK_CLOUD_CUBE_DRAW_H

#include <vulkan/vulkan.h>
#include <cstdint>
#include "vkUboBuf.h"

namespace GNg {

const uint32_t CLOUD_CUBE_MAX_INSTANCES = 128; // 与着色器 aInstances[128] 对齐
const uint32_t CLOUD_CUBE_VERTEX_COUNT = 36;   // 6 面 × 2 三角形 × 3 顶点

// 与引擎 sCLOUD_CUBE_INSTANCE 布局一致（32 B；绑定层 static_assert 钉住同源）。
struct sCloudCubeInstanceRaw {
    float aCenter[3];
    float aHalfSize;
    float aTint[3];
    float aAlpha;
};

struct sCloudCubeParamsRaw {
    float aViewProj[16];
    float aCameraPos[3];
    float aSunDir[3];
    float aSunIntensity;
    float aAmbient[3];
    float aFogColor[3];
    float aFogDensity;
    float aBaseAltitude;
    float aOvercast;
    const sCloudCubeInstanceRaw *aInstances;
    uint32_t aCount;
};

struct sCloudCubePipeReq {
    const uint32_t *aVertSpv = nullptr;
    uint32_t aVertSize = 0;
    const uint32_t *aFragSpv = nullptr;
    uint32_t aFragSize = 0;
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkPipelineLayout aLayout = VK_NULL_HANDLE;
    VkSampleCountFlagBits aSamples = VK_SAMPLE_COUNT_1_BIT;
};
typedef VkPipeline (*fnCloudCubePipeCreate)(const sCloudCubePipeReq &req, void *user);

struct sCloudCubeDraw {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    sUboBuf aUbo;                          // V0 原语：4240 B host-visible UBO
    VkDescriptorSet aSet = VK_NULL_HANDLE;
};

// 惰性创建全部资源（布局/UBO/描述符集/管线回调）；失败回滚。已建则直接 true。
bool cloudCubeCreate(sCloudCubeDraw *st, VkDevice device, VkPhysicalDevice physical,
                     VkDescriptorPool pool, VkRenderPass renderPass,
                     VkSampleCountFlagBits samples, fnCloudCubePipeCreate createPipe, void *user);
// 填 UBO + 动态视口/裁剪 + 绑定 + draw(36, count)；count 越界/空指针返回 false。
bool cloudCubeDraw(sCloudCubeDraw *st, VkCommandBuffer cb, const sCloudCubeParamsRaw &params,
                   uint32_t width, uint32_t height);
void cloudCubeDestroy(sCloudCubeDraw *st);

} // namespace GNg

#endif // GN_VK_CLOUD_CUBE_DRAW_H
