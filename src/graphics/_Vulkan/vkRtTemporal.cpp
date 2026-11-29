// src/graphics/_Vulkan/vkRtTemporal.cpp — 引擎通用时域累积实现（设备参数化）。
#include <GN.h>
#include "vkRtTemporal.h"
#include "GN_Vk.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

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
                  VkDeviceMemory *memory, void **mapped = nullptr) {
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
    if(vkBindBufferMemory(device, *buffer, *memory, 0) != VK_SUCCESS) return false;
    if(mapped && vkMapMemory(device, *memory, 0, size, 0, mapped) != VK_SUCCESS) return false;
    return true;
}

bool loadSpv(const char *path, std::vector<uint32_t> *out) {
    FILE *file = std::fopen(path, "rb");
    if(!file) return false;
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

bool rtTemporalCreate(VkDevice device, VkPhysicalDevice physical, int width, int height,
                      sRtTemporal *out) {
    if(!out || device == VK_NULL_HANDLE || width <= 0 || height <= 0) return false;
    *out = sRtTemporal();
    out->aDevice = device;
    out->aPhysical = physical;
    out->aWidth = width;
    out->aHeight = height;

    std::vector<uint32_t> spv;
    if(!loadSpv("assets/shaders/gn_rt_temporal.comp.spv", &spv)) return false;
    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = spv.size() * sizeof(uint32_t);
    smci.pCode = spv.data();
    if(vkCreateShaderModule(device, &smci, nullptr, &out->aShader) != VK_SUCCESS) return false;

    VkDescriptorSetLayoutBinding b[7] = {};
    for(int i = 0; i < 6; ++i) {
        b[i].binding = static_cast<uint32_t>(i);
        b[i].descriptorCount = 1;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    b[6].binding = 6;
    b[6].descriptorCount = 1;
    b[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[6].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 7;
    dslci.pBindings = b;
    if(vkCreateDescriptorSetLayout(device, &dslci, nullptr, &out->aSetLayout) != VK_SUCCESS)
        return false;
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &out->aSetLayout;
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

    if(!createBuffer(device, physical, sizeof(sRtTemporalParams),
                     VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                     &out->aUbo, &out->aUboMem, &out->aUboMapped)) {
        rtTemporalDestroy(out);
        return false;
    }
    VkDescriptorPoolSize sizes[2] = {};
    sizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[0].descriptorCount = 6;
    sizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[1].descriptorCount = 1;
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = 1;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = sizes;
    if(vkCreateDescriptorPool(device, &dpci, nullptr, &out->aPool) != VK_SUCCESS) {
        rtTemporalDestroy(out);
        return false;
    }
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = out->aPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &out->aSetLayout;
    if(vkAllocateDescriptorSets(device, &dsai, &out->aSet) != VK_SUCCESS) {
        rtTemporalDestroy(out);
        return false;
    }
    VkDescriptorBufferInfo uboInfo{out->aUbo, 0, sizeof(sRtTemporalParams)};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = out->aSet;
    w.dstBinding = 6;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w.pBufferInfo = &uboInfo;
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
    out->aReady = true;
    return true;
}

void rtTemporalDestroy(sRtTemporal *state) {
    if(!state || state->aDevice == VK_NULL_HANDLE) return;
    const VkDevice device = state->aDevice;
    if(state->aUboMapped) vkUnmapMemory(device, state->aUboMem);
    if(state->aUbo) vkDestroyBuffer(device, state->aUbo, nullptr);
    if(state->aUboMem) vkFreeMemory(device, state->aUboMem, nullptr);
    if(state->aPool) vkDestroyDescriptorPool(device, state->aPool, nullptr);
    if(state->aPipeline) vkDestroyPipeline(device, state->aPipeline, nullptr);
    if(state->aPipelineLayout) vkDestroyPipelineLayout(device, state->aPipelineLayout, nullptr);
    if(state->aSetLayout) vkDestroyDescriptorSetLayout(device, state->aSetLayout, nullptr);
    if(state->aShader) vkDestroyShaderModule(device, state->aShader, nullptr);
    *state = sRtTemporal();
}

void rtTemporalSetInputs(sRtTemporal *state, VkBuffer curColor, VkBuffer curWorld,
                         VkBuffer histColor, VkBuffer histDepth, VkBuffer outColor,
                         VkBuffer outDepth) {
    if(!state || !state->aReady) return;
    VkBuffer buffers[6] = {curColor, curWorld, histColor, histDepth, outColor, outDepth};
    VkDescriptorBufferInfo infos[6];
    VkWriteDescriptorSet w[6] = {};
    for(int i = 0; i < 6; ++i) {
        infos[i] = VkDescriptorBufferInfo{buffers[i], 0, VK_WHOLE_SIZE};
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = state->aSet;
        w[i].dstBinding = static_cast<uint32_t>(i);
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(state->aDevice, 6, w, 0, nullptr);
}

void rtTemporalSetParams(sRtTemporal *state, const sRtTemporalParams *params) {
    if(!state || !state->aReady || !state->aUboMapped || !params) return;
    std::memcpy(state->aUboMapped, params, sizeof(sRtTemporalParams));
}

void rtTemporalRecord(VkCommandBuffer cb, sRtTemporal *state) {
    if(!state || !state->aReady) return;
    const uint32_t groupsX = (static_cast<uint32_t>(state->aWidth) + 7u) / 8u;
    const uint32_t groupsY = (static_cast<uint32_t>(state->aHeight) + 7u) / 8u;
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, state->aPipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, state->aPipelineLayout, 0, 1,
                            &state->aSet, 0, nullptr);
    vkCmdDispatch(cb, groupsX, groupsY, 1);
}

// ── 引擎级 API（绑定 GN_Vk 设备）──
namespace {
sRtTemporal gRtTemporal;
}

bool GN_VkRtTemporalCreate(int width, int height) {
    if(GN_Vk.device == VK_NULL_HANDLE) return false;
    if(gRtTemporal.aReady) return true;
    return rtTemporalCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &gRtTemporal);
}
void GN_VkRtTemporalSetInputs(VkBuffer curColor, VkBuffer curWorld, VkBuffer histColor,
                              VkBuffer histDepth, VkBuffer outColor, VkBuffer outDepth) {
    rtTemporalSetInputs(&gRtTemporal, curColor, curWorld, histColor, histDepth, outColor, outDepth);
}
void GN_VkRtTemporalSetParams(const sRtTemporalParams *params) {
    rtTemporalSetParams(&gRtTemporal, params);
}
void GN_VkRtTemporalRecord(VkCommandBuffer cb) {
    rtTemporalRecord(cb, &gRtTemporal);
}
bool GN_VkRtTemporalReady() {
    return gRtTemporal.aReady;
}
void GN_VkRtTemporalDestroy() {
    rtTemporalDestroy(&gRtTemporal);
}

} // namespace GNg
