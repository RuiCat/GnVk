// vkSsao.cpp — V1 SSAO 核心（move-only 自根层 vkSsao.cpp；资源所有权迁入 sSsao）。
// G2b：世界空间 16 点 SSAO → 4×4 双边模糊 → 延迟合成（合成接线在绑定层）。
#include "vkSsao.h"
#include "vkMemUtil.h"  // V0：内存类型/缓冲创建
#include "vkSpvUtil.h"  // V0：SPIR-V 读取

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

const VkFormat SSAO_FORMAT = VK_FORMAT_R8_UNORM;

// 单张 R8 AO 目标（raw/blur 共用）。
bool createSsaoImage(sSsao *st, VkImage *image, VkDeviceMemory *memory, VkImageView *view) {
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {st->aWidth, st->aHeight, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.format = SSAO_FORMAT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateImage(st->aDevice, &ii, 0, image) != VK_SUCCESS) return false;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(st->aDevice, *image, &mr);
    VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = vkMemFindType(st->aPhysical, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(vkAllocateMemory(st->aDevice, &mai, 0, memory) != VK_SUCCESS) return false;
    vkBindImageMemory(st->aDevice, *image, *memory, 0);
    VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = *image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = SSAO_FORMAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    return vkCreateImageView(st->aDevice, &vi, 0, view) == VK_SUCCESS;
}

// SSAO/blur 共用的单附件 render pass：R8、final=SHADER_READ，含两侧外部依赖。
bool createSsaoRenderPass(sSsao *st, VkRenderPass *renderPass) {
    VkAttachmentDescription ad = {};
    ad.format = SSAO_FORMAT;
    ad.samples = VK_SAMPLE_COUNT_1_BIT;
    ad.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    ad.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ad.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ad.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ar = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ar;
    VkSubpassDependency deps[2] = {};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 1;
    rpi.pAttachments = &ad;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    rpi.dependencyCount = 2;
    rpi.pDependencies = deps;
    return vkCreateRenderPass(st->aDevice, &rpi, 0, renderPass) == VK_SUCCESS;
}

bool createSsaoFramebuffer(sSsao *st, VkRenderPass renderPass, VkImageView view, VkFramebuffer *fb) {
    VkFramebufferCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = renderPass;
    fci.attachmentCount = 1;
    fci.pAttachments = &view;
    fci.width = st->aWidth;
    fci.height = st->aHeight;
    fci.layers = 1;
    return vkCreateFramebuffer(st->aDevice, &fci, 0, fb) == VK_SUCCESS;
}

// 全屏三角形管线（顶点复用 gn3d_deferred_light.vert；固定视口随 resize 重建）。
bool createSsaoPipeline(sSsao *st, VkRenderPass renderPass, VkPipelineLayout layout,
                        const char *fragPath, VkPipeline *pipeline) {
    std::vector<uint32_t> vertSpv, fragSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_deferred_light.vert.spv", &vertSpv) ||
       !vkLoadSpvFile(fragPath, &fragSpv)) {
        fprintf(stderr, "[GN_Vk] SSAO 缺少 SPIR-V：%s\n", fragPath);
        return false;
    }
    sSsaoPipeReq req;
    req.aVertSpv = vertSpv.data();
    req.aVertSize = (uint32_t)(vertSpv.size() * sizeof(uint32_t));
    req.aFragSpv = fragSpv.data();
    req.aFragSize = (uint32_t)(fragSpv.size() * sizeof(uint32_t));
    req.aRenderPass = renderPass;
    req.aLayout = layout;
    req.aWidth = st->aWidth;
    req.aHeight = st->aHeight;
    *pipeline = st->aCreatePipe(req, st->aPipeUser);
    return *pipeline != VK_NULL_HANDLE;
}

// 描述符写入：SSAO set 引用 G-Buffer normal/depth；blur set 再引用 rawAO。
// （延迟 binding12=blurAO 的合成接线在绑定层。）
void writeSsaoDescriptors(sSsao *st, VkImageView normalView, VkImageView depthView) {
    if(!st->aDescriptorSet || !st->aBlurDescriptorSet) return;
    VkDescriptorBufferInfo ubo = {st->aUboBuffer, 0, st->aUboSize};
    VkDescriptorImageInfo normal = {st->aSampler, normalView,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo depth = {st->aSampler, depthView,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo rawAo = {st->aSampler, st->aRawView,
                                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[6] = {};
    for(int i = 0; i < 6; i++) w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    // SSAO set：0=UBO、1=normal、2=depth
    w[0].dstSet = st->aDescriptorSet;
    w[0].dstBinding = 0;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[0].descriptorCount = 1;
    w[0].pBufferInfo = &ubo;
    w[1].dstSet = st->aDescriptorSet;
    w[1].dstBinding = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].descriptorCount = 1;
    w[1].pImageInfo = &normal;
    w[2].dstSet = st->aDescriptorSet;
    w[2].dstBinding = 2;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[2].descriptorCount = 1;
    w[2].pImageInfo = &depth;
    // blur set：0=UBO、1=rawAO、2=depth、3=normal
    w[3].dstSet = st->aBlurDescriptorSet;
    w[3].dstBinding = 0;
    w[3].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[3].descriptorCount = 1;
    w[3].pBufferInfo = &ubo;
    w[4].dstSet = st->aBlurDescriptorSet;
    w[4].dstBinding = 1;
    w[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[4].descriptorCount = 1;
    w[4].pImageInfo = &rawAo;
    w[5].dstSet = st->aBlurDescriptorSet;
    w[5].dstBinding = 2;
    w[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[5].descriptorCount = 1;
    w[5].pImageInfo = &depth;
    vkUpdateDescriptorSets(st->aDevice, 6, w, 0, 0);
    // blur set 的第三个 sampler 单独写（binding 3=normal）
    VkWriteDescriptorSet wn{}; wn.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wn.dstSet = st->aBlurDescriptorSet;
    wn.dstBinding = 3;
    wn.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wn.descriptorCount = 1;
    wn.pImageInfo = &normal;
    vkUpdateDescriptorSets(st->aDevice, 1, &wn, 0, 0);
}

// 销毁尺寸相关资源（image/view/framebuffer）；保留 render pass/布局/描述符集/UBO。
void destroySsaoTargets(sSsao *st) {
    if(st->aFramebuffer) vkDestroyFramebuffer(st->aDevice, st->aFramebuffer, 0);
    if(st->aBlurFramebuffer) vkDestroyFramebuffer(st->aDevice, st->aBlurFramebuffer, 0);
    if(st->aRawView) vkDestroyImageView(st->aDevice, st->aRawView, 0);
    if(st->aBlurView) vkDestroyImageView(st->aDevice, st->aBlurView, 0);
    if(st->aRawImage) vkDestroyImage(st->aDevice, st->aRawImage, 0);
    if(st->aBlurImage) vkDestroyImage(st->aDevice, st->aBlurImage, 0);
    if(st->aRawMemory) vkFreeMemory(st->aDevice, st->aRawMemory, 0);
    if(st->aBlurMemory) vkFreeMemory(st->aDevice, st->aBlurMemory, 0);
    st->aFramebuffer = VK_NULL_HANDLE;
    st->aBlurFramebuffer = VK_NULL_HANDLE;
    st->aRawView = VK_NULL_HANDLE;
    st->aBlurView = VK_NULL_HANDLE;
    st->aRawImage = VK_NULL_HANDLE;
    st->aBlurImage = VK_NULL_HANDLE;
    st->aRawMemory = VK_NULL_HANDLE;
    st->aBlurMemory = VK_NULL_HANDLE;
}

bool createSsaoTargets(sSsao *st) {
    return createSsaoImage(st, &st->aRawImage, &st->aRawMemory, &st->aRawView) &&
           createSsaoImage(st, &st->aBlurImage, &st->aBlurMemory, &st->aBlurView) &&
           createSsaoFramebuffer(st, st->aRenderPass, st->aRawView, &st->aFramebuffer) &&
           createSsaoFramebuffer(st, st->aBlurRenderPass, st->aBlurView, &st->aBlurFramebuffer);
}

bool createSsaoLayouts(sSsao *st) {
    VkDescriptorSetLayoutBinding ssaoBindings[3] = {};
    ssaoBindings[0].binding = 0;
    ssaoBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ssaoBindings[0].descriptorCount = 1;
    ssaoBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for(int i = 1; i <= 2; i++) {
        ssaoBindings[i].binding = (uint32_t)i;
        ssaoBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ssaoBindings[i].descriptorCount = 1;
        ssaoBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo slci{}; slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 3;
    slci.pBindings = ssaoBindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &slci, 0, &st->aDescriptorLayout) != VK_SUCCESS)
        return false;
    VkDescriptorSetLayoutBinding blurBindings[4] = {};
    blurBindings[0].binding = 0;
    blurBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    blurBindings[0].descriptorCount = 1;
    blurBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for(int i = 1; i <= 3; i++) {
        blurBindings[i].binding = (uint32_t)i;
        blurBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        blurBindings[i].descriptorCount = 1;
        blurBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    slci.bindingCount = 4;
    slci.pBindings = blurBindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &slci, 0, &st->aBlurDescriptorLayout) != VK_SUCCESS)
        return false;
    VkPipelineLayoutCreateInfo pl{}; pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &st->aDescriptorLayout;
    if(vkCreatePipelineLayout(st->aDevice, &pl, 0, &st->aPipelineLayout) != VK_SUCCESS)
        return false;
    pl.pSetLayouts = &st->aBlurDescriptorLayout;
    if(vkCreatePipelineLayout(st->aDevice, &pl, 0, &st->aBlurPipelineLayout) != VK_SUCCESS)
        return false;
    VkDescriptorSetAllocateInfo dai{}; dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = st->aPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &st->aDescriptorLayout;
    if(vkAllocateDescriptorSets(st->aDevice, &dai, &st->aDescriptorSet) != VK_SUCCESS)
        return false;
    dai.pSetLayouts = &st->aBlurDescriptorLayout;
    return vkAllocateDescriptorSets(st->aDevice, &dai, &st->aBlurDescriptorSet) == VK_SUCCESS;
}

bool createSsaoSampler(sSsao *st) {
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(st->aDevice, &sci, 0, &st->aSampler) == VK_SUCCESS;
}

bool createSsaoUbo(sSsao *st, const void *defaultUbo) {
    vkMemCreateBuffer(st->aDevice, st->aPhysical, st->aUboSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &st->aUboBuffer, &st->aUboMemory);
    if(st->aUboBuffer == VK_NULL_HANDLE) return false;
    void *mapped = nullptr;
    vkMapMemory(st->aDevice, st->aUboMemory, 0, st->aUboSize, 0, &mapped);
    if(mapped) {
        if(defaultUbo) memcpy(mapped, defaultUbo, st->aUboSize);
        vkUnmapMemory(st->aDevice, st->aUboMemory);
    }
    return true;
}

} // namespace

void ssaoInit(sSsao *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
              uint32_t width, uint32_t height, uint32_t uboSize, const void *defaultUbo,
              VkImageView normalView, VkImageView depthView, fnSsaoPipeCreate createPipe, void *user) {
    if(!st || device == VK_NULL_HANDLE || !createPipe) return;
    if(st->aRawImage != VK_NULL_HANDLE) return; // 幂等
    st->aDevice = device;
    st->aPhysical = physical;
    st->aPool = pool;
    st->aWidth = width;
    st->aHeight = height;
    st->aUboSize = uboSize;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    if(!createSsaoRenderPass(st, &st->aRenderPass) ||
       !createSsaoRenderPass(st, &st->aBlurRenderPass) || !createSsaoSampler(st) ||
       !createSsaoUbo(st, defaultUbo) || !createSsaoTargets(st) || !createSsaoLayouts(st)) {
        fprintf(stderr, "[GN_Vk] 警告: SSAO 资源初始化失败（G2b）\n");
        return;
    }
    if(!createSsaoPipeline(st, st->aRenderPass, st->aPipelineLayout,
                           "assets/shaders/gn3d_ssao.frag.spv", &st->aPipeline) ||
       !createSsaoPipeline(st, st->aBlurRenderPass, st->aBlurPipelineLayout,
                           "assets/shaders/gn3d_ssao_blur.frag.spv", &st->aBlurPipeline)) {
        fprintf(stderr, "[GN_Vk] 警告: SSAO 管线不可用（G2b）\n");
        return;
    }
    writeSsaoDescriptors(st, normalView, depthView);
}

void ssaoDestroy(sSsao *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    destroySsaoTargets(st);
    if(st->aRenderPass) vkDestroyRenderPass(st->aDevice, st->aRenderPass, 0);
    if(st->aBlurRenderPass) vkDestroyRenderPass(st->aDevice, st->aBlurRenderPass, 0);
    st->aPipeline = VK_NULL_HANDLE;     // 归引擎管线缓存
    st->aBlurPipeline = VK_NULL_HANDLE;
    if(st->aPipelineLayout) vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, 0);
    if(st->aBlurPipelineLayout) vkDestroyPipelineLayout(st->aDevice, st->aBlurPipelineLayout, 0);
    if(st->aDescriptorLayout) vkDestroyDescriptorSetLayout(st->aDevice, st->aDescriptorLayout, 0);
    if(st->aBlurDescriptorLayout)
        vkDestroyDescriptorSetLayout(st->aDevice, st->aBlurDescriptorLayout, 0);
    if(st->aUboBuffer) vkDestroyBuffer(st->aDevice, st->aUboBuffer, 0);
    if(st->aUboMemory) vkFreeMemory(st->aDevice, st->aUboMemory, 0);
    if(st->aSampler) vkDestroySampler(st->aDevice, st->aSampler, 0);
    st->aRenderPass = VK_NULL_HANDLE;
    st->aBlurRenderPass = VK_NULL_HANDLE;
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aBlurPipelineLayout = VK_NULL_HANDLE;
    st->aDescriptorLayout = VK_NULL_HANDLE;
    st->aDescriptorSet = VK_NULL_HANDLE;
    st->aBlurDescriptorLayout = VK_NULL_HANDLE;
    st->aBlurDescriptorSet = VK_NULL_HANDLE;
    st->aUboBuffer = VK_NULL_HANDLE;
    st->aUboMemory = VK_NULL_HANDLE;
    st->aSampler = VK_NULL_HANDLE;
}

void ssaoRecreateTargets(sSsao *st, uint32_t width, uint32_t height,
                         VkImageView normalView, VkImageView depthView) {
    if(!st || st->aRawImage == VK_NULL_HANDLE) return; // 初始化失败/未启用
    st->aWidth = width;
    st->aHeight = height;
    destroySsaoTargets(st);
    if(!createSsaoTargets(st)) {
        fprintf(stderr, "[GN_Vk] 警告: SSAO 目标 resize 重建失败（G2b）\n");
        return;
    }
    createSsaoPipeline(st, st->aRenderPass, st->aPipelineLayout,
                       "assets/shaders/gn3d_ssao.frag.spv", &st->aPipeline);
    createSsaoPipeline(st, st->aBlurRenderPass, st->aBlurPipelineLayout,
                       "assets/shaders/gn3d_ssao_blur.frag.spv", &st->aBlurPipeline);
    writeSsaoDescriptors(st, normalView, depthView);
}

void ssaoUpdateUniforms(sSsao *st, const float viewProj[16], const float invViewProj[16]) {
    if(!st || st->aUboMemory == VK_NULL_HANDLE) return;
    void *mapped = nullptr;
    vkMapMemory(st->aDevice, st->aUboMemory, 0, st->aUboSize, 0, &mapped);
    if(mapped) {
        memcpy(mapped, viewProj, sizeof(float) * 16);
        memcpy((char *)mapped + 64, invViewProj, sizeof(float) * 16);
        vkUnmapMemory(st->aDevice, st->aUboMemory);
    }
}

void ssaoRecord(sSsao *st, VkCommandBuffer cb) {
    if(!st || cb == VK_NULL_HANDLE) return;
    const VkClearValue clearValue = {{{1.0f, 1.0f, 1.0f, 1.0f}}}; // R8：1=无遮蔽
    VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = st->aRenderPass;
    rpi.framebuffer = st->aFramebuffer;
    rpi.renderArea = {{0, 0}, {st->aWidth, st->aHeight}};
    rpi.clearValueCount = 1;
    rpi.pClearValues = &clearValue;
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipelineLayout, 0, 1,
                            &st->aDescriptorSet, 0, nullptr);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
    // blur pass 读取 rawAO（其 finalLayout 已由 SSAO pass 的依赖转 SHADER_READ）
    rpi.renderPass = st->aBlurRenderPass;
    rpi.framebuffer = st->aBlurFramebuffer;
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aBlurPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aBlurPipelineLayout, 0, 1,
                            &st->aBlurDescriptorSet, 0, nullptr);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
}

bool ssaoReady(const sSsao *st) { return st && st->aPipeline != VK_NULL_HANDLE; }
VkImageView ssaoBlurView(const sSsao *st) { return st ? st->aBlurView : VK_NULL_HANDLE; }
VkSampler ssaoSampler(const sSsao *st) { return st ? st->aSampler : VK_NULL_HANDLE; }
VkDescriptorSet ssaoDescriptorSet(const sSsao *st) { return st ? st->aDescriptorSet : VK_NULL_HANDLE; }

} // namespace GNg
