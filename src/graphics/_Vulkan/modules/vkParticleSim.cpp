// vkParticleSim.cpp — V1 GPU 粒子模拟核心（move-only 自根层 vkParticleCompute.cpp）。
// 契约（与原实现逐条一致）：粒子存于 host-visible SSBO（持久映射）；set0 binding0=参数 UBO、
// binding1=粒子 SSBO；每次 Step 独立命令缓冲提交并等 fence（v1 不跨帧流水化）。
#include "vkParticleSim.h"
#include "vkMemUtil.h"  // V0：缓冲创建
#include "vkSpvUtil.h"  // V0：SPIR-V 读取

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace GNg {
namespace {

// 模拟参数 UBO（std140，与 gn3d_particle.comp 的 ParticleSimUBO 逐字段一致）。
struct sPARTICLE_SIM_UBO {
    float aGravity[4]; // xyz = 重力，w = dt
    float aParams[4]; // x = drag，y = 累计时间，z = 粒子数，w = 保留
};

// 与 gn3d_particle.comp 的 local_size_x 一致；绑定层 static_assert 钉住引擎常量同源。
const uint32_t PARTICLE_WORKGROUP_SIZE = 64;

bool createParticlePipeline(sParticleSim *st) {
    // set 0：binding0 = 模拟参数 UBO，binding1 = 粒子 SSBO，均只在 compute 阶段使用。
    VkDescriptorSetLayoutBinding bindings[2] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo dslci{}; dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslci.bindingCount = 2;
    dslci.pBindings = bindings;
    if(vkCreateDescriptorSetLayout(st->aDevice, &dslci, 0, &st->aSetLayout) != VK_SUCCESS) {
        st->aSetLayout = VK_NULL_HANDLE;
        return false;
    }

    VkPipelineLayoutCreateInfo plci{}; plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &st->aSetLayout;
    if(vkCreatePipelineLayout(st->aDevice, &plci, 0, &st->aPipelineLayout) != VK_SUCCESS) {
        st->aPipelineLayout = VK_NULL_HANDLE;
        return false;
    }

    std::vector<uint32_t> compSpv;
    if(!vkLoadSpvFile("assets/shaders/gn3d_particle.comp.spv", &compSpv)) {
        fprintf(stderr, "[GN_Vk] 粒子计算着色器加载失败: gn3d_particle.comp.spv\n");
        return false;
    }
    st->aPipeline = st->aCreatePipe(compSpv.data(), (uint32_t)(compSpv.size() * sizeof(uint32_t)),
                                    st->aPipelineLayout, st->aPipeUser);
    return st->aPipeline != VK_NULL_HANDLE;
}

bool createParticleCommandBuffer(sParticleSim *st) {
    VkCommandBufferAllocateInfo cbai{}; cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = st->aCmdPool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    if(vkAllocateCommandBuffers(st->aDevice, &cbai, &st->aCmd) != VK_SUCCESS) {
        st->aCmd = VK_NULL_HANDLE;
        return false;
    }
    VkFenceCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if(vkCreateFence(st->aDevice, &fci, 0, &st->aFence) != VK_SUCCESS) {
        st->aFence = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

void writeSimDescriptorSet(sParticleSim *st) {
    if(st->aSet == VK_NULL_HANDLE) return;
    VkDescriptorBufferInfo ubo = {};
    ubo.buffer = st->aUboBuffer;
    ubo.offset = 0;
    ubo.range = sizeof(sPARTICLE_SIM_UBO);
    VkDescriptorBufferInfo ssbo = {};
    ssbo.buffer = st->aBuffer;
    ssbo.offset = 0;
    ssbo.range = VK_WHOLE_SIZE;
    VkWriteDescriptorSet writes[2]{}; writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = st->aSet;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[0].descriptorCount = 1;
    writes[0].pBufferInfo = &ubo;
    writes[1].dstSet = st->aSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &ssbo;
    vkUpdateDescriptorSets(st->aDevice, 2, writes, 0, 0);
}

} // namespace

void particleSimReleaseBuffers(sParticleSim *st) {
    if(!st) return;
    if(!st->aDevice) {
        st->aBuffer = VK_NULL_HANDLE;
        st->aMemory = VK_NULL_HANDLE;
        st->aUboBuffer = VK_NULL_HANDLE;
        st->aUboMemory = VK_NULL_HANDLE;
        st->aMapped = nullptr;
        st->aUboMapped = nullptr;
        st->aCapacity = 0;
        return;
    }
    if(st->aSet != VK_NULL_HANDLE && st->aPool) {
        vkFreeDescriptorSets(st->aDevice, st->aPool, 1, &st->aSet);
    }
    st->aSet = VK_NULL_HANDLE;
    if(st->aBuffer != VK_NULL_HANDLE) vkDestroyBuffer(st->aDevice, st->aBuffer, 0);
    if(st->aMemory != VK_NULL_HANDLE) vkFreeMemory(st->aDevice, st->aMemory, 0);
    if(st->aUboBuffer != VK_NULL_HANDLE) vkDestroyBuffer(st->aDevice, st->aUboBuffer, 0);
    if(st->aUboMemory != VK_NULL_HANDLE) vkFreeMemory(st->aDevice, st->aUboMemory, 0);
    st->aBuffer = VK_NULL_HANDLE;
    st->aMemory = VK_NULL_HANDLE;
    st->aUboBuffer = VK_NULL_HANDLE;
    st->aUboMemory = VK_NULL_HANDLE;
    st->aMapped = nullptr;
    st->aUboMapped = nullptr;
    st->aCapacity = 0;
    st->aCountHint = 0;
}

bool particleSimInit(sParticleSim *st, VkDevice device, VkPhysicalDevice physical,
                     VkDescriptorPool pool, VkCommandPool cmdPool, VkQueue queue,
                     fnComputePipeCreate createPipe, void *user, uint32_t stride) {
    if(!st || device == VK_NULL_HANDLE || !createPipe || stride == 0) return false;
    if(st->aPipeline != VK_NULL_HANDLE) return true;
    st->aDevice = device;
    st->aPhysical = physical;
    st->aPool = pool;
    st->aCmdPool = cmdPool;
    st->aQueue = queue;
    st->aStride = stride;
    st->aCreatePipe = createPipe;
    st->aPipeUser = user;
    if(!createParticlePipeline(st) || !createParticleCommandBuffer(st)) {
        particleSimDestroy(st);
        return false;
    }
    return true;
}

void particleSimDestroy(sParticleSim *st) {
    if(!st) return;
    particleSimReleaseBuffers(st);
    if(st->aDevice) {
        if(st->aFence != VK_NULL_HANDLE) {
            vkDestroyFence(st->aDevice, st->aFence, 0);
        }
        if(st->aCmd != VK_NULL_HANDLE && st->aCmdPool) {
            vkFreeCommandBuffers(st->aDevice, st->aCmdPool, 1, &st->aCmd);
        }
        if(st->aPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(st->aDevice, st->aPipelineLayout, 0);
        }
        if(st->aSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(st->aDevice, st->aSetLayout, 0);
        }
    }
    st->aFence = VK_NULL_HANDLE;
    st->aCmd = VK_NULL_HANDLE;
    st->aPipelineLayout = VK_NULL_HANDLE;
    st->aSetLayout = VK_NULL_HANDLE;
    st->aPipeline = VK_NULL_HANDLE; // 管线归引擎管线缓存所有
}

bool particleSimCreate(sParticleSim *st, uint32_t capacity, const sParticleSimParams &params) {
    if(!st || st->aDevice == VK_NULL_HANDLE || st->aPipeline == VK_NULL_HANDLE) return false;
    if(capacity == 0) return false;
    particleSimReleaseBuffers(st); // 允许重复 Create：先释放旧系统

    const VkDeviceSize bytes = (VkDeviceSize)capacity * st->aStride;
    vkMemCreateBuffer(st->aDevice, st->aPhysical, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &st->aBuffer, &st->aMemory);
    if(st->aBuffer == VK_NULL_HANDLE || st->aMemory == VK_NULL_HANDLE) {
        particleSimReleaseBuffers(st);
        return false;
    }
    if(vkMapMemory(st->aDevice, st->aMemory, 0, VK_WHOLE_SIZE, 0, &st->aMapped) != VK_SUCCESS) {
        st->aMapped = nullptr;
        particleSimReleaseBuffers(st);
        return false;
    }
    memset(st->aMapped, 0, (size_t)bytes); // 全部空槽，避免未初始化数据被绘制

    vkMemCreateBuffer(st->aDevice, st->aPhysical, sizeof(sPARTICLE_SIM_UBO),
                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                      &st->aUboBuffer, &st->aUboMemory);
    if(st->aUboBuffer == VK_NULL_HANDLE || st->aUboMemory == VK_NULL_HANDLE ||
       vkMapMemory(st->aDevice, st->aUboMemory, 0, VK_WHOLE_SIZE, 0, &st->aUboMapped) !=
           VK_SUCCESS) {
        st->aUboMapped = nullptr;
        particleSimReleaseBuffers(st);
        return false;
    }

    VkDescriptorSetAllocateInfo dai{}; dai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dai.descriptorPool = st->aPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts = &st->aSetLayout;
    if(vkAllocateDescriptorSets(st->aDevice, &dai, &st->aSet) != VK_SUCCESS) {
        st->aSet = VK_NULL_HANDLE;
        particleSimReleaseBuffers(st);
        return false;
    }
    writeSimDescriptorSet(st);

    st->aCapacity = capacity;
    st->aCountHint = capacity;
    st->aParams = params;
    st->aSimTime = 0.0f;
    return true;
}

bool particleSimUpload(sParticleSim *st, const void *particles, uint32_t count, uint32_t offset) {
    if(!st || !st->aMapped || !particles || count == 0) return false;
    if(offset > st->aCapacity || count > st->aCapacity - offset) return false;
    const size_t bytes = (size_t)count * st->aStride;
    memcpy((unsigned char *)st->aMapped + (size_t)offset * st->aStride, particles, bytes);
    return true;
}

bool particleSimStep(sParticleSim *st, float dt) {
    if(!st || !st->aMapped || !st->aUboMapped || !st->aBuffer) return false;
    if(st->aPipeline == VK_NULL_HANDLE || st->aCmd == VK_NULL_HANDLE ||
       st->aFence == VK_NULL_HANDLE) {
        return false;
    }
    if(!(dt > 0.0f) || !std::isfinite(dt)) return false;
    const uint32_t count = st->aCountHint;
    if(count == 0) return false;

    // 重力/阻尼来自创建时参数；dt 与本次粒子数逐帧更新。
    sPARTICLE_SIM_UBO &ubo = *(sPARTICLE_SIM_UBO *)st->aUboMapped;
    ubo.aGravity[0] = st->aParams.aGravity[0];
    ubo.aGravity[1] = st->aParams.aGravity[1];
    ubo.aGravity[2] = st->aParams.aGravity[2];
    ubo.aGravity[3] = dt;
    ubo.aParams[0] = st->aParams.aDrag;
    ubo.aParams[1] = st->aSimTime;
    ubo.aParams[2] = (float)count;
    ubo.aParams[3] = 0.0f;

    VkCommandBufferBeginInfo cbbi{}; cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(vkBeginCommandBuffer(st->aCmd, &cbbi) != VK_SUCCESS) return false;

    VkBufferMemoryBarrier barriers[2]{}; barriers[0].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER; barriers[1].sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
    barriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barriers[0].buffer = st->aBuffer;
    barriers[0].offset = 0;
    barriers[0].size = VK_WHOLE_SIZE;
    barriers[0].srcAccessMask = VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT;
    barriers[0].dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(st->aCmd,
                         VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, 0, 1, &barriers[0], 0, 0);

    vkCmdBindPipeline(st->aCmd, VK_PIPELINE_BIND_POINT_COMPUTE, st->aPipeline);
    vkCmdBindDescriptorSets(st->aCmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            st->aPipelineLayout, 0, 1, &st->aSet, 0, 0);
    const uint32_t groups = (count + PARTICLE_WORKGROUP_SIZE - 1) / PARTICLE_WORKGROUP_SIZE;
    vkCmdDispatch(st->aCmd, groups, 1, 1);

    // compute 写 → 后续图形读 / 主机回读：同一队列内已提交顺序可用，这里补齐内存依赖。
    barriers[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barriers[1].buffer = st->aBuffer;
    barriers[1].offset = 0;
    barriers[1].size = VK_WHOLE_SIZE;
    barriers[1].srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barriers[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(st->aCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                         0, 0, 0, 1, &barriers[1], 0, 0);

    if(vkEndCommandBuffer(st->aCmd) != VK_SUCCESS) return false;

    VkSubmitInfo si{}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &st->aCmd;
    vkResetFences(st->aDevice, 1, &st->aFence);
    if(vkQueueSubmit(st->aQueue, 1, &si, st->aFence) != VK_SUCCESS) return false;
    const VkResult wait = vkWaitForFences(st->aDevice, 1, &st->aFence, VK_TRUE, 2000000000ull);
    if(wait != VK_SUCCESS) {
        fprintf(stderr, "[GN_Vk] 粒子 compute 等待超时: %d\n", (int)wait);
        return false;
    }
    st->aSimTime += dt;
    return true;
}

void *particleSimData(sParticleSim *st, uint32_t *outCount) {
    if(outCount) *outCount = st ? st->aCapacity : 0;
    if(!st || !st->aMapped) return nullptr;
    return st->aMapped;
}

VkBuffer particleSimBuffer(const sParticleSim *st) { return st ? st->aBuffer : VK_NULL_HANDLE; }

} // namespace GNg
