// vkBindingLayoutGpu.cpp — canonical 绑定表 → VkDescriptorSetLayout（P2b 基础设施砖）。
#include <GN.h>
#include "vkBindingLayoutGpu.h"
#include "vkBindingLayout.h"

#include <cstring>

namespace GN3d {
namespace {

// CPU 镜像枚举 → 真实 VkDescriptorType。注意 eVK_DESC_COMBINED_IMAGE_SAMPLER 的镜像值
// 是 100（标签），而真实 VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER 是 1，必须显式映射。
VkDescriptorType MapDescriptorType(uint32_t mirror) {
    switch(mirror) {
    case eVK_DESC_UNIFORM_BUFFER: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    case eVK_DESC_STORAGE_BUFFER: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    case eVK_DESC_COMBINED_IMAGE_SAMPLER: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    default: return VK_DESCRIPTOR_TYPE_MAX_ENUM;
    }
}

VkShaderStageFlags MapStageFlags(uint32_t mirror) {
    VkShaderStageFlags flags = 0;
    if(mirror & eVK_STAGE_VERTEX) flags |= VK_SHADER_STAGE_VERTEX_BIT;
    if(mirror & eVK_STAGE_FRAGMENT) flags |= VK_SHADER_STAGE_FRAGMENT_BIT;
    return flags;
}

// 由一张 binding 表创建单个 VkDescriptorSetLayout；表空/类型非法返回 VK_NULL_HANDLE。
VkDescriptorSetLayout CreateLayoutFromTable(VkDevice device, const sVK_BINDING *table,
                                            uint32_t count) {
    if(!table || count == 0) return VK_NULL_HANDLE;
    VkDescriptorSetLayoutBinding bindings[16];
    if(count > 16) return VK_NULL_HANDLE;
    for(uint32_t i = 0; i < count; ++i) {
        const VkDescriptorType type = MapDescriptorType(table[i].aDescriptorType);
        if(type == VK_DESCRIPTOR_TYPE_MAX_ENUM) return VK_NULL_HANDLE;
        bindings[i] = VkDescriptorSetLayoutBinding{};
        bindings[i].binding = table[i].aBinding;
        bindings[i].descriptorType = type;
        bindings[i].descriptorCount = table[i].aArrayCount ? table[i].aArrayCount : 1u;
        bindings[i].stageFlags = MapStageFlags(table[i].aStageFlags);
    }
    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.bindingCount = count;
    info.pBindings = bindings;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    if(vkCreateDescriptorSetLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return layout;
}

void DestroyOne(VkDevice device, VkDescriptorSetLayout &layout) {
    if(layout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device, layout, nullptr);
        layout = VK_NULL_HANDLE;
    }
}

} // namespace

bool CreateCanonicalBindingLayouts(VkDevice device, sVK_BINDING_LAYOUTS &out) {
    std::memset(&out, 0, sizeof(out));
    if(device == VK_NULL_HANDLE) return false;

    uint32_t sceneCount = 0, materialCount = 0, shadowCount = 0;
    const sVK_BINDING *scene = CanonicalSceneBindings(&sceneCount);
    const sVK_BINDING *material = CanonicalMaterialBindings(&materialCount);
    const sVK_BINDING *skinUbo = CanonicalSkinBinding(eSKIN_UBO);
    const sVK_BINDING *skinSsbo = CanonicalSkinBinding(eSKIN_SSBO);
    const sVK_BINDING *shadow = ShadowBindings(&shadowCount);

    out.aScene = CreateLayoutFromTable(device, scene, sceneCount);
    out.aMaterial = CreateLayoutFromTable(device, material, materialCount);
    out.aSkinUbo = CreateLayoutFromTable(device, skinUbo, skinUbo ? 1u : 0u);
    out.aSkinSsbo = CreateLayoutFromTable(device, skinSsbo, skinSsbo ? 1u : 0u);
    out.aShadow = CreateLayoutFromTable(device, shadow, shadowCount);

    if(out.aScene && out.aMaterial && out.aSkinUbo && out.aSkinSsbo && out.aShadow)
        return true;
    DestroyCanonicalBindingLayouts(device, out);
    return false;
}

void DestroyCanonicalBindingLayouts(VkDevice device, sVK_BINDING_LAYOUTS &layouts) {
    if(device == VK_NULL_HANDLE) {
        std::memset(&layouts, 0, sizeof(layouts));
        return;
    }
    DestroyOne(device, layouts.aScene);
    DestroyOne(device, layouts.aMaterial);
    DestroyOne(device, layouts.aSkinUbo);
    DestroyOne(device, layouts.aSkinSsbo);
    DestroyOne(device, layouts.aShadow);
}

namespace {

// 由若干描述符布局 + 一段 push constant 建 VkPipelineLayout。
VkPipelineLayout CreatePipelineLayout(VkDevice device, const VkDescriptorSetLayout *sets,
                                      uint32_t setCount, uint32_t pushBytes) {
    VkPushConstantRange range{};
    range.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    range.offset = 0;
    range.size = pushBytes;
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = setCount;
    info.pSetLayouts = sets;
    info.pushConstantRangeCount = pushBytes ? 1u : 0u;
    info.pPushConstantRanges = pushBytes ? &range : nullptr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if(vkCreatePipelineLayout(device, &info, nullptr, &layout) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return layout;
}

void DestroyPipelineLayout(VkDevice device, VkPipelineLayout &layout) {
    if(layout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device, layout, nullptr);
        layout = VK_NULL_HANDLE;
    }
}

} // namespace

bool CreateCanonicalPipelineLayouts(VkDevice device, const sVK_BINDING_LAYOUTS &layouts,
                                    sVK_BINDING_PIPELINE_LAYOUTS &out) {
    std::memset(&out, 0, sizeof(out));
    if(device == VK_NULL_HANDLE) return false;
    if(!layouts.aScene || !layouts.aMaterial || !layouts.aSkinUbo || !layouts.aSkinSsbo ||
       !layouts.aShadow)
        return false;

    const VkDescriptorSetLayout staticSets[2] = {layouts.aScene, layouts.aMaterial};
    const VkDescriptorSetLayout skinUboSets[3] = {layouts.aScene, layouts.aMaterial, layouts.aSkinUbo};
    const VkDescriptorSetLayout skinSsboSets[3] = {layouts.aScene, layouts.aMaterial, layouts.aSkinSsbo};
    const VkDescriptorSetLayout shadowSets[1] = {layouts.aShadow};

    out.aStatic = CreatePipelineLayout(device, staticSets, 2u, 128u);
    out.aSkinnedUbo = CreatePipelineLayout(device, skinUboSets, 3u, 128u);
    out.aSkinnedSsbo = CreatePipelineLayout(device, skinSsboSets, 3u, 128u);
    out.aShadow = CreatePipelineLayout(device, shadowSets, 1u, 64u); // 阴影仅模型矩阵

    if(out.aStatic && out.aSkinnedUbo && out.aSkinnedSsbo && out.aShadow) return true;
    DestroyCanonicalPipelineLayouts(device, out);
    return false;
}

void DestroyCanonicalPipelineLayouts(VkDevice device, sVK_BINDING_PIPELINE_LAYOUTS &layouts) {
    if(device == VK_NULL_HANDLE) {
        std::memset(&layouts, 0, sizeof(layouts));
        return;
    }
    DestroyPipelineLayout(device, layouts.aStatic);
    DestroyPipelineLayout(device, layouts.aSkinnedUbo);
    DestroyPipelineLayout(device, layouts.aSkinnedSsbo);
    DestroyPipelineLayout(device, layouts.aShadow);
}

} // namespace GN3d