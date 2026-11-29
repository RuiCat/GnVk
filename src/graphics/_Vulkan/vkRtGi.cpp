// src/graphics/_Vulkan/vkRtGi.cpp — 引擎通用 RT-GI 链路组装实现。
//
// trace（ray query 引擎 TLAS）→ rtTemporal（时域）→ rtDenoise（空域）→ RGBA8。
// trace 需真机 ray-query；lavapipe 下 GN_VkRtGiCreate 优雅返回 false。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkRtGi.h"
#include "vkRtTemporal.h"
#include "vkRtDenoise.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

struct sBuf {
    VkBuffer b = VK_NULL_HANDLE;
    VkDeviceMemory m = VK_NULL_HANDLE;
};

struct sState {
    int width = 0;
    int height = 0;
    VkShaderModule traceShader = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    sBuf ubo;
    void *uboMapped = nullptr;
    sBuf curColor;
    sBuf curWorld;
    sBuf histColor[2];
    sBuf histDepth[2];
    sBuf outPixels;
    void *outMapped = nullptr;
    sRtTemporal temporal;
    sRtDenoise denoise;
    int parity = 0;
    bool hasHistory = false;
    float prevEye[4] = {0};
    float prevFwd[4] = {0};
    float prevRight[4] = {0};
    float prevUp[4] = {0};
    bool ready = false;
};

sState s_state;

bool createBuf(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
               sBuf *out) {
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateBuffer(GN_Vk.device, &bci, nullptr, &out->b) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(GN_Vk.device, out->b, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = FindMemType(req.memoryTypeBits, props);
    if(vkAllocateMemory(GN_Vk.device, &mai, nullptr, &out->m) != VK_SUCCESS) return false;
    return vkBindBufferMemory(GN_Vk.device, out->b, out->m, 0) == VK_SUCCESS;
}

void destroyBuf(sBuf *b) {
    if(b->b) vkDestroyBuffer(GN_Vk.device, b->b, nullptr);
    if(b->m) vkFreeMemory(GN_Vk.device, b->m, nullptr);
    *b = sBuf();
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

bool GN_VkRtGiCreate(int width, int height) {
    if(s_state.ready) return true;
    if(GN_Vk.device == VK_NULL_HANDLE || !GN_Vk.rayQuerySupported || width <= 0 || height <= 0) {
        return false;
    }
    if(!GN_VkRayQuerySceneReady()) return false;
    s_state.width = width;
    s_state.height = height;

    std::vector<uint32_t> spv;
    if(!loadSpv("assets/shaders/gn_rt_trace.comp.spv", &spv)) return false;
    VkShaderModuleCreateInfo smci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smci.codeSize = spv.size() * sizeof(uint32_t);
    smci.pCode = spv.data();
    if(vkCreateShaderModule(GN_Vk.device, &smci, nullptr, &s_state.traceShader) != VK_SUCCESS)
        return false;

    VkDescriptorSetLayoutBinding b[7] = {};
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    b[0].descriptorCount = 1;
    b[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    for(int i = 1; i <= 5; ++i) {
        b[i].binding = static_cast<uint32_t>(i);
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    b[6].binding = 6;
    b[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    b[6].descriptorCount = 1;
    b[6].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dslci.bindingCount = 7;
    dslci.pBindings = b;
    if(vkCreateDescriptorSetLayout(GN_Vk.device, &dslci, nullptr, &s_state.setLayout) != VK_SUCCESS)
        return false;
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &s_state.setLayout;
    if(vkCreatePipelineLayout(GN_Vk.device, &plci, nullptr, &s_state.pipelineLayout) != VK_SUCCESS)
        return false;
    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = s_state.traceShader;
    cpci.stage.pName = "main";
    cpci.layout = s_state.pipelineLayout;
    if(vkCreateComputePipelines(GN_Vk.device, VK_NULL_HANDLE, 1, &cpci, nullptr,
                                &s_state.pipeline) != VK_SUCCESS)
        return false;

    const VkDeviceSize colorBytes = (VkDeviceSize)width * height * 16u;
    const VkDeviceSize depthBytes = (VkDeviceSize)width * height * 4u;
    const VkDeviceSize pixelBytes = (VkDeviceSize)width * height * 4u;
    const VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    const VkMemoryPropertyFlags device = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    if(!createBuf(sizeof(sRtGiParams), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                  &s_state.ubo) ||
       !createBuf(colorBytes, storage, device, &s_state.curColor) ||
       !createBuf(colorBytes, storage, device, &s_state.curWorld) ||
       !createBuf(colorBytes, storage, device, &s_state.histColor[0]) ||
       !createBuf(colorBytes, storage, device, &s_state.histColor[1]) ||
       !createBuf(depthBytes, storage, device, &s_state.histDepth[0]) ||
       !createBuf(depthBytes, storage, device, &s_state.histDepth[1]) ||
       !createBuf(pixelBytes, storage,
                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                  &s_state.outPixels)) {
        GN_VkRtGiDestroy();
        return false;
    }
    vkMapMemory(GN_Vk.device, s_state.ubo.m, 0, sizeof(sRtGiParams), 0, &s_state.uboMapped);
    vkMapMemory(GN_Vk.device, s_state.outPixels.m, 0, pixelBytes, 0, &s_state.outMapped);

    VkDescriptorPoolSize sizes[3] = {};
    sizes[0].type = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    sizes[0].descriptorCount = 1;
    sizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    sizes[1].descriptorCount = 5;
    sizes[2].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[2].descriptorCount = 1;
    VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpci.maxSets = 1;
    dpci.poolSizeCount = 3;
    dpci.pPoolSizes = sizes;
    if(vkCreateDescriptorPool(GN_Vk.device, &dpci, nullptr, &s_state.pool) != VK_SUCCESS) {
        GN_VkRtGiDestroy();
        return false;
    }
    VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dsai.descriptorPool = s_state.pool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &s_state.setLayout;
    if(vkAllocateDescriptorSets(GN_Vk.device, &dsai, &s_state.set) != VK_SUCCESS) {
        GN_VkRtGiDestroy();
        return false;
    }
    // curColor/curWorld（binding 4/5）+ UBO（6）固定，先写。
    VkDescriptorBufferInfo ccInfo{s_state.curColor.b, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo cwInfo{s_state.curWorld.b, 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo uboInfo{s_state.ubo.b, 0, sizeof(sRtGiParams)};
    VkWriteDescriptorSet w[3] = {};
    const VkDescriptorBufferInfo *infos[3] = {&ccInfo, &cwInfo, &uboInfo};
    const uint32_t bindings[3] = {4, 5, 6};
    for(int i = 0; i < 3; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = s_state.set;
        w[i].dstBinding = bindings[i];
        w[i].descriptorCount = 1;
        w[i].descriptorType = (i == 2) ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                       : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i].pBufferInfo = infos[i];
    }
    vkUpdateDescriptorSets(GN_Vk.device, 3, w, 0, nullptr);

    if(!rtTemporalCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &s_state.temporal) ||
       !rtDenoiseCreate(GN_Vk.device, GN_Vk.physicalDevice, width, height, &s_state.denoise)) {
        GN_VkRtGiDestroy();
        return false;
    }
    s_state.ready = true;
    GN_VkRtGiSetScene();
    return true;
}

bool GN_VkRtGiReady() {
    return s_state.ready;
}

void GN_VkRtGiSetScene() {
    if(!s_state.ready) return;
    VkAccelerationStructureKHR tlas = GN_VkRayQuerySceneTlas();
    VkWriteDescriptorSetAccelerationStructureKHR asWrite{
        VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
    asWrite.accelerationStructureCount = 1;
    asWrite.pAccelerationStructures = &tlas;
    VkDescriptorBufferInfo posInfo{GN_VkRayQueryScenePositions(), 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo normInfo{GN_VkRayQuerySceneNormals(), 0, VK_WHOLE_SIZE};
    VkDescriptorBufferInfo matInfo{GN_VkRayQuerySceneMaterials(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w[4] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = s_state.set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    w[0].pNext = &asWrite;
    const VkDescriptorBufferInfo *infos[3] = {&posInfo, &normInfo, &matInfo};
    for(int i = 0; i < 3; ++i) {
        w[i + 1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i + 1].dstSet = s_state.set;
        w[i + 1].dstBinding = static_cast<uint32_t>(i + 1);
        w[i + 1].descriptorCount = 1;
        w[i + 1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[i + 1].pBufferInfo = infos[i];
    }
    vkUpdateDescriptorSets(GN_Vk.device, 4, w, 0, nullptr);
}

void GN_VkRtGiRender(VkCommandBuffer cb, const sRtGiParams *params, int denoiseIterations,
                     float sigmaL, float sigmaZ, float varScale) {
    if(!s_state.ready || !params) return;
    std::memcpy(s_state.uboMapped, params, sizeof(sRtGiParams));
    const uint32_t groupsX = (static_cast<uint32_t>(s_state.width) + 7u) / 8u;
    const uint32_t groupsY = (static_cast<uint32_t>(s_state.height) + 7u) / 8u;
    VkMemoryBarrier barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;

    // 1) trace
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, s_state.pipeline);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, s_state.pipelineLayout, 0, 1,
                            &s_state.set, 0, nullptr);
    vkCmdDispatch(cb, groupsX, groupsY, 1);
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0,
                         nullptr);

    // 2) 时域：curColor/curWorld + hist[read] → hist[write]
    const int read = s_state.parity;
    const int write = s_state.parity ^ 1;
    sRtTemporalParams tp{};
    std::memcpy(tp.eye, params->eye, sizeof(float) * 4);
    std::memcpy(tp.fwd, params->fwd, sizeof(float) * 4);
    std::memcpy(tp.right, params->right, sizeof(float) * 4);
    std::memcpy(tp.up, params->up, sizeof(float) * 4);
    std::memcpy(tp.prevEye, s_state.prevEye, sizeof(float) * 4);
    std::memcpy(tp.prevFwd, s_state.prevFwd, sizeof(float) * 4);
    std::memcpy(tp.prevRight, s_state.prevRight, sizeof(float) * 4);
    std::memcpy(tp.prevUp, s_state.prevUp, sizeof(float) * 4);
    tp.cam[0] = params->cam[0];
    tp.cam[1] = params->cam[1];
    tp.cam[2] = params->cam[2];
    tp.cam[3] = params->cam[3];
    tp.flags[0] = s_state.hasHistory ? 1.0f : 0.0f;
    tp.flags[2] = 1.0f; // clampEnable
    rtTemporalSetInputs(&s_state.temporal, s_state.curColor.b, s_state.curWorld.b,
                        s_state.histColor[read].b, s_state.histDepth[read].b,
                        s_state.histColor[write].b, s_state.histDepth[write].b);
    rtTemporalSetParams(&s_state.temporal, &tp);
    rtTemporalRecord(cb, &s_state.temporal);
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0,
                         nullptr);

    // 3) 空域：hist[write] → outPixels
    rtDenoiseSetInputs(&s_state.denoise, s_state.histColor[write].b, s_state.histDepth[write].b,
                       s_state.outPixels.b);
    rtDenoiseRecord(cb, &s_state.denoise, denoiseIterations, sigmaL, sigmaZ, varScale);

    std::memcpy(s_state.prevEye, params->eye, sizeof(float) * 4);
    std::memcpy(s_state.prevFwd, params->fwd, sizeof(float) * 4);
    std::memcpy(s_state.prevRight, params->right, sizeof(float) * 4);
    std::memcpy(s_state.prevUp, params->up, sizeof(float) * 4);
    s_state.hasHistory = true;
    s_state.parity ^= 1;
}

VkBuffer GN_VkRtGiOutput() {
    return s_state.outPixels.b;
}

void *GN_VkRtGiOutputMapped() {
    return s_state.outMapped;
}

void GN_VkRtGiDestroy() {
    if(GN_Vk.device == VK_NULL_HANDLE) {
        s_state = sState();
        return;
    }
    rtTemporalDestroy(&s_state.temporal);
    rtDenoiseDestroy(&s_state.denoise);
    if(s_state.uboMapped) vkUnmapMemory(GN_Vk.device, s_state.ubo.m);
    if(s_state.outMapped) vkUnmapMemory(GN_Vk.device, s_state.outPixels.m);
    destroyBuf(&s_state.ubo);
    destroyBuf(&s_state.curColor);
    destroyBuf(&s_state.curWorld);
    destroyBuf(&s_state.histColor[0]);
    destroyBuf(&s_state.histColor[1]);
    destroyBuf(&s_state.histDepth[0]);
    destroyBuf(&s_state.histDepth[1]);
    destroyBuf(&s_state.outPixels);
    if(s_state.pool) vkDestroyDescriptorPool(GN_Vk.device, s_state.pool, nullptr);
    if(s_state.pipeline) vkDestroyPipeline(GN_Vk.device, s_state.pipeline, nullptr);
    if(s_state.pipelineLayout) vkDestroyPipelineLayout(GN_Vk.device, s_state.pipelineLayout, nullptr);
    if(s_state.setLayout) vkDestroyDescriptorSetLayout(GN_Vk.device, s_state.setLayout, nullptr);
    if(s_state.traceShader) vkDestroyShaderModule(GN_Vk.device, s_state.traceShader, nullptr);
    s_state = sState();
}

} // namespace GNg
