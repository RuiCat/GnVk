// vkSsgi.h — V1 只依赖 vk 层：半分辨率 SSGI 核心（raw → 单帧双边 / 时域累积 ping-pong）。
// VK_LAYER_SPLIT B3-6：自根层 vkSsgi.cpp 参数化，34 个 ssgi* 资源/状态字段迁出引擎全局上下文。
// 引擎耦合反转为入参：设备/池/全分辨率尺寸、G-Buffer 三视图 + GI/Light UBO 缓冲（资源句柄包）、
// UBO 尺寸/默认字节/字段偏移（不认 sSSGI_UBO/giParams.h）、viewProj/invViewProj 裸 float、
// 图形管线创建回调。GI 启用位读取、延迟 binding13 接线、逆矩阵留根层 vkSsgiBinding.cpp。
#ifndef GN_VK_SSGI_H
#define GN_VK_SSGI_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

// 外部资源句柄包（G-Buffer 输入 + 引擎 UBO，生命周期归引擎）。
struct sSsgiInputs {
    VkImageView aNormalView = VK_NULL_HANDLE;
    VkImageView aDepthView = VK_NULL_HANDLE;
    VkImageView aAlbedoView = VK_NULL_HANDLE;
    VkBuffer aGiUbo = VK_NULL_HANDLE;
    uint32_t aGiUboSize = 0;
    VkBuffer aLightUbo = VK_NULL_HANDLE;
    uint32_t aLightUboSize = 0;
};

struct sSsgiPipeReq {
    const uint32_t *aVertSpv = nullptr;
    uint32_t aVertSize = 0;
    const uint32_t *aFragSpv = nullptr;
    uint32_t aFragSize = 0;
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkPipelineLayout aLayout = VK_NULL_HANDLE;
    uint32_t aWidth = 0;  // 半分辨率
    uint32_t aHeight = 0;
};
typedef VkPipeline (*fnSsgiPipeCreate)(const sSsgiPipeReq &req, void *user);

struct sSsgi {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    uint32_t aFullWidth = 0, aFullHeight = 0;
    VkImage aRawImage = VK_NULL_HANDLE, aDenoisedImage = VK_NULL_HANDLE;
    VkDeviceMemory aRawMemory = VK_NULL_HANDLE, aDenoisedMemory = VK_NULL_HANDLE;
    VkImageView aRawView = VK_NULL_HANDLE, aDenoisedView = VK_NULL_HANDLE;
    VkImage aHistoryImage[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDeviceMemory aHistoryMemory[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkImageView aHistoryView[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkFramebuffer aHistoryFramebuffer[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkSampler aSampler = VK_NULL_HANDLE;        // LINEAR
    VkSampler aNearestSampler = VK_NULL_HANDLE; // G-Buffer NEAREST
    VkRenderPass aRenderPass = VK_NULL_HANDLE, aDenoiseRenderPass = VK_NULL_HANDLE;
    VkFramebuffer aFramebuffer = VK_NULL_HANDLE, aDenoiseFramebuffer = VK_NULL_HANDLE;
    VkDescriptorSetLayout aDescriptorLayout = VK_NULL_HANDLE, aDenoiseDescriptorLayout = VK_NULL_HANDLE;
    VkDescriptorSet aDescriptorSet = VK_NULL_HANDLE, aDenoiseDescriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE, aDenoisePipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE, aDenoisePipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    VkDescriptorSetLayout aTemporalDescriptorLayout = VK_NULL_HANDLE;
    VkDescriptorSet aTemporalDescriptorSet[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkPipelineLayout aTemporalPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aTemporalPipeline = VK_NULL_HANDLE;
    VkBuffer aUboBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aUboMemory = VK_NULL_HANDLE;
    uint32_t aUboSize = 0;
    float aPrevViewProj[16] = {0};
    bool aHasPrev = false;
    int aParity = 0;
    bool aTemporalEnabled = false;
    fnSsgiPipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

// 创建全部资源（含时域管线，失败降级单帧）并写自身描述符；幂等。
void ssgiInit(sSsgi *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
              uint32_t fullWidth, uint32_t fullHeight, uint32_t uboSize, const void *defaultUbo,
              const sSsgiInputs &inputs, fnSsgiPipeCreate createPipe, void *user);
void ssgiDestroy(sSsgi *st);
// resize：重建目标/管线/描述符，历史失效。
void ssgiRecreateTargets(sSsgi *st, uint32_t fullWidth, uint32_t fullHeight,
                         const sSsgiInputs &inputs);
// 写 UBO：viewProj@0 / invViewProj@64 / screen@screenOffset（1/fullW,1/fullH,halfW,halfH）。
void ssgiUpdateUniforms(sSsgi *st, const float viewProj[16], const float invViewProj[16],
                        uint32_t screenOffset);
// 写开关位（params[0]）：strength>0 → 1，否则 0。
void ssgiSetEnabled(sSsgi *st, float strength, uint32_t paramsOffset);
void ssgiSetTemporal(sSsgi *st, bool enabled);
bool ssgiTemporalActive(const sSsgi *st);
// 录制 raw + (时域 ping-pong + copy→denoised | 单帧双边)；curViewProj 用于时域历史更新。
void ssgiRecord(sSsgi *st, VkCommandBuffer cb, const float curViewProj[16]);
bool ssgiReady(const sSsgi *st);
VkImageView ssgiDenoisedView(const sSsgi *st);
VkSampler ssgiSampler(const sSsgi *st);
VkSampler ssgiNearestSampler(const sSsgi *st);
VkDescriptorSet ssgiDescriptorSet(const sSsgi *st);

} // namespace GNg

#endif // GN_VK_SSGI_H
