// vkSsgi.cpp — V1 SSGI 核心（move-only 自根层 vkSsgi.cpp；资源/时域状态所有权迁入 sSsgi）。
// G4：半分辨率 raw → 5×5 单帧双边；P3：时域累积（重投影 + 历史 ping-pong + copy→固定 denoised）。
#include "vkSsgi.h"
#include "vkMemUtil.h"  // V0：内存类型/缓冲创建
#include "vkSpvUtil.h"  // V0：SPIR-V 读取

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

const VkFormat SSGI_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;

void halfExtent(const sSsgi *st, uint32_t *width, uint32_t *height) {
    *width = st->aFullWidth / 2u;
    *height = st->aFullHeight / 2u;
    if(*width < 1u) *width = 1u;
    if(*height < 1u) *height = 1u;
}

bool createSsgiImage(sSsgi *st, VkImage *image, VkDeviceMemory *memory, VkImageView *view,
                     VkImageUsageFlags extraUsage = 0) {
    uint32_t width = 0, height = 0;
    halfExtent(st, &width, &height);
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {width, height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.format = SSGI_FORMAT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | extraUsage;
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
    vi.format = SSGI_FORMAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    return vkCreateImageView(st->aDevice, &vi, 0, view) == VK_SUCCESS;
}

bool createSsgiRenderPass(sSsgi *st, VkRenderPass *renderPass) {
    VkAttachmentDescription ad = {};
    ad.format = SSGI_FORMAT;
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

bool createSsgiFramebuffer(sSsgi *st, VkRenderPass renderPass, VkImageView view, VkFramebuffer *fb) {
    uint32_t width = 0, height = 0;
    halfExtent(st, &width, &height);
    VkFramebufferCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = renderPass;
    fci.attachmentCount = 1;
    fci.pAttachments = &view;
    fci.width = width;
    fci.height = height;
    fci.layers = 1;
    return vkCreateFramebuffer(st->aDevice, &fci, 0, fb) == VK_SUCCESS;
}

bool createSsgiPipeline(sSsgi *st, VkRenderPass renderPass, VkPipelineLayout layout,
                        const char *fragPath, VkPipeline *pipeline) {
    std::vector<uint32_t> vertSpv, fragSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_deferred_light.vert.spv", &vertSpv) ||
       !vkLoadSpvFile(fragPath, &fragSpv)) {
        fprintf(stderr, "[GN_Vk] SSGI 缺少 SPIR-V：%s\n", fragPath);
        return false;
    }
    uint32_t width = 0, height = 0;
    halfExtent(st, &width, &height);
    sSsgiPipeReq req;
    req.aVertSpv = vertSpv.data();
    req.aVertSize = (uint32_t)(vertSpv.size() * sizeof(uint32_t));
    req.aFragSpv = fragSpv.data();
    req.aFragSize = (uint32_t)(fragSpv.size() * sizeof(uint32_t));
    req.aRenderPass = renderPass;
    req.aLayout = layout;
    req.aWidth = width;
    req.aHeight = height;
    *pipeline = st->aCreatePipe(req, st->aPipeUser);
    return *pipeline != VK_NULL_HANDLE;
}

// 描述符写入：SSGI set 引用 G-Buffer normal/depth/albedo + GI/Light UBO；denoise set 引用 raw/depth/normal。
// （延迟 binding13=denoised 的合成接线在绑定层。）
void writeSsgiDescriptors(sSsgi *st, const sSsgiInputs &in) {
    if(!st->aDescriptorSet || !st->aDenoiseDescriptorSet) return;
    VkDescriptorBufferInfo ubo = {st->aUboBuffer, 0, st->aUboSize};
    VkDescriptorBufferInfo giUbo = {in.aGiUbo, 0, in.aGiUboSize};
    VkDescriptorBufferInfo lightUbo = {in.aLightUbo, 0, in.aLightUboSize};
    // G-Buffer 是全分辨率、SSGI 是半分辨率：深度/法线/albedo 必须 NEAREST，
    // 否则半分辨率像素会跨物体边界线性混合深度，产生假命中/漏光。
    VkDescriptorImageInfo normal = {st->aNearestSampler, in.aNormalView,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo depth = {st->aNearestSampler, in.aDepthView,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo albedo = {st->aNearestSampler, in.aAlbedoView,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo raw = {st->aSampler, st->aRawView,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[9] = {};
    for(int i = 0; i < 9; i++) w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    const VkDescriptorSet ssgiSet = st->aDescriptorSet;
    const VkDescriptorSet denoiseSet = st->aDenoiseDescriptorSet;
    w[0].dstSet = ssgiSet;
    w[0].dstBinding = 0;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[0].descriptorCount = 1;
    w[0].pBufferInfo = &ubo;
    w[1].dstSet = ssgiSet;
    w[1].dstBinding = 1;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].descriptorCount = 1;
    w[1].pImageInfo = &normal;
    w[2].dstSet = ssgiSet;
    w[2].dstBinding = 2;
    w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[2].descriptorCount = 1;
    w[2].pImageInfo = &depth;
    w[3].dstSet = ssgiSet;
    w[3].dstBinding = 3;
    w[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[3].descriptorCount = 1;
    w[3].pImageInfo = &albedo;
    w[4].dstSet = ssgiSet;
    w[4].dstBinding = 4;
    w[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[4].descriptorCount = 1;
    w[4].pBufferInfo = &giUbo;
    // 5 = LightUBO：SSGI 命中点的直接光（读 8 光源 + ambient + count 前缀）。
    w[5].dstSet = ssgiSet;
    w[5].dstBinding = 5;
    w[5].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[5].descriptorCount = 1;
    w[5].pBufferInfo = &lightUbo;
    w[6].dstSet = denoiseSet;
    w[6].dstBinding = 0;
    w[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[6].descriptorCount = 1;
    w[6].pImageInfo = &raw;
    w[7].dstSet = denoiseSet;
    w[7].dstBinding = 1;
    w[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[7].descriptorCount = 1;
    w[7].pImageInfo = &depth;
    w[8].dstSet = denoiseSet;
    w[8].dstBinding = 2;
    w[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[8].descriptorCount = 1;
    w[8].pImageInfo = &normal;
    vkUpdateDescriptorSets(st->aDevice, 9, w, 0, 0);
}

bool createSsgiLayouts(sSsgi *st) {
    VkDescriptorSetLayoutBinding ssgiBindings[6] = {};
    ssgiBindings[0].binding = 0;
    ssgiBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ssgiBindings[0].descriptorCount = 1;
    ssgiBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for(int i = 1; i <= 3; i++) {
        ssgiBindings[i].binding = (uint32_t)i;
        ssgiBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ssgiBindings[i].descriptorCount = 1;
        ssgiBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    ssgiBindings[4].binding = 4;
    ssgiBindings[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ssgiBindings[4].descriptorCount = 1;
    ssgiBindings[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    ssgiBindings[5].binding = 5;
    ssgiBindings[5].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ssgiBindings[5].descriptorCount = 1;
    ssgiBindings[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo slci{}; slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 6;
    slci.pBindings = ssgiBindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &slci, 0, &st->aDescriptorLayout) != VK_SUCCESS)
        return false;
    VkDescriptorSetLayoutBinding denoiseBindings[3] = {};
    for(int i = 0; i < 3; i++) {
        denoiseBindings[i].binding = (uint32_t)i;
        denoiseBindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        denoiseBindings[i].descriptorCount = 1;
        denoiseBindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    slci.bindingCount = 3;
    slci.pBindings = denoiseBindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &slci, 0, &st->aDenoiseDescriptorLayout) != VK_SUCCESS)
        return false;
    VkPipelineLayoutCreateInfo pl{}; pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &st->aDescriptorLayout;
    if(vkCreatePipelineLayout(st->aDevice, &pl, 0, &st->aPipelineLayout) != VK_SUCCESS)
        return false;
    pl.pSetLayouts = &st->aDenoiseDescriptorLayout;
    if(vkCreatePipelineLayout(st->aDevice, &pl, 0, &st->aDenoisePipelineLayout) != VK_SUCCESS)
        return false;
    VkDescriptorSetAllocateInfo dai{}; dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = st->aPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &st->aDescriptorLayout;
    if(vkAllocateDescriptorSets(st->aDevice, &dai, &st->aDescriptorSet) != VK_SUCCESS)
        return false;
    dai.pSetLayouts = &st->aDenoiseDescriptorLayout;
    return vkAllocateDescriptorSets(st->aDevice, &dai, &st->aDenoiseDescriptorSet) == VK_SUCCESS;
}

bool createSsgiSamplerWithFilter(sSsgi *st, VkFilter filter, VkSampler *out) {
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = filter;
    sci.minFilter = filter;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(st->aDevice, &sci, 0, out) == VK_SUCCESS;
}

bool createSsgiSampler(sSsgi *st) {
    if(!createSsgiSamplerWithFilter(st, VK_FILTER_LINEAR, &st->aSampler)) return false;
    return createSsgiSamplerWithFilter(st, VK_FILTER_NEAREST, &st->aNearestSampler);
}

bool createSsgiUbo(sSsgi *st, const void *defaultUbo) {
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

// P3：写时域描述符（init 与 resize 共用）：set[cur] 的 binding3 = history[1-cur]。
void writeSsgiTemporalDescriptors(sSsgi *st, const sSsgiInputs &in) {
    if(!st->aTemporalDescriptorSet[0] || !st->aTemporalDescriptorSet[1]) return;
    VkDescriptorBufferInfo ubo = {st->aUboBuffer, 0, st->aUboSize};
    VkDescriptorImageInfo raw = {st->aSampler, st->aRawView,
                                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo depth = {st->aNearestSampler, in.aDepthView,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo normal = {st->aNearestSampler, in.aNormalView,
                                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for(int cur = 0; cur < 2; ++cur) {
        VkDescriptorImageInfo hist = {st->aSampler, st->aHistoryView[1 - cur],
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[5] = {};
        const VkDescriptorImageInfo *imgs[4] = {&raw, &depth, &normal, &hist};
        for(int i = 0; i < 4; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = st->aTemporalDescriptorSet[cur];
            w[i].dstBinding = (uint32_t)i;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[i].descriptorCount = 1;
            w[i].pImageInfo = imgs[i];
        }
        w[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[4].dstSet = st->aTemporalDescriptorSet[cur];
        w[4].dstBinding = 4;
        w[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w[4].descriptorCount = 1;
        w[4].pBufferInfo = &ubo;
        vkUpdateDescriptorSets(st->aDevice, 5, w, 0, 0);
    }
}

// P3：时域 SSGI 管线（5 binding：raw/depth/normal/history/ubo + 72B push constant）。
bool createSsgiTemporal(sSsgi *st, const sSsgiInputs &in) {
    VkDescriptorSetLayoutBinding b[5] = {};
    for(int i = 0; i < 4; ++i) {
        b[i].binding = (uint32_t)i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    b[4].binding = 4;
    b[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[4].descriptorCount = 1;
    b[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo slci{}; slci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    slci.bindingCount = 5;
    slci.pBindings = b;
    if(vkCreateDescriptorSetLayout(st->aDevice, &slci, 0, &st->aTemporalDescriptorLayout) != VK_SUCCESS)
        return false;
    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = 72; // mat4 prevViewProj(64) + historyValid(4) + blend(4)
    VkPipelineLayoutCreateInfo pl{}; pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &st->aTemporalDescriptorLayout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pcr;
    if(vkCreatePipelineLayout(st->aDevice, &pl, 0, &st->aTemporalPipelineLayout) != VK_SUCCESS)
        return false;
    if(!createSsgiPipeline(st, st->aDenoiseRenderPass, st->aTemporalPipelineLayout,
                           "assets/shaders/gn3d_ssgi_temporal.frag.spv", &st->aTemporalPipeline))
        return false;
    VkDescriptorSetAllocateInfo dai{}; dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = st->aPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &st->aTemporalDescriptorLayout;
    for(int cur = 0; cur < 2; ++cur) {
        if(vkAllocateDescriptorSets(st->aDevice, &dai, &st->aTemporalDescriptorSet[cur]) != VK_SUCCESS)
            return false;
    }
    writeSsgiTemporalDescriptors(st, in);
    return true;
}

void destroySsgiTargets(sSsgi *st) {
    if(st->aFramebuffer) vkDestroyFramebuffer(st->aDevice, st->aFramebuffer, 0);
    if(st->aDenoiseFramebuffer) vkDestroyFramebuffer(st->aDevice, st->aDenoiseFramebuffer, 0);
    if(st->aRawView) vkDestroyImageView(st->aDevice, st->aRawView, 0);
    if(st->aDenoisedView) vkDestroyImageView(st->aDevice, st->aDenoisedView, 0);
    if(st->aRawImage) vkDestroyImage(st->aDevice, st->aRawImage, 0);
    if(st->aDenoisedImage) vkDestroyImage(st->aDevice, st->aDenoisedImage, 0);
    if(st->aRawMemory) vkFreeMemory(st->aDevice, st->aRawMemory, 0);
    if(st->aDenoisedMemory) vkFreeMemory(st->aDevice, st->aDenoisedMemory, 0);
    for(int i = 0; i < 2; ++i) {
        if(st->aHistoryFramebuffer[i]) vkDestroyFramebuffer(st->aDevice, st->aHistoryFramebuffer[i], 0);
        if(st->aHistoryView[i]) vkDestroyImageView(st->aDevice, st->aHistoryView[i], 0);
        if(st->aHistoryImage[i]) vkDestroyImage(st->aDevice, st->aHistoryImage[i], 0);
        if(st->aHistoryMemory[i]) vkFreeMemory(st->aDevice, st->aHistoryMemory[i], 0);
        st->aHistoryFramebuffer[i] = VK_NULL_HANDLE;
        st->aHistoryView[i] = VK_NULL_HANDLE;
        st->aHistoryImage[i] = VK_NULL_HANDLE;
        st->aHistoryMemory[i] = VK_NULL_HANDLE;
    }
    st->aFramebuffer = VK_NULL_HANDLE;
    st->aDenoiseFramebuffer = VK_NULL_HANDLE;
    st->aRawView = VK_NULL_HANDLE;
    st->aDenoisedView = VK_NULL_HANDLE;
    st->aRawImage = VK_NULL_HANDLE;
    st->aDenoisedImage = VK_NULL_HANDLE;
    st->aRawMemory = VK_NULL_HANDLE;
    st->aDenoisedMemory = VK_NULL_HANDLE;
}

bool createSsgiTargets(sSsgi *st) {
    if(!createSsgiImage(st, &st->aRawImage, &st->aRawMemory, &st->aRawView) ||
       !createSsgiImage(st, &st->aDenoisedImage, &st->aDenoisedMemory,
                        &st->aDenoisedView, VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
       !createSsgiFramebuffer(st, st->aRenderPass, st->aRawView, &st->aFramebuffer) ||
       !createSsgiFramebuffer(st, st->aDenoiseRenderPass, st->aDenoisedView,
                              &st->aDenoiseFramebuffer)) {
        return false;
    }
    // P3：时域 ping-pong history（TRANSFER_SRC 供 copy 到固定 denoised）。
    for(int i = 0; i < 2; ++i) {
        if(!createSsgiImage(st, &st->aHistoryImage[i], &st->aHistoryMemory[i],
                            &st->aHistoryView[i], VK_IMAGE_USAGE_TRANSFER_SRC_BIT) ||
           !createSsgiFramebuffer(st, st->aDenoiseRenderPass, st->aHistoryView[i],
                                  &st->aHistoryFramebuffer[i])) {
            return false;
        }
    }
    return true;
}

} // namespace

void ssgiInit(sSsgi *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
              uint32_t fullWidth, uint32_t fullHeight, uint32_t uboSize, const void *defaultUbo,
              const sSsgiInputs &inputs, fnSsgiPipeCreate createPipe, void *user) {
    if(!st || device == VK_NULL_HANDLE || !createPipe) return;
    if(st->aRawImage != VK_NULL_HANDLE) return; // 幂等
    st->aDevice = device;
    st->aPhysical = physical;
    st->aPool = pool;
    st->aFullWidth = fullWidth;
    st->aFullHeight = fullHeight;
    st->aUboSize = uboSize;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    if(!createSsgiRenderPass(st, &st->aRenderPass) ||
       !createSsgiRenderPass(st, &st->aDenoiseRenderPass) || !createSsgiSampler(st) ||
       !createSsgiUbo(st, defaultUbo) || !createSsgiTargets(st) || !createSsgiLayouts(st)) {
        fprintf(stderr, "[GN_Vk] 警告: SSGI 资源初始化失败（G4）\n");
        return;
    }
    if(!createSsgiPipeline(st, st->aRenderPass, st->aPipelineLayout,
                           "assets/shaders/gn3d_ssgi.frag.spv", &st->aPipeline) ||
       !createSsgiPipeline(st, st->aDenoiseRenderPass, st->aDenoisePipelineLayout,
                           "assets/shaders/gn3d_ssgi_denoise.frag.spv", &st->aDenoisePipeline)) {
        fprintf(stderr, "[GN_Vk] 警告: SSGI 管线不可用（G4）\n");
        return;
    }
    if(!createSsgiTemporal(st, inputs))
        fprintf(stderr, "[GN_Vk] 警告: SSGI 时域管线不可用（P3，降级单帧）\n");
    writeSsgiDescriptors(st, inputs);
}

void ssgiDestroy(sSsgi *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    destroySsgiTargets(st);
    if(st->aRenderPass) vkDestroyRenderPass(st->aDevice, st->aRenderPass, 0);
    if(st->aDenoiseRenderPass) vkDestroyRenderPass(st->aDevice, st->aDenoiseRenderPass, 0);
    st->aPipeline = VK_NULL_HANDLE;      // 归引擎管线缓存
    st->aDenoisePipeline = VK_NULL_HANDLE;
    if(st->aPipelineLayout) vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, 0);
    if(st->aDenoisePipelineLayout)
        vkDestroyPipelineLayout(st->aDevice, st->aDenoisePipelineLayout, 0);
    if(st->aDescriptorLayout) vkDestroyDescriptorSetLayout(st->aDevice, st->aDescriptorLayout, 0);
    if(st->aDenoiseDescriptorLayout)
        vkDestroyDescriptorSetLayout(st->aDevice, st->aDenoiseDescriptorLayout, 0);
    st->aTemporalPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
    if(st->aTemporalPipelineLayout)
        vkDestroyPipelineLayout(st->aDevice, st->aTemporalPipelineLayout, 0);
    if(st->aTemporalDescriptorLayout)
        vkDestroyDescriptorSetLayout(st->aDevice, st->aTemporalDescriptorLayout, 0);
    st->aTemporalPipelineLayout = VK_NULL_HANDLE;
    st->aTemporalDescriptorLayout = VK_NULL_HANDLE;
    st->aTemporalDescriptorSet[0] = VK_NULL_HANDLE;
    st->aTemporalDescriptorSet[1] = VK_NULL_HANDLE;
    st->aHasPrev = false;
    st->aParity = 0;
    if(st->aUboBuffer) vkDestroyBuffer(st->aDevice, st->aUboBuffer, 0);
    if(st->aUboMemory) vkFreeMemory(st->aDevice, st->aUboMemory, 0);
    if(st->aSampler) vkDestroySampler(st->aDevice, st->aSampler, 0);
    if(st->aNearestSampler) vkDestroySampler(st->aDevice, st->aNearestSampler, 0);
    st->aRenderPass = VK_NULL_HANDLE;
    st->aDenoiseRenderPass = VK_NULL_HANDLE;
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aDenoisePipelineLayout = VK_NULL_HANDLE;
    st->aDescriptorLayout = VK_NULL_HANDLE;
    st->aDescriptorSet = VK_NULL_HANDLE;
    st->aDenoiseDescriptorLayout = VK_NULL_HANDLE;
    st->aDenoiseDescriptorSet = VK_NULL_HANDLE;
    st->aUboBuffer = VK_NULL_HANDLE;
    st->aUboMemory = VK_NULL_HANDLE;
    st->aSampler = VK_NULL_HANDLE;
    st->aNearestSampler = VK_NULL_HANDLE;
}

void ssgiRecreateTargets(sSsgi *st, uint32_t fullWidth, uint32_t fullHeight,
                         const sSsgiInputs &inputs) {
    if(!st || st->aRawImage == VK_NULL_HANDLE) return;
    st->aFullWidth = fullWidth;
    st->aFullHeight = fullHeight;
    destroySsgiTargets(st);
    if(!createSsgiTargets(st)) {
        fprintf(stderr, "[GN_Vk] 警告: SSGI 目标 resize 重建失败（G4）\n");
        return;
    }
    createSsgiPipeline(st, st->aRenderPass, st->aPipelineLayout,
                       "assets/shaders/gn3d_ssgi.frag.spv", &st->aPipeline);
    createSsgiPipeline(st, st->aDenoiseRenderPass, st->aDenoisePipelineLayout,
                       "assets/shaders/gn3d_ssgi_denoise.frag.spv", &st->aDenoisePipeline);
    createSsgiPipeline(st, st->aDenoiseRenderPass, st->aTemporalPipelineLayout,
                       "assets/shaders/gn3d_ssgi_temporal.frag.spv", &st->aTemporalPipeline);
    writeSsgiDescriptors(st, inputs);
    writeSsgiTemporalDescriptors(st, inputs);
    st->aHasPrev = false; // resize 后历史失效
}

void ssgiUpdateUniforms(sSsgi *st, const float viewProj[16], const float invViewProj[16],
                        uint32_t screenOffset) {
    if(!st || st->aUboMemory == VK_NULL_HANDLE) return;
    uint32_t halfWidth = 0, halfHeight = 0;
    halfExtent(st, &halfWidth, &halfHeight);
    void *mapped = nullptr;
    vkMapMemory(st->aDevice, st->aUboMemory, 0, st->aUboSize, 0, &mapped);
    if(mapped) {
        memcpy(mapped, viewProj, sizeof(float) * 16);
        memcpy((char *)mapped + 64, invViewProj, sizeof(float) * 16);
        float screen[4] = {1.0f / (float)st->aFullWidth,
                           1.0f / (float)st->aFullHeight,
                           (float)halfWidth, (float)halfHeight};
        memcpy((char *)mapped + screenOffset, screen, sizeof(screen));
        vkUnmapMemory(st->aDevice, st->aUboMemory);
    }
}

void ssgiSetEnabled(sSsgi *st, float strength, uint32_t paramsOffset) {
    if(!st || st->aUboMemory == VK_NULL_HANDLE) return;
    const float enabled = (strength > 0.0f) ? 1.0f : 0.0f;
    void *mapped = nullptr;
    vkMapMemory(st->aDevice, st->aUboMemory, 0, st->aUboSize, 0, &mapped);
    if(mapped) {
        memcpy((char *)mapped + paramsOffset, &enabled, sizeof(float));
        vkUnmapMemory(st->aDevice, st->aUboMemory);
    }
}

void ssgiSetTemporal(sSsgi *st, bool enabled) {
    if(!st) return;
    st->aTemporalEnabled = enabled && st->aTemporalPipeline != VK_NULL_HANDLE;
    st->aHasPrev = false;
    st->aParity = 0;
}

bool ssgiTemporalActive(const sSsgi *st) { return st && st->aTemporalEnabled; }

void ssgiRecord(sSsgi *st, VkCommandBuffer cb, const float curViewProj[16]) {
    if(!st || cb == VK_NULL_HANDLE) return;
    const VkClearValue clearValue = {{{0.0f, 0.0f, 0.0f, 0.0f}}};
    uint32_t width = 0, height = 0;
    halfExtent(st, &width, &height);
    VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = st->aRenderPass;
    rpi.framebuffer = st->aFramebuffer;
    rpi.renderArea = {{0, 0}, {width, height}};
    rpi.clearValueCount = 1;
    rpi.pClearValues = &clearValue;
    vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipelineLayout, 0, 1,
                            &st->aDescriptorSet, 0, nullptr);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRenderPass(cb);
    const bool temporal = st->aTemporalEnabled &&
                          st->aTemporalPipeline != VK_NULL_HANDLE &&
                          st->aHistoryFramebuffer[0] != VK_NULL_HANDLE;
    rpi.renderPass = st->aDenoiseRenderPass;
    if(temporal) {
        const int cur = st->aParity;
        rpi.framebuffer = st->aHistoryFramebuffer[cur];
        vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aTemporalPipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                st->aTemporalPipelineLayout, 0, 1,
                                &st->aTemporalDescriptorSet[cur], 0, nullptr);
        struct { float prevViewProj[16]; float historyValid; float blend; } pc;
        memcpy(pc.prevViewProj, st->aPrevViewProj, sizeof(float) * 16);
        pc.historyValid = st->aHasPrev ? 1.0f : 0.0f;
        pc.blend = 0.8f;
        vkCmdPushConstants(cb, st->aTemporalPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pc), &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
        // copy history[cur] → 固定 denoised（延迟 binding 13 不变，避免每帧改描述符）。
        VkImageMemoryBarrier pre[2] = {};
        pre[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        pre[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        pre[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        pre[0].oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        pre[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        pre[0].image = st->aHistoryImage[cur];
        pre[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        pre[1] = pre[0];
        pre[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        pre[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        pre[1].oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        pre[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        pre[1].image = st->aDenoisedImage;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, pre);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {width, height, 1};
        vkCmdCopyImage(cb, st->aHistoryImage[cur], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       st->aDenoisedImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        VkImageMemoryBarrier post[2] = {};
        post[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        post[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        post[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        post[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        post[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        post[0].image = st->aHistoryImage[cur];
        post[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        post[1] = post[0];
        post[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        post[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        post[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        post[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        post[1].image = st->aDenoisedImage;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 2,
                             post);
        memcpy(st->aPrevViewProj, curViewProj, sizeof(float) * 16);
        st->aHasPrev = true;
        st->aParity ^= 1;
    } else {
        rpi.framebuffer = st->aDenoiseFramebuffer;
        vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aDenoisePipeline);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aDenoisePipelineLayout,
                                0, 1, &st->aDenoiseDescriptorSet, 0, nullptr);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
    }
}

bool ssgiReady(const sSsgi *st) { return st && st->aPipeline != VK_NULL_HANDLE; }
VkImageView ssgiDenoisedView(const sSsgi *st) { return st ? st->aDenoisedView : VK_NULL_HANDLE; }
VkSampler ssgiSampler(const sSsgi *st) { return st ? st->aSampler : VK_NULL_HANDLE; }
VkSampler ssgiNearestSampler(const sSsgi *st) { return st ? st->aNearestSampler : VK_NULL_HANDLE; }
VkDescriptorSet ssgiDescriptorSet(const sSsgi *st) { return st ? st->aDescriptorSet : VK_NULL_HANDLE; }

} // namespace GNg
