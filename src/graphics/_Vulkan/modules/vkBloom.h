// vkBloom.h — V1 只依赖 vk 层：HDR Bloom mip 链（13-tap 下采样 + 9-tap tent 上采样）。
// VK_LAYER_SPLIT B3 试点：自根层 vkBloom.cpp 参数化而来。
// 引擎耦合点全部反转为入参：设备/物理设备/描述符池、HDR 输入视图、尺寸、
// POST 参数（threshold/knee/exposure 裸 float）、**管线创建回调**（核心不认引擎
// sPIPELINE_DESC/管线缓存；绑定层把请求翻译成引擎契约并走 aPipelineCache，行为零变化）。
// 引擎全局 API（init3DBloom 等）见根层 vkBloomBinding.cpp。
#ifndef GN_VK_BLOOM_H
#define GN_VK_BLOOM_H

#include <vulkan/vulkan.h>
#include <cstdint>

namespace GNg {

const uint32_t BLOOM_MIP_COUNT = 5; // 半分辨率再逐级减半

struct sBloomLevel {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFramebuffer downFb = VK_NULL_HANDLE;
    VkFramebuffer upFb = VK_NULL_HANDLE;
    VkExtent2D extent = {0, 0};
};

// vk-纯管线请求：核心只描述「要什么样的管线」，不认引擎契约。
struct sBloomPipeReq {
    const uint32_t *aVertSpv = nullptr;
    uint32_t aVertSize = 0; // 字节
    const uint32_t *aFragSpv = nullptr;
    uint32_t aFragSize = 0; // 字节
    VkRenderPass aRenderPass = VK_NULL_HANDLE;
    VkPipelineLayout aLayout = VK_NULL_HANDLE;
    bool aAdditiveBlend = false;
    VkViewport aViewport{};
    VkRect2D aScissor{};
};
// 管线创建回调（绑定层提供；返回 VK_NULL_HANDLE 表示失败）。
typedef VkPipeline (*fnBloomPipeCreate)(const sBloomPipeReq &req, void *user);

struct sBloom {
    VkDevice aDevice = VK_NULL_HANDLE;
    VkPhysicalDevice aPhysical = VK_NULL_HANDLE;
    VkDescriptorPool aPool = VK_NULL_HANDLE;
    sBloomLevel aLevels[BLOOM_MIP_COUNT];
    VkSampler aSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout aSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout aPipelineLayout = VK_NULL_HANDLE;
    VkRenderPass aDownPass = VK_NULL_HANDLE;
    VkRenderPass aUpPass = VK_NULL_HANDLE;
    VkDescriptorSet aDownSets[BLOOM_MIP_COUNT] = {};
    VkDescriptorSet aUpSets[BLOOM_MIP_COUNT] = {};
    VkPipeline aDownPipe[BLOOM_MIP_COUNT] = {};
    VkPipeline aUpPipe[BLOOM_MIP_COUNT] = {};
    bool aSetsAllocated = false;
    bool aReady = false;
    fnBloomPipeCreate aCreatePipe = nullptr;
    void *aPipeUser = nullptr;
};

// 创建 pass/layout/sampler/描述符集（不建 mip 目标）；重复调用（已建 pass）返回 true。
bool bloomInit(sBloom *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
               fnBloomPipeCreate createPipe, void *user);
// 销毁目标/pass/layout/sampler（描述符集随引擎池生命周期，与原实现一致不单独释放）。
void bloomDestroy(sBloom *st);
// 按新尺寸重建 mip 图/fb/描述符/管线；hdrView 为 down0 源。成功置 ready。
bool bloomRecreateTargets(sBloom *st, uint32_t width, uint32_t height, VkImageView hdrView);
bool bloomReady(const sBloom *st);
// 录制下采样+上采样趟（必须在 composite 之前、3D/延迟 pass 之外）。
void bloomRecord(VkCommandBuffer cb, const sBloom *st, float threshold, float knee, float exposure);

} // namespace GNg

#endif // GN_VK_BLOOM_H
