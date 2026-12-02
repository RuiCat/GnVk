// vkSsao.h — V1 只依赖 vk 层：SSAO 资源与 pass 核心（R8 raw/blur 目标 + 全屏三角形）。
// VK_LAYER_SPLIT B3-5：自根层 vkSsao.cpp 参数化，21 个 ssao* 资源从引擎全局上下文迁入本 struct。
// 引擎耦合反转为入参：设备/池/尺寸、G-Buffer normal/depth 视图、UBO 尺寸与默认字节
// （不认 sSSAO_UBO/giParams.h）、viewProj/invViewProj 裸 float（逆矩阵由绑定层算）、
// 图形管线创建回调。GI UBO 启用位读取与延迟 binding12 接线留根层 vkSsaoBinding.cpp。
#ifndef GN_VK_SSAO_H
#define GN_VK_SSAO_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

struct sSsaoPipeReq {
    const uint32_t *aVertSpv = nullptr;
    uint32_t aVertSize = 0;
    const uint32_t *aFragSpv = nullptr;
    uint32_t aFragSize = 0;
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkPipelineLayout aLayout = VK_NULL_HANDLE;
    uint32_t aWidth = 0;
    uint32_t aHeight = 0;
};
typedef VkPipeline (*fnSsaoPipeCreate)(const sSsaoPipeReq &req, void *user);

struct sSsao {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    uint32_t aWidth = 0, aHeight = 0;
    VkImage aRawImage = VK_NULL_HANDLE, aBlurImage = VK_NULL_HANDLE;
    VkDeviceMemory aRawMemory = VK_NULL_HANDLE, aBlurMemory = VK_NULL_HANDLE;
    VkImageView aRawView = VK_NULL_HANDLE, aBlurView = VK_NULL_HANDLE;
    VkSampler aSampler = VK_NULL_HANDLE;
    VkRenderPass aRenderPass = VK_NULL_HANDLE, aBlurRenderPass = VK_NULL_HANDLE;
    VkFramebuffer aFramebuffer = VK_NULL_HANDLE, aBlurFramebuffer = VK_NULL_HANDLE;
    VkDescriptorSetLayout aDescriptorLayout = VK_NULL_HANDLE, aBlurDescriptorLayout = VK_NULL_HANDLE;
    VkDescriptorSet aDescriptorSet = VK_NULL_HANDLE, aBlurDescriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE, aBlurPipelineLayout = VK_NULL_HANDLE;
    VkPipeline aPipeline = VK_NULL_HANDLE, aBlurPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    VkBuffer aUboBuffer = VK_NULL_HANDLE;
    VkDeviceMemory aUboMemory = VK_NULL_HANDLE;
    uint32_t aUboSize = 0;
    fnSsaoPipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

// 创建全部资源并写自身描述符（normal/depth 视图为 G-Buffer 输入）；幂等（已建目标直接返回）。
// 失败语义与原实现一致：打印警告、保留已建部分，shutdown 时统一销毁。
void ssaoInit(sSsao *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
              uint32_t width, uint32_t height, uint32_t uboSize, const void *defaultUbo,
              VkImageView normalView, VkImageView depthView, fnSsaoPipeCreate createPipe, void *user);
void ssaoDestroy(sSsao *st);
// resize：重建尺寸相关目标/管线并重写自身描述符（未初始化时直接返回）。
void ssaoRecreateTargets(sSsao *st, uint32_t width, uint32_t height,
                         VkImageView normalView, VkImageView depthView);
// 写 UBO 前 128 B：viewProj@0 / invViewProj@64（其余默认值在 init 时写入）。
void ssaoUpdateUniforms(sSsao *st, const float viewProj[16], const float invViewProj[16]);
void ssaoRecord(sSsao *st, VkCommandBuffer cb);
bool ssaoReady(const sSsao *st);
VkImageView ssaoBlurView(const sSsao *st);
VkSampler ssaoSampler(const sSsao *st);
VkDescriptorSet ssaoDescriptorSet(const sSsao *st);

} // namespace GNg

#endif // GN_VK_SSAO_H
