// vkBloom.cpp — V1 Bloom mip 链核心（move-only 自根层同名文件；引擎耦合反转为入参）。
// 流程：首级 HDR→半分辨率乘曝光+软阈值；逐级 13-tap 下采样；9-tap tent 加法上采样回半分辨率。
// 顶点复用 gn3d_composite.vert（全屏三角形 + fragUV）。
#include "vkBloom.h"
#include "vkMemUtil.h"  // V0：内存类型查找
#include "vkSpvUtil.h"  // V0：SPIR-V 读取

#include <cstdio>
#include <vector>

namespace GNg {
namespace {

struct sBloomPush {
    float threshold; // <0 = 仅下采样（已曝光/已阈值）
    float knee;
    float exposure;
    float pad;
};

const VkFormat BLOOM_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;

void destroyBloomTargets(sBloom *st) {
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        sBloomLevel &level = st->aLevels[i];
        if(level.downFb) vkDestroyFramebuffer(st->aDevice, level.downFb, 0);
        if(level.upFb) vkDestroyFramebuffer(st->aDevice, level.upFb, 0);
        if(level.view) vkDestroyImageView(st->aDevice, level.view, 0);
        if(level.image) vkDestroyImage(st->aDevice, level.image, 0);
        if(level.memory) vkFreeMemory(st->aDevice, level.memory, 0);
        level = sBloomLevel();
    }
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        st->aDownPipe[i] = VK_NULL_HANDLE;
        st->aUpPipe[i] = VK_NULL_HANDLE;
    }
    st->aReady = false;
}

bool createBloomImage(sBloom *st, sBloomLevel &level, uint32_t width, uint32_t height) {
    level.extent = {width > 0 ? width : 1, height > 0 ? height : 1};
    VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {level.extent.width, level.extent.height, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.format = BLOOM_FORMAT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateImage(st->aDevice, &ii, 0, &level.image) != VK_SUCCESS) return false;

    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(st->aDevice, level.image, &mr);
    VkMemoryAllocateInfo mai{}; mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = vkMemFindType(st->aPhysical, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(vkAllocateMemory(st->aDevice, &mai, 0, &level.memory) != VK_SUCCESS) return false;
    vkBindImageMemory(st->aDevice, level.image, level.memory, 0);

    VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = level.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = BLOOM_FORMAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if(vkCreateImageView(st->aDevice, &vi, 0, &level.view) != VK_SUCCESS) return false;

    VkFramebufferCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fci.renderPass = st->aDownPass;
    fci.attachmentCount = 1;
    fci.pAttachments = &level.view;
    fci.width = level.extent.width;
    fci.height = level.extent.height;
    fci.layers = 1;
    if(vkCreateFramebuffer(st->aDevice, &fci, 0, &level.downFb) != VK_SUCCESS) return false;

    fci.renderPass = st->aUpPass;
    if(vkCreateFramebuffer(st->aDevice, &fci, 0, &level.upFb) != VK_SUCCESS) return false;
    return true;
}

VkRenderPass createBloomPass(sBloom *st, VkAttachmentLoadOp loadOp, VkImageLayout initialLayout) {
    VkAttachmentDescription ad = {};
    ad.format = BLOOM_FORMAT;
    ad.samples = VK_SAMPLE_COUNT_1_BIT;
    ad.loadOp = loadOp;
    ad.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ad.initialLayout = initialLayout;
    ad.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference ar = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &ar;
    VkRenderPassCreateInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 1;
    rpi.pAttachments = &ad;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    VkRenderPass pass = VK_NULL_HANDLE;
    vkCreateRenderPass(st->aDevice, &rpi, 0, &pass);
    return pass;
}

bool createBloomLayouts(sBloom *st) {
    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 1;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{}; dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 1;
    dslci.pBindings = &binding;
    if(vkCreateDescriptorSetLayout(st->aDevice, &dslci, 0, &st->aSetLayout) != VK_SUCCESS) return false;

    VkPushConstantRange range = {};
    range.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    range.offset = 0;
    range.size = sizeof(sBloomPush);
    VkPipelineLayoutCreateInfo plci{}; plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &st->aSetLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &range;
    return vkCreatePipelineLayout(st->aDevice, &plci, 0, &st->aPipelineLayout) == VK_SUCCESS;
}

bool createBloomSampler(sBloom *st) {
    VkSamplerCreateInfo sci{}; sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    return vkCreateSampler(st->aDevice, &sci, 0, &st->aSampler) == VK_SUCCESS;
}

bool allocateBloomSets(sBloom *st) {
    if(st->aSetsAllocated) return true;
    const uint32_t total = BLOOM_MIP_COUNT + (BLOOM_MIP_COUNT - 1);
    VkDescriptorSetLayout layouts[BLOOM_MIP_COUNT * 2] = {};
    for(uint32_t i = 0; i < total; ++i) layouts[i] = st->aSetLayout;
    VkDescriptorSetAllocateInfo dai{}; dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = st->aPool;
    dai.descriptorSetCount = total;
    dai.pSetLayouts = layouts;
    VkDescriptorSet sets[BLOOM_MIP_COUNT * 2] = {};
    if(vkAllocateDescriptorSets(st->aDevice, &dai, sets) != VK_SUCCESS) return false;
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) st->aDownSets[i] = sets[i];
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT - 1; ++i) st->aUpSets[i] = sets[BLOOM_MIP_COUNT + i];
    st->aSetsAllocated = true;
    return true;
}

void writeBloomDescriptors(sBloom *st, VkImageView hdrView) {
    VkDescriptorImageInfo downInfo[BLOOM_MIP_COUNT] = {};
    VkDescriptorImageInfo upInfo[BLOOM_MIP_COUNT] = {};
    VkWriteDescriptorSet writes[BLOOM_MIP_COUNT * 2] = {};
    uint32_t count = 0;

    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        downInfo[i].sampler = st->aSampler;
        downInfo[i].imageView = (i == 0) ? hdrView : st->aLevels[i - 1].view;
        downInfo[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[count].dstSet = st->aDownSets[i];
        writes[count].dstBinding = 1;
        writes[count].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[count].descriptorCount = 1;
        writes[count].pImageInfo = &downInfo[i];
        ++count;
    }
    for(uint32_t j = 0; j < BLOOM_MIP_COUNT - 1; ++j) {
        upInfo[j].sampler = st->aSampler;
        upInfo[j].imageView = st->aLevels[j + 1].view;
        upInfo[j].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        writes[count].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[count].dstSet = st->aUpSets[j];
        writes[count].dstBinding = 1;
        writes[count].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[count].descriptorCount = 1;
        writes[count].pImageInfo = &upInfo[j];
        ++count;
    }
    vkUpdateDescriptorSets(st->aDevice, count, writes, 0, 0);
}

bool createBloomPipeline(sBloom *st, VkPipeline *out, const char *fragPath, uint32_t levelIndex,
                         bool additiveBlend) {
    std::vector<uint32_t> vertSpv, fragSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_composite.vert.spv", &vertSpv) ||
       !vkLoadSpvFile(fragPath, &fragSpv) || st->aPipelineLayout == VK_NULL_HANDLE ||
       !st->aCreatePipe) {
        return false;
    }
    sBloomPipeReq req;
    req.aVertSpv = vertSpv.data();
    req.aVertSize = (uint32_t)(vertSpv.size() * sizeof(uint32_t));
    req.aFragSpv = fragSpv.data();
    req.aFragSize = (uint32_t)(fragSpv.size() * sizeof(uint32_t));
    req.aRenderPass = additiveBlend ? st->aUpPass : st->aDownPass;
    req.aLayout = st->aPipelineLayout;
    req.aAdditiveBlend = additiveBlend;
    req.aViewport = VkViewport{0.0f, 0.0f, (float)st->aLevels[levelIndex].extent.width,
                               (float)st->aLevels[levelIndex].extent.height, 0.0f, 1.0f};
    req.aScissor = VkRect2D{{0, 0}, st->aLevels[levelIndex].extent};
    *out = st->aCreatePipe(req, st->aPipeUser);
    return *out != VK_NULL_HANDLE;
}

bool createBloomPipelines(sBloom *st) {
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        if(!createBloomPipeline(st, &st->aDownPipe[i], "assets/shaders/gn3d_bloom_down.frag.spv", i, false)) {
            return false;
        }
    }
    for(uint32_t j = 0; j < BLOOM_MIP_COUNT - 1; ++j) {
        if(!createBloomPipeline(st, &st->aUpPipe[j], "assets/shaders/gn3d_bloom_up.frag.spv", j, true)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool bloomInit(sBloom *st, VkDevice device, VkPhysicalDevice physical, VkDescriptorPool pool,
               fnBloomPipeCreate createPipe, void *user) {
    if(!st || device == VK_NULL_HANDLE || !createPipe) return false;
    if(st->aDownPass != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aPool = pool;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    st->aDownPass = createBloomPass(st, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_IMAGE_LAYOUT_UNDEFINED);
    st->aUpPass = createBloomPass(st, VK_ATTACHMENT_LOAD_OP_LOAD, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if(!st->aDownPass || !st->aUpPass || !createBloomLayouts(st) || !createBloomSampler(st) ||
       !allocateBloomSets(st)) {
        return false;
    }
    return true;
}

void bloomDestroy(sBloom *st) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return;
    destroyBloomTargets(st);
    if(st->aUpPass) vkDestroyRenderPass(st->aDevice, st->aUpPass, 0);
    if(st->aDownPass) vkDestroyRenderPass(st->aDevice, st->aDownPass, 0);
    st->aUpPass = VK_NULL_HANDLE;
    st->aDownPass = VK_NULL_HANDLE;
    if(st->aPipelineLayout) vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, 0);
    if(st->aSetLayout) vkDestroyDescriptorSetLayout(st->aDevice, st->aSetLayout, 0);
    if(st->aSampler) vkDestroySampler(st->aDevice, st->aSampler, 0);
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aSetLayout = VK_NULL_HANDLE;
    st->aSampler = VK_NULL_HANDLE;
}

bool bloomRecreateTargets(sBloom *st, uint32_t width, uint32_t height, VkImageView hdrView) {
    if(!st || st->aDevice == VK_NULL_HANDLE) return false;
    destroyBloomTargets(st);
    if(st->aDownPass == VK_NULL_HANDLE || st->aSetLayout == VK_NULL_HANDLE) return false;
    const uint32_t halfWidth = width > 1 ? width / 2 : 1;
    const uint32_t halfHeight = height > 1 ? height / 2 : 1;
    uint32_t w = halfWidth;
    uint32_t h = halfHeight;
    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        if(!createBloomImage(st, st->aLevels[i], w, h)) {
            destroyBloomTargets(st);
            return false;
        }
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    writeBloomDescriptors(st, hdrView);
    if(!createBloomPipelines(st)) {
        destroyBloomTargets(st);
        return false;
    }
    st->aReady = true;
    return true;
}

bool bloomReady(const sBloom *st) { return st && st->aReady; }

void bloomRecord(VkCommandBuffer cb, const sBloom *st, float threshold, float knee, float exposure) {
    if(!st || !st->aReady || cb == VK_NULL_HANDLE) return;

    for(uint32_t i = 0; i < BLOOM_MIP_COUNT; ++i) {
        VkClearValue clear = {};
        clear.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
        VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = st->aDownPass;
        rpi.framebuffer = st->aLevels[i].downFb;
        rpi.renderArea = {{0, 0}, st->aLevels[i].extent};
        rpi.clearValueCount = 1;
        rpi.pClearValues = &clear;
        vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aDownPipe[i]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipelineLayout, 0, 1,
                                &st->aDownSets[i], 0, 0);
        sBloomPush pc;
        pc.threshold = (i == 0) ? threshold : -1.0f;
        pc.knee = knee;
        pc.exposure = exposure;
        pc.pad = 0.0f;
        vkCmdPushConstants(cb, st->aPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
    }

    for(int j = (int)BLOOM_MIP_COUNT - 2; j >= 0; --j) {
        VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = st->aUpPass;
        rpi.framebuffer = st->aLevels[j].upFb;
        rpi.renderArea = {{0, 0}, st->aLevels[j].extent};
        rpi.clearValueCount = 0;
        rpi.pClearValues = nullptr;
        vkCmdBeginRenderPass(cb, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aUpPipe[j]);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, st->aPipelineLayout, 0, 1,
                                &st->aUpSets[j], 0, 0);
        sBloomPush pc = {-1.0f, 0.0f, 1.0f, 0.0f};
        vkCmdPushConstants(cb, st->aPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRenderPass(cb);
    }
}

} // namespace GNg
