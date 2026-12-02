// src/graphics/_Vulkan/vkRtGiPass.cpp — P0.1：RT-GI 接入引擎延迟光照路径。
//
// GN_VkRtGiPass(viewProj, cameraPos) 在 GN_VkSSGIPass 之后、GN_VkDeferredLighting 之前调用：
//   1. 用逆 viewProj 反解相机基，调 GN_VkRtGiRender（trace→时域→空域）；
//   2. 把 RGBA8 输出缓冲拷到一张全分辨率 RGBA8 image；
//   3. 把延迟光照 binding 13 指向该 image（替换 SSGI 去噪结果）。
// 关闭时把 binding 13 还原为 SSGI 去噪视图。着色器无需改动（仍读 ssgiTex.rgb）。
//
// 边界（v1）：
//   * RT-GI 输出是 RGBA8（[0,1]），比 SSGI 的 RGBA16F HDR 动态范围低；
//   * 场景 AS 需调用方先 GN_VkRayQueryBeginScene/AddMesh/EndScene 构建；
//   * rayQuerySupported=false 或 AS 未就绪时 Pass 直接返回（走 SSGI 回退）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkRtGi.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace GNg {
namespace {

struct sRtGiPassState {
    bool enabled = false;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    uint32_t width = 0;
    uint32_t height = 0;
    bool boundToRt = false; // binding 13 当前是否指向 RT image
};

sRtGiPassState s_pass;

bool createImage(uint32_t w, uint32_t h) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.extent = {w, h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if(vkCreateImage(GN_Vk.device, &ii, nullptr, &s_pass.image) != VK_SUCCESS) return false;
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(GN_Vk.device, s_pass.image, &req);
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = FindMemType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if(vkAllocateMemory(GN_Vk.device, &mai, nullptr, &s_pass.memory) != VK_SUCCESS) return false;
    vkBindImageMemory(GN_Vk.device, s_pass.image, s_pass.memory, 0);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = s_pass.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if(vkCreateImageView(GN_Vk.device, &vi, nullptr, &s_pass.view) != VK_SUCCESS) return false;
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = VK_FILTER_LINEAR;
    si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if(vkCreateSampler(GN_Vk.device, &si, nullptr, &s_pass.sampler) != VK_SUCCESS) return false;
    s_pass.width = w;
    s_pass.height = h;
    return true;
}

void destroyImage() {
    if(s_pass.sampler) vkDestroySampler(GN_Vk.device, s_pass.sampler, nullptr);
    if(s_pass.view) vkDestroyImageView(GN_Vk.device, s_pass.view, nullptr);
    if(s_pass.image) vkDestroyImage(GN_Vk.device, s_pass.image, nullptr);
    if(s_pass.memory) vkFreeMemory(GN_Vk.device, s_pass.memory, nullptr);
    s_pass.sampler = VK_NULL_HANDLE;
    s_pass.view = VK_NULL_HANDLE;
    s_pass.image = VK_NULL_HANDLE;
    s_pass.memory = VK_NULL_HANDLE;
    s_pass.width = 0;
    s_pass.height = 0;
}

// 把延迟 binding 13 指向给定视图（RT image 或 SSGI 去噪视图）。
void bindGiSource(VkImageView view, VkSampler sampler) {
    if(!GN_Vk.deferredLightDescriptorSet || !view) return;
    VkDescriptorImageInfo info{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = GN_Vk.deferredLightDescriptorSet;
    w.dstBinding = 13;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &info;
    vkUpdateDescriptorSets(GN_Vk.device, 1, &w, 0, nullptr);
}

sVEC3 norm3(const sVEC3 &v) {
    const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    if(len < 1e-8f) return sVEC3{0, 0, -1};
    return sVEC3{v.x / len, v.y / len, v.z / len};
}

sVEC3 cross3(const sVEC3 &a, const sVEC3 &b) {
    return sVEC3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// 用逆 viewProj 把 NDC 点反投影到世界，反解相机 fwd/right/up。
void deriveCameraBasis(const sMAT44 &vp, const sVEC3 &eye, sRtGiParams *out) {
    sMAT44 inv;
    Mat44Inverse(&inv, &vp);
    auto unproject = [&](float nx, float ny, float nz) -> sVEC3 {
        const float x = inv.m[0] * nx + inv.m[4] * ny + inv.m[8] * nz + inv.m[12];
        const float y = inv.m[1] * nx + inv.m[5] * ny + inv.m[9] * nz + inv.m[13];
        const float z = inv.m[2] * nx + inv.m[6] * ny + inv.m[10] * nz + inv.m[14];
        const float w = inv.m[3] * nx + inv.m[7] * ny + inv.m[11] * nz + inv.m[15];
        const float iw = (std::fabs(w) > 1e-8f) ? 1.0f / w : 0.0f;
        return sVEC3{x * iw, y * iw, z * iw};
    };
    const sVEC3 center = unproject(0.0f, 0.0f, 0.5f);
    const sVEC3 rightPt = unproject(1.0f, 0.0f, 0.5f);
    const sVEC3 fwd = norm3(sVEC3{center.x - eye.x, center.y - eye.y, center.z - eye.z});
    const sVEC3 right = norm3(sVEC3{rightPt.x - center.x, rightPt.y - center.y, rightPt.z - center.z});
    // 用叉积保证正交右手基（Vulkan NDC y 向下已在 unproject 里体现）。
    sVEC3 up = norm3(cross3(right, fwd));
    out->fwd[0] = fwd.x; out->fwd[1] = fwd.y; out->fwd[2] = fwd.z; out->fwd[3] = 0.0f;
    out->right[0] = right.x; out->right[1] = right.y; out->right[2] = right.z; out->right[3] = 0.0f;
    out->up[0] = up.x; out->up[1] = up.y; out->up[2] = up.z; out->up[3] = 0.0f;
}

} // namespace

void GN_VkSetRtGiEnabled(bool enabled) {
    s_pass.enabled = enabled;
    if(!enabled && s_pass.boundToRt) {
        if(ssgiDenoisedViewForGi())
            bindGiSource(ssgiDenoisedViewForGi(), ssgiSamplerForGi());
        s_pass.boundToRt = false;
    }
}

bool GN_VkRtGiEnabled() {
    return s_pass.enabled;
}

void GN_VkRtGiPass(const sMAT44 *viewProj, const sVEC3 *cameraPos) {
    if(!GN_Vk.initialized || !s_pass.enabled || !viewProj || !cameraPos) return;
    if(!GN_Vk.rayQuerySupported || !GN_VkRayQuerySceneReady()) return;
    if(GN_Vk.in3DPass) {
        vkCmdEndRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame]);
        GN_Vk.in3DPass = false;
        GN_Vk.inRenderPass = false;
    }

    const uint32_t w = GN_Vk.swapchainExtent.width;
    const uint32_t h = GN_Vk.swapchainExtent.height;
    if(w == 0 || h == 0) return;

    if(!GN_VkRtGiReady()) {
        if(!GN_VkRtGiCreate((int)w, (int)h)) return;
    }
    if(s_pass.width != w || s_pass.height != h) {
        destroyImage();
        if(!createImage(w, h)) return;
    }

    sRtGiParams params{};
    params.eye[0] = cameraPos->x;
    params.eye[1] = cameraPos->y;
    params.eye[2] = cameraPos->z;
    params.eye[3] = 1.0f;
    deriveCameraBasis(*viewProj, *cameraPos, &params);
    params.cam[0] = 1.0f; // tanHalfFov（v1 近似；真机由场景层给精确 fov）
    params.cam[1] = (float)w / (float)h;
    params.cam[2] = (float)w;
    params.cam[3] = (float)h;
    params.sunDir[0] = 0.5f; params.sunDir[1] = 0.8f; params.sunDir[2] = 0.3f; params.sunDir[3] = 1.0f;
    params.misc[0] = 1.0f; // sampleCount
    params.misc[1] = (float)(GN_Vk.currentFrame + 1);
    params.misc[2] = 2.0f; // bounces
    params.misc[3] = 1.0f; // skyIntensity

    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    GN_VkRtGiRender(cb, &params, 3, 0.5f, 0.5f, 1.0f);

    // 拷贝 RGBA8 输出缓冲 → image（TRANSFER_DST → SHADER_READ）。
    VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toDst.srcAccessMask = 0;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.image = s_pass.image;
    toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toDst);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cb, GN_VkRtGiOutput(), s_pass.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    VkImageMemoryBarrier toRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toRead.image = s_pass.image;
    toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toRead);

    // binding 13 → RT image（在延迟 pass 绑定描述符之前更新，安全）。
    bindGiSource(s_pass.view, s_pass.sampler);
    s_pass.boundToRt = true;
    GN_Vk.inRenderPass = false;
}

void GN_VkRtGiPassShutdown() {
    if(GN_Vk.device == VK_NULL_HANDLE) { s_pass = sRtGiPassState(); return; }
    destroyImage();
    s_pass = sRtGiPassState();
}

} // namespace GNg