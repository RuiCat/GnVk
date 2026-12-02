// vkPostProcess.cpp — L1 后处理 UBO：POST 参数上传与 composite 描述符 binding 2 绑定。
//
// 契约：POST UBO 32 B（GN3d::sPOST_UBO / gn3d_composite.frag 的 POST_UBO），
// 由 GN_VkSetPost / GN_VkSetExposure / GN_VkSetTonemapMode 写入；composite pass 采样。
// 缓冲不存在时所有 setter 静默忽略（初始化早于 GN_Vk.initialized，不检查该标志）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkUboBuf.h"   // V0：持久 UBO 缓冲原语（B1-2）
#include "vkDescUtil.h" // V0：描述符写入助手（B1-2）

#include <cstring>

namespace GNg {

namespace {

sUboBuf s_postBuf; // B1-2：缓冲生命周期交给 V0 原语；本文件只管 POST 语义
GN3d::sPOST_UBO s_postUbo = GN3d::makeDefaultPostUbo();

bool isSrgbSwapchainFormat(VkFormat format) {
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
}

void writePostUbo() {
    // sRGB 交换链由硬件编码；非 sRGB（UNORM/float）由 composite 显式编码。
    s_postUbo.srgbEncode = isSrgbSwapchainFormat(GN_Vk.swapchainFormat) ? 0.0f : 1.0f;
    uboBufWrite(&s_postBuf, &s_postUbo, sizeof(s_postUbo));
}

void bindPostDescriptor() {
    vkWriteDescriptorBuffer(GN_Vk.device, GN_Vk.compositeDescriptorSet, 2, s_postBuf.aBuffer,
                            0, sizeof(s_postUbo), VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
}

} // namespace

void init3DPost() {
    if(!GN_Vk.device) return; // 早于 GN_Vk.initialized 置位
    if(!uboBufCreate(&s_postBuf, GN_Vk.device, GN_Vk.physicalDevice, sizeof(s_postUbo))) return;
    writePostUbo();
    bindPostDescriptor();
}

void destroy3DPost() {
    uboBufDestroy(&s_postBuf);
}

bool GN_VkSetPost(const GN3d::sPOST_UBO &ubo) {
    GN3d::sPOST_UBO fixed;
    const bool valid = GN3d::validatePostUbo(ubo, &fixed);
    s_postUbo = fixed;
    writePostUbo();
    return valid;
}

bool isPostReady() {
    return s_postBuf.aBuffer != VK_NULL_HANDLE && s_postBuf.aMapped != nullptr;
}

bool GN_VkGetPost(GN3d::sPOST_UBO *out) {
    if(!out) return false;
    *out = s_postUbo;
    return s_postBuf.aBuffer != VK_NULL_HANDLE;
}

void GN_VkSetExposure(float ev) {
    if(!(ev > -10.0f)) ev = -10.0f; // 同时处理 NaN
    if(ev > 10.0f) ev = 10.0f;
    s_postUbo.ev = ev;
    s_postUbo.exposure = GN3d::exposureScaleFromEv(ev);
    writePostUbo();
}

void GN_VkSetBloom(float intensity, float threshold, float knee) {
    if(!(intensity >= 0.0f)) intensity = 0.0f; // 同时处理 NaN
    if(!(threshold >= 0.0f)) threshold = 0.0f;
    if(!(knee >= 0.0f)) knee = 0.0f;
    s_postUbo.bloomIntensity = intensity;
    s_postUbo.bloomThreshold = threshold;
    s_postUbo.bloomKnee = knee;
    writePostUbo();
}

void GN_VkSetTonemapMode(int32_t mode) {
    if(mode < GN3d::eTONEMAP_NONE || mode > GN3d::eTONEMAP_ACES) {
        mode = GN3d::eTONEMAP_ACES;
    }
    s_postUbo.tonemapMode = mode;
    writePostUbo();
}

void GN_VkSetFxaa(bool enabled) {
    s_postUbo.fxaa = enabled ? 1.0f : 0.0f;
    writePostUbo();
}

} // namespace GNg
