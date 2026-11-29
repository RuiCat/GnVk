// src/graphics/_Vulkan/vkRtDenoise.cpp — 引擎通用 à-trous 空域滤波实现（设备参数化）。
//
// 自包含 Vulkan 缓冲助手（不依赖 GN_Vk / CreateBuf），供引擎与 Cornell 预览共用。
// 着色器 assets/shaders/gn_rt_denoise.comp.spv 直接 fopen 读取（与 Cornell loadSpv 同法）。
#include <GN.h>
#include "vkRtDenoise.h"
#include "GN_Vk.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

struct sFilterPC {
    int32_t aWidth;
    int32_t aHeight;
    int32_t aStep;
    float aIsLast;
    float aSigmaL;
    float aSigmaZ;
    float aVarScale;
    float aPad;
};

uint32_t findMemType(VkPhysicalDevice physical, uint32_t typeBits,
                     VkMemoryPropertyFlags required) {
    VkPhysicalDeviceMemoryProperties props;
    vkGetPhysicalDeviceMemoryProperties(physical, &props);
    for(uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if((typeBits & (1u << i)) &&
           (props.memoryTypes[i].propertyFlags & required) == required) {
            return i;
        }
    }
    return UINT32_MAX;
}

bool createBuffer(VkDevice device, VkPhysicalDevice physical, VkDeviceSize size,
                  VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer *buffer,
                  VkDeviceMemory *memory) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateBuffer(device, &bci, nullptr, buffer) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, *buffer, &req);
    const uint32_t type = findMemType(physical, req.memoryTypeBits, props);
    if(type == UINT32_MAX) return false;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    if(vkAllocateMemory(device, &mai, nullptr, memory) != VK_SUCCESS) return false;
    return vkBindBufferMemory(device, *buffer, *memory, 0) == VK_SUCCESS;
}

bool loadSpv(const char *path, std::vector<uint32_t> *out) {
    FILE *file = std::fopen(path, "rb");
    if(!file) {
        std::fprintf(stderr, "[rtDenoise] 无法打开着色器 %s\n", path);
        return false;
    }
    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if(size <= 0 || size % 4 != 0) {
        std::fclose(file);
        return false;
    }
    out->resize(static_cast<size_t>(size) / 4u);
    const size_t read = std::fread(out->data(), 1, static_cast<size_t>(size), file);
    std::fclose(file);
    return read == static_cast<size_t>(size);
}

} // namespace

bool rtDenoiseCreate(VkDevice device, VkPhysicalDevice physical, int width, int height,
                     sRtDenoise *out) {
    if(!out || device == VK_NULL_HANDLE || width <= 0 || height <= 0) return false;
    *out = sRtDenoise();
    out->aDevice = device;
    out->aPhysical = physical;
    out->aWidth = width;
    out->aHeight = height;

    std::vector<uint32_t> spv;
    if(!loadSpv("assets/shaders/gn_rt_denoise.comp.spv", &spv)) return false;
    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = spv.size() * sizeof(uint32_t);
    smci.pCode = spv.data();
    if(vkCreateShaderModule(device, &smci, nullptr, &out->aShader) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b[4] = {};
    for(int i = 0; i < 4; ++i) {
        b[i].binding = static_cast<uint32_t>(i);
        b[i].descriptorCount = 1;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 4;
    dslci.pBindings = b;
    if(vkCreateDescriptorSetLayout(device, &dslci, nullptr, &out->aSetLayout) != VK_SUCCESS)
        return false;

    VkPushConstantRange pcr{};
    pcr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcr.size = sizeof(sFilterPC);
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &out->aSetLayout;
    plci.pushConstantRangeCount = 1;
    plci.pPushConstantRanges = &pcr;
    if(vkCreatePipelineLayout(device, &plci, nullptr, &out->aPipelineLayout) != VK_SUCCESS)
        return false;

    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = out->aShader;
    cpci.stage.pName = "main";
    cpci.layout = out->aPipelineLayout;
    if(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpci, nullptr, &out->aPipeline) !=
       VK_SUCCESS)
        return false;

    const VkDeviceSize colorBytes = static_cast<VkDeviceSize>(width) * height * 16u;
    for(int i = 0; i < 2; ++i) {
        if(!createBuffer(device, physical, colorBytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &out->aScratch[i],
                         &out->aScratchMem[i])) {
            rtDenoiseDestroy(out);
            return false;
        }
    }

    VkDescriptorPoolSize size{};
    size.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    size.descriptorCount = RT_DENOISE_MAX_ITERATIONS * 4u;
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = RT_DENOISE_MAX_ITERATIONS;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = &size;
    if(vkCreateDescriptorPool(device, &dpci, nullptr, &out->aPool) != VK_SUCCESS) {
        rtDenoiseDestroy(out);
        return false;
    }
    VkDescriptorSetLayout layouts[RT_DENOISE_MAX_ITERATIONS];
    for(int i = 0; i < RT_DENOISE_MAX_ITERATIONS; ++i) layouts[i] = out->aSetLayout;
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = out->aPool;
    dsai.descriptorSetCount = RT_DENOISE_MAX_ITERATIONS;
    dsai.pSetLayouts = layouts;
    if(vkAllocateDescriptorSets(device, &dsai, out->aSets) != VK_SUCCESS) {
        rtDenoiseDestroy(out);
        return false;
    }
    out->aReady = true;
    return true;
}

void rtDenoiseDestroy(sRtDenoise *state) {
    if(!state || state->aDevice == VK_NULL_HANDLE) return;
    const VkDevice device = state->aDevice;
    for(int i = 0; i < 2; ++i) {
        if(state->aScratch[i]) vkDestroyBuffer(device, state->aScratch[i], nullptr);
        if(state->aScratchMem[i]) vkFreeMemory(device, state->aScratchMem[i], nullptr);
    }
    if(state->aPool) vkDestroyDescriptorPool(device, state->aPool, nullptr);
    if(state->aPipeline) vkDestroyPipeline(device, state->aPipeline, nullptr);
    if(state->aPipelineLayout) vkDestroyPipelineLayout(device, state->aPipelineLayout, nullptr);
    if(state->aSetLayout) vkDestroyDescriptorSetLayout(device, state->aSetLayout, nullptr);
    if(state->aShader) vkDestroyShaderModule(device, state->aShader, nullptr);
    *state = sRtDenoise();
}

void rtDenoiseSetInputs(sRtDenoise *state, VkBuffer inColor, VkBuffer inDepth,
                        VkBuffer outPixels) {
    if(!state || !state->aReady) return;
    VkDescriptorBufferInfo scratchInfo[2] = {{state->aScratch[0], 0, VK_WHOLE_SIZE},
                                             {state->aScratch[1], 0, VK_WHOLE_SIZE}};
    VkDescriptorBufferInfo inInfo = {inColor, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo depthInfo = {inDepth, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo outInfo = {outPixels, 0, VK_WHOLE_SIZE};
    for(int iter = 0; iter < RT_DENOISE_MAX_ITERATIONS; ++iter) {
        const VkDescriptorBufferInfo *in = (iter == 0) ? &inInfo : &scratchInfo[(iter - 1) % 2];
        const VkDescriptorBufferInfo *out = &scratchInfo[iter % 2];
        const VkDescriptorBufferInfo *infos[4] = {in, &depthInfo, out, &outInfo};
        VkWriteDescriptorSet w[4] = {};
        for(int i = 0; i < 4; ++i) {
            w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[i].dstSet = state->aSets[iter];
            w[i].dstBinding = static_cast<uint32_t>(i);
            w[i].descriptorCount = 1;
            w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w[i].pBufferInfo = infos[i];
        }
        vkUpdateDescriptorSets(state->aDevice, 4, w, 0, nullptr);
    }
}

void rtDenoiseRecord(VkCommandBuffer cb, sRtDenoise *state, int iterations, float sigmaL,
                     float sigmaZ, float varScale) {
    if(!state || !state->aReady) return;
    if(iterations < 1) iterations = 1;
    if(iterations > RT_DENOISE_MAX_ITERATIONS) iterations = RT_DENOISE_MAX_ITERATIONS;
    const float sL = sigmaL > 0.0f ? sigmaL : 0.5f;
    const float sZ = sigmaZ > 0.0f ? sigmaZ : 0.5f;
    const float vS = varScale >= 0.0f ? varScale : 2.0f;
    const uint32_t groupsX = (static_cast<uint32_t>(state->aWidth) + 7u) / 8u;
    const uint32_t groupsY = (static_cast<uint32_t>(state->aHeight) + 7u) / 8u;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, state->aPipeline);
    for(int iter = 0; iter < iterations; ++iter) {
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, state->aPipelineLayout, 0, 1,
                                &state->aSets[iter], 0, nullptr);
        sFilterPC pc{};
        pc.aWidth = state->aWidth;
        pc.aHeight = state->aHeight;
        pc.aStep = 1 << iter;
        pc.aIsLast = (iter == iterations - 1) ? 1.0f : 0.0f;
        pc.aSigmaL = sL;
        pc.aSigmaZ = sZ;
        pc.aVarScale = vS;
        vkCmdPushConstants(cb, state->aPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc),
                           &pc);
        vkCmdDispatch(cb, groupsX, groupsY, 1);
        if(iter < iterations - 1) {
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr,
                                 0, nullptr);
        }
    }
}

// ── 引擎级 API（绑定 GN_Vk 设备）：供引擎通用 RT-GI  post-trace 去噪调用 ──
// 与设备参数化核心共用同一实现；Cornell 预览用核心 API（独立设备），引擎用这组全局 API。
namespace {
sRtDenoise gRtDenoise;
}

bool GN_VkRtDenoiseCreate(int width, int height) {
    if(GN_Vk.device == VK_NULL_HANDLE) return false;
    if(gRtDenoise.aReady) return true;
    return rtDenoiseCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &gRtDenoise);
}

void GN_VkRtDenoiseSetInputs(VkBuffer inColor, VkBuffer inDepth, VkBuffer outPixels) {
    rtDenoiseSetInputs(&gRtDenoise, inColor, inDepth, outPixels);
}

void GN_VkRtDenoiseRecord(VkCommandBuffer cb, int iterations, float sigmaL, float sigmaZ,
                          float varScale) {
    rtDenoiseRecord(cb, &gRtDenoise, iterations, sigmaL, sigmaZ, varScale);
}

bool GN_VkRtDenoiseReady() {
    return gRtDenoise.aReady;
}

void GN_VkRtDenoiseDestroy() {
    rtDenoiseDestroy(&gRtDenoise);
}

} // namespace GNg
