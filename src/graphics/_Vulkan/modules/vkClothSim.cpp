// vkClothSim.cpp — V1 GPU 布料模拟核心（move-only 自根层 vkClothCompute.cpp）。
// 契约（与原实现逐条一致）：
//   * 两块 host-visible SSBO（A/B）乒乓：积分 A→B，每轮约束在 A/B 间翻转（Jacobi）；
//     迭代结束若结果在 B 则 vkCmdCopyBuffer 回 A，保证回读/绘制始终读 A。
//   * 单条命令缓冲内完成全部 dispatch，提交并等 fence（v1 不跨帧流水化）。
//   * compute 管线经回调创建（绑定层走引擎缓存）；惰性初始化，只查 device。
#include "vkClothSim.h"
#include "vkMemUtil.h"  // V0：缓冲创建
#include "vkSpvUtil.h"  // V0：SPIR-V 读取

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

const uint32_t CLOTH_WORKGROUP_SIZE = 64; // 与 gn3d_cloth.comp 的 local_size_x 一致

struct sCLOTH_PUSH {
    float aGravityDt[4]; // xyz = 重力, w = dt
    float aParams0[4]; // x = spacing, y = damping, z = width, w = height
    float aParams1[4]; // x = mode（0 积分 / 1 约束）
};

void releaseClothBuffers(sClothSim *st) {
    if(st->aDevice) {
        for(uint32_t i = 0; i < 2; ++i) {
            if(st->aSets[i] != VK_NULL_HANDLE && st->aPool) {
                vkFreeDescriptorSets(st->aDevice, st->aPool, 1, &st->aSets[i]);
            }
            st->aSets[i] = VK_NULL_HANDLE;
            if(st->aBuffers[i] != VK_NULL_HANDLE) {
                vkDestroyBuffer(st->aDevice, st->aBuffers[i], nullptr);
            }
            if(st->aMemories[i] != VK_NULL_HANDLE) {
                vkFreeMemory(st->aDevice, st->aMemories[i], nullptr);
            }
            st->aBuffers[i] = VK_NULL_HANDLE;
            st->aMemories[i] = VK_NULL_HANDLE;
            st->aMapped[i] = nullptr;
        }
    }
    st->aVertexCount = 0;
    st->aParams = sClothSimParams();
}

void writeClothDescriptorSet(sClothSim *st, uint32_t setIndex, VkBuffer src, VkBuffer dst) {
    VkDescriptorBufferInfo srcInfo = {};
    srcInfo.buffer = src;
    srcInfo.offset = 0;
    srcInfo.range = VK_WHOLE_SIZE;
    VkDescriptorBufferInfo dstInfo = {};
    dstInfo.buffer = dst;
    dstInfo.offset = 0;
    dstInfo.range = VK_WHOLE_SIZE;
    VkWriteDescriptorSet writes[2]{}; writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = st->aSets[setIndex];
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].descriptorCount = 1;
    writes[0].pBufferInfo = &srcInfo;
    writes[1].dstSet = st->aSets[setIndex];
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &dstInfo;
    vkUpdateDescriptorSets(st->aDevice, 2, writes, 0, 0);
}

void clothBarrier(sClothSim *st, VkCommandBuffer commandBuffer, VkAccessFlags srcAccess, VkAccessFlags dstAccess) {
    VkBufferMemoryBarrier barriers[2]{}; barriers[0].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER; barriers[1].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    for(int i = 0; i < 2; ++i) {
        barriers[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barriers[i].buffer = st->aBuffers[i];
        barriers[i].offset = 0;
        barriers[i].size = VK_WHOLE_SIZE;
        barriers[i].srcAccessMask = srcAccess;
        barriers[i].dstAccessMask = dstAccess;
    }
    vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, 0, 2, barriers, 0, 0);
}

bool createClothPipelines(sClothSim *st) {
    VkDescriptorSetLayoutBinding bindings[2] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo{}; layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 2;
    layoutInfo.pBindings = bindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &layoutInfo, nullptr, &st->aSetLayout) !=
       VK_SUCCESS) {
        st->aSetLayout = VK_NULL_HANDLE;
        return false;
    }

    VkPushConstantRange pushRange = {};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(sCLOTH_PUSH);
    VkPipelineLayoutCreateInfo pipelineInfo{}; pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineInfo.setLayoutCount = 1;
    pipelineInfo.pSetLayouts = &st->aSetLayout;
    pipelineInfo.pushConstantRangeCount = 1;
    pipelineInfo.pPushConstantRanges = &pushRange;
    if(vkCreatePipelineLayout(st->aDevice, &pipelineInfo, nullptr, &st->aPipelineLayout) !=
       VK_SUCCESS) {
        st->aPipelineLayout = VK_NULL_HANDLE;
        return false;
    }

    std::vector<uint32_t> compSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_cloth.comp.spv", &compSpv)) {
        fprintf(stderr, "[GN_Vk] 布料计算着色器加载失败: gn3d_cloth.comp.spv\n");
        return false;
    }
    st->aPipeline = st->aCreatePipe(compSpv.data(), (uint32_t)(compSpv.size() * sizeof(uint32_t)),
                                    st->aPipelineLayout, st->aPipeUser);
    return st->aPipeline != VK_NULL_HANDLE;
}

} // namespace

bool clothSimInit(sClothSim *st, VkDevice device, VkPhysicalDevice physical,
                  VkDescriptorPool pool, VkCommandPool cmdPool, VkQueue queue,
                  fnComputePipeCreate createPipe, void *user, uint32_t vertexStride) {
    if(!st || device == VK_NULL_HANDLE || !createPipe || vertexStride == 0) return false;
    if(st->aPipeline != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aPool = pool;
    st->aCmdPool = cmdPool;
    st->aQueue = queue;
    st->aVertexStride = vertexStride;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    if(!createClothPipelines(st)) {
        clothSimDestroy(st);
        return false;
    }
    VkCommandBufferAllocateInfo cbai{}; cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = cmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if(vkAllocateCommandBuffers(device, &cbai, &st->aCmd) != VK_SUCCESS) {
        st->aCmd = VK_NULL_HANDLE;
        clothSimDestroy(st);
        return false;
    }
    VkFenceCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if(vkCreateFence(device, &fci, 0, &st->aFence) != VK_SUCCESS) {
        st->aFence = VK_NULL_HANDLE;
        clothSimDestroy(st);
        return false;
    }
    return true;
}

void clothSimDestroy(sClothSim *st) {
    if(!st) return;
    releaseClothBuffers(st);
    if(st->aDevice) {
        if(st->aFence != VK_NULL_HANDLE) vkDestroyFence(st->aDevice, st->aFence, nullptr);
        if(st->aCmd != VK_NULL_HANDLE && st->aCmdPool) {
            vkFreeCommandBuffers(st->aDevice, st->aCmdPool, 1, &st->aCmd);
        }
        if(st->aPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, nullptr);
        }
        if(st->aSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(st->aDevice, st->aSetLayout, nullptr);
        }
    }
    st->aFence = VK_NULL_HANDLE;
    st->aCmd = VK_NULL_HANDLE;
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aSetLayout = VK_NULL_HANDLE;
    st->aPipeline = VK_NULL_HANDLE; // 归引擎管线缓存
}

bool clothSimCreate(sClothSim *st, const sClothSimParams &params) {
    if(!st || st->aDevice == VK_NULL_HANDLE || st->aPipeline == VK_NULL_HANDLE) return false;
    if(params.aWidth < 2 || params.aHeight < 2) return false;
    releaseClothBuffers(st);

    const uint32_t count = params.aWidth * params.aHeight;
    const VkDeviceSize bytes = (VkDeviceSize)count * st->aVertexStride;
    for(uint32_t i = 0; i < 2; ++i) {
        vkMemCreateBuffer(st->aDevice, st->aPhysical, bytes,
                          VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                              VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                          &st->aBuffers[i], &st->aMemories[i]);
        if(st->aBuffers[i] == VK_NULL_HANDLE || st->aMemories[i] == VK_NULL_HANDLE) {
            releaseClothBuffers(st);
            return false;
        }
        if(vkMapMemory(st->aDevice, st->aMemories[i], 0, VK_WHOLE_SIZE, 0,
                       &st->aMapped[i]) != VK_SUCCESS) {
            st->aMapped[i] = nullptr;
            releaseClothBuffers(st);
            return false;
        }
        memset(st->aMapped[i], 0, (size_t)bytes);
    }

    VkDescriptorSetLayout clothLayouts[2] = {st->aSetLayout, st->aSetLayout};
    VkDescriptorSetAllocateInfo allocInfo{}; allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = st->aPool;
    allocInfo.descriptorSetCount = 2;
    allocInfo.pSetLayouts = clothLayouts;
    if(vkAllocateDescriptorSets(st->aDevice, &allocInfo, st->aSets) != VK_SUCCESS) {
        st->aSets[0] = VK_NULL_HANDLE;
        st->aSets[1] = VK_NULL_HANDLE;
        releaseClothBuffers(st);
        return false;
    }
    // set0：A → B；set1：B → A。
    writeClothDescriptorSet(st, 0, st->aBuffers[0], st->aBuffers[1]);
    writeClothDescriptorSet(st, 1, st->aBuffers[1], st->aBuffers[0]);

    st->aVertexCount = count;
    st->aParams = params;
    return true;
}

bool clothSimUpload(sClothSim *st, const void *vertices, uint32_t count) {
    if(!st || !vertices || count == 0 || !st->aMapped[0]) return false;
    if(count != st->aVertexCount) return false;
    const size_t bytes = (size_t)count * st->aVertexStride;
    memcpy(st->aMapped[0], vertices, bytes);
    return true;
}

bool clothSimStep(sClothSim *st, float dt) {
    if(!st || !st->aMapped[0] || st->aVertexCount == 0) return false;
    if(!(dt > 0.0f) || !std::isfinite(dt)) return false;
    if(st->aPipeline == VK_NULL_HANDLE || st->aCmd == VK_NULL_HANDLE ||
       st->aFence == VK_NULL_HANDLE) {
        return false;
    }

    const uint32_t count = st->aVertexCount;
    const uint32_t groups = (count + CLOTH_WORKGROUP_SIZE - 1) / CLOTH_WORKGROUP_SIZE;
    sCLOTH_PUSH push = {};
    push.aGravityDt[0] = st->aParams.aGravity[0];
    push.aGravityDt[1] = st->aParams.aGravity[1];
    push.aGravityDt[2] = st->aParams.aGravity[2];
    push.aGravityDt[3] = dt;
    push.aParams0[0] = st->aParams.aSpacing;
    push.aParams0[1] = st->aParams.aDamping;
    push.aParams0[2] = (float)st->aParams.aWidth;
    push.aParams0[3] = (float)st->aParams.aHeight;
    push.aParams1[0] = 0.0f;

    VkCommandBufferBeginInfo beginInfo{}; beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(vkBeginCommandBuffer(st->aCmd, &beginInfo) != VK_SUCCESS) return false;

    // 主机写入（Upload）→ compute 读取。
    VkBufferMemoryBarrier hostBarrier[2]{}; hostBarrier[0].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER; hostBarrier[1].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    for(int i = 0; i < 2; ++i) {
        hostBarrier[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        hostBarrier[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        hostBarrier[i].buffer = st->aBuffers[i];
        hostBarrier[i].offset = 0;
        hostBarrier[i].size = VK_WHOLE_SIZE;
        hostBarrier[i].srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        hostBarrier[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    }
    vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 0, 0, 2, hostBarrier, 0, 0);

    vkCmdBindPipeline(st->aCmd, VK_PIPELINE_BIND_POINT_COMPUTE, st->aPipeline);
    vkCmdBindDescriptorSets(st->aCmd, VK_PIPELINE_BIND_POINT_COMPUTE, st->aPipelineLayout, 0, 1,
                            &st->aSets[0], 0, nullptr);
    vkCmdPushConstants(st->aCmd, st->aPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                       sizeof(push), &push);
    vkCmdDispatch(st->aCmd, groups, 1, 1);

    // 积分 A→B 之后，每轮约束在 B→A、A→B 之间翻转。
    push.aParams1[0] = 1.0f;
    bool sourceInB = true;
    for(uint32_t iteration = 0; iteration < st->aParams.aIterations; ++iteration) {
        clothBarrier(st, st->aCmd, VK_ACCESS_SHADER_WRITE_BIT,
                     VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        const uint32_t setIndex = sourceInB ? 1u : 0u; // set1 = B→A, set0 = A→B
        vkCmdBindDescriptorSets(st->aCmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                st->aPipelineLayout, 0, 1, &st->aSets[setIndex], 0, nullptr);
        vkCmdPushConstants(st->aCmd, st->aPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                           sizeof(push), &push);
        vkCmdDispatch(st->aCmd, groups, 1, 1);
        sourceInB = !sourceInB;
    }

    // 最终结果：积分写 B；每轮迭代翻转，迭代奇数次时结果在 A。
    const bool resultInA = (st->aParams.aIterations % 2u) == 1u;
    if(!resultInA) {
        VkBufferMemoryBarrier copyBarrier{}; copyBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        copyBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        copyBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        copyBarrier.buffer = st->aBuffers[1];
        copyBarrier.offset = 0;
        copyBarrier.size = VK_WHOLE_SIZE;
        copyBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        copyBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &copyBarrier, 0,
                             nullptr);
        VkBufferMemoryBarrier copyDst = copyBarrier;
        copyDst.buffer = st->aBuffers[0];
        copyDst.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        copyDst.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
        VkBufferCopy region = {};
        region.size = (VkDeviceSize)count * st->aVertexStride;
        vkCmdCopyBuffer(st->aCmd, st->aBuffers[1], st->aBuffers[0], 1, &region);
        vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0,
                             0, nullptr, 1, &copyDst, 0, nullptr);
    } else {
        VkBufferMemoryBarrier finalBarrier{}; finalBarrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        finalBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        finalBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        finalBarrier.buffer = st->aBuffers[0];
        finalBarrier.offset = 0;
        finalBarrier.size = VK_WHOLE_SIZE;
        finalBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        finalBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0,
                             0, nullptr, 1, &finalBarrier, 0, nullptr);
    }

    if(vkEndCommandBuffer(st->aCmd) != VK_SUCCESS) return false;

    VkSubmitInfo submitInfo{}; submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &st->aCmd;
    vkResetFences(st->aDevice, 1, &st->aFence);
    if(vkQueueSubmit(st->aQueue, 1, &submitInfo, st->aFence) != VK_SUCCESS) return false;
    if(vkWaitForFences(st->aDevice, 1, &st->aFence, VK_TRUE, 2000000000ull) != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 布料 compute 等待超时\n");
        return false;
    }
    return true;
}

void *clothSimData(sClothSim *st, uint32_t *outCount) {
    if(outCount) *outCount = st ? st->aVertexCount : 0;
    if(!st || !st->aMapped[0]) return nullptr;
    return st->aMapped[0];
}

VkBuffer clothSimVertexBuffer(const sClothSim *st) { return st ? st->aBuffers[0] : VK_NULL_HANDLE; }

uint32_t clothSimVertexCount(const sClothSim *st) { return st ? st->aVertexCount : 0; }

} // namespace GNg
