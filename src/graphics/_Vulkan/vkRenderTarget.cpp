/****************************************************************************
 *  GN_mini — Vulkan 渲染目标（离屏 RT）
 *  职责：sIMAGE 渲染目标入口（BeginRender/EndRender/RenderTargetGet）、
 *        RT render pass/framebuffer 创建与切回主 pass、RT 资源销毁。
 *  2026-11-26 自 GN_Vk.cpp move-only 拆出（REFACTOR_PLAN §13 B2）。
 ****************************************************************************/
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include <cstring>

namespace GNg {

// B7-2（2026-11-26）：RT 状态已收敛进 GN_Vk.sRtRes（rtRenderPass/rtFramebuffer/
// activeRT/rtInProgress，vkContext.inc）；销毁仍走 vkRenderTargetShutdown（设备销毁之前）。

static VkRenderPass CreateRTRenderPass() {
    VkAttachmentDescription ad = {};
    ad.format = VK_FORMAT_R8G8B8A8_UNORM;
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
    VkRenderPassCreateInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 1;
    rpi.pAttachments = &ad;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    VkRenderPass rp;
    VkResult res = vkCreateRenderPass(GN_Vk.device, &rpi, 0, &rp);
    VkCheck(res, "vkCreateRenderPass in CreateRTRenderPass");
    return rp;
}

// P5：RT pass/管线按 (samples,is3d,load) 变体缓存。MSAA 用独立多重采样图 + resolve 到目标图；
// is3d 加 D32 深度附件（2D 管线深度测试关，深度基础设施就位；3D 网格绘制入口接 RT 留后续，如实登记）。
// 边界登记：MSAA+LOAD 组合退化为 CLEAR（多重采样瞬态缓冲无法继承旧内容）。
static VkRenderPass CreateRTVariantPass(int samples, bool is3d, bool load) {
    VkAttachmentDescription atts[3] = {};
    VkAttachmentReference colorRef{}, resolveRef{}, depthRef{};
    uint32_t n = 0;
    if(samples > 1) {
        atts[n].format = VK_FORMAT_R8G8B8A8_UNORM;
        atts[n].samples = (VkSampleCountFlagBits)samples;
        atts[n].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; // MSAA+LOAD 退化 CLEAR（登记）
        atts[n].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[n].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[n].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorRef.attachment = n; colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        n++;
    }
    atts[n].format = VK_FORMAT_R8G8B8A8_UNORM;
    atts[n].samples = VK_SAMPLE_COUNT_1_BIT;
    atts[n].loadOp = (load && samples == 1) ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    atts[n].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    atts[n].initialLayout = (load && samples == 1) ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    atts[n].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if(samples > 1) {
        resolveRef.attachment = n; resolveRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    } else {
        colorRef.attachment = n; colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    n++;
    if(is3d) {
        atts[n].format = VK_FORMAT_D32_SFLOAT;
        atts[n].samples = (VkSampleCountFlagBits)samples;
        atts[n].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        atts[n].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[n].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[n].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[n].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        atts[n].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthRef.attachment = n; depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        n++;
    }
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = 1;
    sp.pColorAttachments = &colorRef;
    sp.pResolveAttachments = samples > 1 ? &resolveRef : nullptr;
    sp.pDepthStencilAttachment = is3d ? &depthRef : nullptr;
    VkRenderPassCreateInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = n;
    rpi.pAttachments = atts;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sp;
    VkRenderPass rp = VK_NULL_HANDLE;
    VkCheck(vkCreateRenderPass(GN_Vk.device, &rpi, 0, &rp), "vkCreateRenderPass RT variant");
    return rp;
}

// MSAA 颜色图 / is3d 深度图：按尺寸缓存（BeginFrame fence 后重建安全）
static bool EnsureRTAuxImages(int w, int h, int samples, bool is3d) {
    if(samples > 1) {
        if(GN_Vk.rtMsaaImage && GN_Vk.rtMsaaW == w && GN_Vk.rtMsaaH == h && GN_Vk.rtMsaaSamples == samples) goto depth;
        if(GN_Vk.rtMsaaView) { vkDestroyImageView(GN_Vk.device, GN_Vk.rtMsaaView, 0); GN_Vk.rtMsaaView = VK_NULL_HANDLE; }
        if(GN_Vk.rtMsaaImage) { vkDestroyImage(GN_Vk.device, GN_Vk.rtMsaaImage, 0); GN_Vk.rtMsaaImage = VK_NULL_HANDLE; }
        if(GN_Vk.rtMsaaMemory) { vkFreeMemory(GN_Vk.device, GN_Vk.rtMsaaMemory, 0); GN_Vk.rtMsaaMemory = VK_NULL_HANDLE; }
        {
            VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            ii.imageType = VK_IMAGE_TYPE_2D;
            ii.extent = {(uint32_t)w, (uint32_t)h, 1};
            ii.mipLevels = 1; ii.arrayLayers = 1;
            ii.format = VK_FORMAT_R8G8B8A8_UNORM;
            ii.tiling = VK_IMAGE_TILING_OPTIMAL;
            ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            ii.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
            ii.samples = (VkSampleCountFlagBits)samples;
            if(vkCreateImage(GN_Vk.device, &ii, 0, &GN_Vk.rtMsaaImage) != VK_SUCCESS) return false;
            VkMemoryRequirements mr; vkGetImageMemoryRequirements(GN_Vk.device, GN_Vk.rtMsaaImage, &mr);
            VkMemoryAllocateInfo ai{}; ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = mr.size;
            ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if(vkAllocateMemory(GN_Vk.device, &ai, 0, &GN_Vk.rtMsaaMemory) != VK_SUCCESS) return false;
            vkBindImageMemory(GN_Vk.device, GN_Vk.rtMsaaImage, GN_Vk.rtMsaaMemory, 0);
            VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vi.image = GN_Vk.rtMsaaImage; vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = VK_FORMAT_R8G8B8A8_UNORM;
            vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
            if(vkCreateImageView(GN_Vk.device, &vi, 0, &GN_Vk.rtMsaaView) != VK_SUCCESS) return false;
            GN_Vk.rtMsaaW = w; GN_Vk.rtMsaaH = h; GN_Vk.rtMsaaSamples = samples;
        }
    }
depth:
    if(is3d) {
        if(GN_Vk.rtDepthImage && GN_Vk.rtDepthW == w && GN_Vk.rtDepthH == h) return true;
        if(GN_Vk.rtDepthView) { vkDestroyImageView(GN_Vk.device, GN_Vk.rtDepthView, 0); GN_Vk.rtDepthView = VK_NULL_HANDLE; }
        if(GN_Vk.rtDepthImage) { vkDestroyImage(GN_Vk.device, GN_Vk.rtDepthImage, 0); GN_Vk.rtDepthImage = VK_NULL_HANDLE; }
        if(GN_Vk.rtDepthMemory) { vkFreeMemory(GN_Vk.device, GN_Vk.rtDepthMemory, 0); GN_Vk.rtDepthMemory = VK_NULL_HANDLE; }
        VkImageCreateInfo ii{}; ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.extent = {(uint32_t)w, (uint32_t)h, 1};
        ii.mipLevels = 1; ii.arrayLayers = 1;
        ii.format = VK_FORMAT_D32_SFLOAT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        ii.samples = (VkSampleCountFlagBits)samples;
        if(vkCreateImage(GN_Vk.device, &ii, 0, &GN_Vk.rtDepthImage) != VK_SUCCESS) return false;
        VkMemoryRequirements mr; vkGetImageMemoryRequirements(GN_Vk.device, GN_Vk.rtDepthImage, &mr);
        VkMemoryAllocateInfo ai{}; ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = FindMemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if(vkAllocateMemory(GN_Vk.device, &ai, 0, &GN_Vk.rtDepthMemory) != VK_SUCCESS) return false;
        vkBindImageMemory(GN_Vk.device, GN_Vk.rtDepthImage, GN_Vk.rtDepthMemory, 0);
        VkImageViewCreateInfo vi{}; vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = GN_Vk.rtDepthImage; vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_D32_SFLOAT;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        vi.subresourceRange.levelCount = 1; vi.subresourceRange.layerCount = 1;
        if(vkCreateImageView(GN_Vk.device, &vi, 0, &GN_Vk.rtDepthView) != VK_SUCCESS) return false;
        GN_Vk.rtDepthW = w; GN_Vk.rtDepthH = h;
    }
    return true;
}

void BeginRTRenderPass() {
    if(!GN_Vk.activeRT || !GN_Vk.activeRT->vkImage || GN_Vk.rtInProgress) return;
    FlushVertexBatch();
    if(GN_Vk.inRenderPass) {
        vkCmdEndRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame]);
        GN_Vk.inRenderPass = false;
    }
    // P5：请求参数 → 变体（samples 钳制 1/2/4；isnew=false → LOAD 保留）
    int samples = (GN_Vk.rtReqMsaa == 2 || GN_Vk.rtReqMsaa == 4) ? GN_Vk.rtReqMsaa : 1;
    bool is3d = GN_Vk.rtReqIs3d;
    bool load = !GN_Vk.rtReqIsNew;
    int w = GN_Vk.activeRT->width, h = GN_Vk.activeRT->height;
    if(!EnsureRTAuxImages(w, h, samples, is3d)) {
        fprintf(stderr, "[GN_Vk] WARN: RT 辅助图像创建失败，回退单采样\n");
        samples = 1; is3d = false;
        if(!EnsureRTAuxImages(w, h, 1, false)) return;
    }
    int vi = -1;
    for(int i = 0; i < GN_Vk.rtVariantCount; ++i)
        if(GN_Vk.rtVariants[i].samples == samples && GN_Vk.rtVariants[i].is3d == is3d && GN_Vk.rtVariants[i].load == load) { vi = i; break; }
    if(vi < 0) {
        if(GN_Vk.rtVariantCount >= 8) { fprintf(stderr, "[GN_Vk] WARN: RT 变体缓存满\n"); return; }
        vi = GN_Vk.rtVariantCount++;
        GN_Vk.rtVariants[vi].samples = samples;
        GN_Vk.rtVariants[vi].is3d = is3d;
        GN_Vk.rtVariants[vi].load = load;
        GN_Vk.rtVariants[vi].pass = CreateRTVariantPass(samples, is3d, load);
        if(!create2DPipelineSet(GN_Vk.rtVariants[vi].pass, GN_Vk.rtVariants[vi].pipe, is3d, false, nullptr, samples))
            fprintf(stderr, "[GN_Vk] WARN: RT 变体管线组创建失败\n");
    }
    GN_Vk.rtCurVariant = vi;
    {
        VkImageMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = load ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = GN_Vk.activeRT->vkImage;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        b.srcAccessMask = load ? VK_ACCESS_SHADER_READ_BIT : 0;
        b.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(GN_Vk.commandBuffers[GN_Vk.currentFrame],
                             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             0, 0, 0, 0, 0, 1, &b);
    }
    if(GN_Vk.rtFramebuffer) vkDestroyFramebuffer(GN_Vk.device, GN_Vk.rtFramebuffer, 0);
    {
        VkImageView fbAtts[3];
        uint32_t na = 0;
        if(samples > 1) fbAtts[na++] = GN_Vk.rtMsaaView;
        fbAtts[na++] = GN_Vk.activeRT->vkImageView;
        if(is3d) fbAtts[na++] = GN_Vk.rtDepthView;
        VkFramebufferCreateInfo fci{}; fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fci.renderPass = GN_Vk.rtVariants[vi].pass;
        fci.attachmentCount = na;
        fci.pAttachments = fbAtts;
        fci.width = w; fci.height = h; fci.layers = 1;
        VkResult res = vkCreateFramebuffer(GN_Vk.device, &fci, 0, &GN_Vk.rtFramebuffer);
        VkCheck(res, "vkCreateFramebuffer in BeginRTRenderPass");
    }
    {
        VkClearValue cv[3];
        cv[0].color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        cv[1].color = {{0.0f, 0.0f, 0.0f, 0.0f}};
        cv[2].depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = GN_Vk.rtVariants[vi].pass;
        rpi.framebuffer = GN_Vk.rtFramebuffer;
        rpi.renderArea = {{0, 0}, {(uint32_t)w, (uint32_t)h}};
        rpi.clearValueCount = 3;
        rpi.pClearValues = cv;
        vkCmdBeginRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame], &rpi, VK_SUBPASS_CONTENTS_INLINE);
    }
    VkPipeline bindPipe = GN_Vk.rtVariants[vi].pipe[1] ? GN_Vk.rtVariants[vi].pipe[1] : GN_Vk.pipeline;
    vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, bindPipe);
    GN_Vk.lastPipeline = bindPipe;
    GN_Vk.lastBlendMode = 1;
    {
        VkRect2D sc;
        sc.offset.x = 0; sc.offset.y = 0;
        sc.extent.width = w; sc.extent.height = h;
        vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &sc);
    }
    {
        VkUBO ubo;
        float proj[16] = {2.0f / w, 0, 0, 0, 0, 2.0f / h, 0, 0, 0, 0, -1, 0, -1, -1, 0, 1};
        memcpy(ubo.proj, proj, sizeof(proj));
        void *data;
        vkMapMemory(GN_Vk.device, GN_Vk.uniformMemory, 0, sizeof(ubo), 0, &data);
        memcpy(data, &ubo, sizeof(ubo));
        vkUnmapMemory(GN_Vk.device, GN_Vk.uniformMemory);
    }
    GN_Vk.vertexCount = 0;
    GN_Vk.rtInProgress = true;
}

void EndRTRenderPass() {
    if(!GN_Vk.rtInProgress) return;
    FlushVertexBatch();
    vkCmdEndRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame]);
    {
        VkImageMemoryBarrier b{}; b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = GN_Vk.activeRT->vkImage;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.layerCount = 1;
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(GN_Vk.commandBuffers[GN_Vk.currentFrame],
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, 0, 0, 0, 1, &b);
    }
    {
        // P5 修复：RT 返回改用 overlay pass（颜色 LOAD 保留主帧内容 + stencil CLEAR）。
        // 旧实现用主 pass（loadOp=CLEAR）返回——每次 RT 往返把之前画的全清掉（既有隐患，
        // 多 RT 帧必炸）；overlay pass 的 initialLayout=swapFinalLayout 恰是主 pass 结束布局。
        VkClearValue cv[2];
        cv[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
        cv[1].depthStencil = {0.0f, 0};
        VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpi.renderPass = GN_Vk.renderPass2DOverlay;
        rpi.framebuffer = GN_Vk.framebuffers2DOverlay[GN_Vk.currentFrame];
        rpi.renderArea = {{0, 0}, GN_Vk.swapchainExtent};
        rpi.clearValueCount = 2;
        rpi.pClearValues = cv;
        vkCmdBeginRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame], &rpi, VK_SUBPASS_CONTENTS_INLINE);
    }
    vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipeline);
    GN_Vk.lastPipeline = GN_Vk.pipeline; // P5：RT 返回后同步管线缓存状态
    GN_Vk.lastBlendMode = 1;
    GN_Vk.rtCurVariant = -1;
    ClipPath2DReset(); // P5：主 pass stencil 已 CLEAR，clip 状态必须同步复位（否则全裁）
    {
        VkRect2D sc;
        sc.offset.x = 0;
        sc.offset.y = 0;
        sc.extent = GN_Vk.swapchainExtent;
        vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &sc);
    }
    {
        VkUBO ubo;
        float L = 0, R = (float)GN_Vk.swapchainExtent.width, T = (float)GN_Vk.swapchainExtent.height, B = 0;
        float proj[16] = {2.0f / (R - L), 0, 0, 0, 0, 2.0f / (T - B), 0, 0, 0, 0, -1, 0, -(R + L) / (R - L), -(T + B) / (T - B), 0, 1};
        memcpy(ubo.proj, proj, sizeof(proj));
        void *data;
        vkMapMemory(GN_Vk.device, GN_Vk.uniformMemory, 0, sizeof(ubo), 0, &data);
        memcpy(data, &ubo, sizeof(ubo));
        vkUnmapMemory(GN_Vk.device, GN_Vk.uniformMemory);
    }
    GN_Vk.vertexCount = 0;
    GN_Vk.rtInProgress = false;
    GN_Vk.inRenderPass = true; // 已切回主渲染通道
    GN_Vk.activeRT = nullptr;
}

void sIMAGE::BeginRender(int msaa, bool is3d, bool isnew) {
    if(!GN_Vk.initialized) return;
    // P5：三参落地（Q3 裁决）——msaa 采样数 / is3d 深度附件 / isnew 清空语义。
    // 默认 isnew=true=CLEAR 与旧行为逐位一致（旧默认 false 但旧实现恒 CLEAR，
    // 默认参改 true 保兼容；显式 false 现在真正 LOAD 保留）。
    GN_Vk.rtReqMsaa = msaa;
    GN_Vk.rtReqIs3d = is3d;
    GN_Vk.rtReqIsNew = isnew;
    if(!vkImage || width <= 0 || height <= 0) {
        if(!vkImage) CreateEmptyToData(width > 0 ? width : GN_Vk.viewWidth,
                                       height > 0 ? height : GN_Vk.viewHeight, 1, 0, 1, false, false);
    }
    if(!vkImage) return;
    GN_Vk.activeRT = this;
    BeginRTRenderPass();
}

void sIMAGE::EndRender() {
    if(!GN_Vk.initialized || !GN_Vk.rtInProgress) return;
    EndRTRenderPass();
}

void *sIMAGE::RenderTargetGet(sIMAGE *img) {
    if(img) return img;
    return GN_Vk.activeRT;
}

// RT 资源销毁：GN_VkShutdown 调用（设备销毁之前）。
void vkRenderTargetShutdown() {
    if(GN_Vk.rtFramebuffer) {
        vkDestroyFramebuffer(GN_Vk.device, GN_Vk.rtFramebuffer, 0);
        GN_Vk.rtFramebuffer = VK_NULL_HANDLE;
    }
    if(GN_Vk.rtRenderPass) {
        vkDestroyRenderPass(GN_Vk.device, GN_Vk.rtRenderPass, 0);
        GN_Vk.rtRenderPass = VK_NULL_HANDLE;
    }
    // P5：变体 pass（管线归缓存统一 Release）与 MSAA/depth 辅助图
    for(int i = 0; i < GN_Vk.rtVariantCount; ++i) {
        if(GN_Vk.rtVariants[i].pass) vkDestroyRenderPass(GN_Vk.device, GN_Vk.rtVariants[i].pass, 0);
        GN_Vk.rtVariants[i].pass = VK_NULL_HANDLE;
    }
    GN_Vk.rtVariantCount = 0;
    if(GN_Vk.rtMsaaView) { vkDestroyImageView(GN_Vk.device, GN_Vk.rtMsaaView, 0); GN_Vk.rtMsaaView = VK_NULL_HANDLE; }
    if(GN_Vk.rtMsaaImage) { vkDestroyImage(GN_Vk.device, GN_Vk.rtMsaaImage, 0); GN_Vk.rtMsaaImage = VK_NULL_HANDLE; }
    if(GN_Vk.rtMsaaMemory) { vkFreeMemory(GN_Vk.device, GN_Vk.rtMsaaMemory, 0); GN_Vk.rtMsaaMemory = VK_NULL_HANDLE; }
    if(GN_Vk.rtDepthView) { vkDestroyImageView(GN_Vk.device, GN_Vk.rtDepthView, 0); GN_Vk.rtDepthView = VK_NULL_HANDLE; }
    if(GN_Vk.rtDepthImage) { vkDestroyImage(GN_Vk.device, GN_Vk.rtDepthImage, 0); GN_Vk.rtDepthImage = VK_NULL_HANDLE; }
    if(GN_Vk.rtDepthMemory) { vkFreeMemory(GN_Vk.device, GN_Vk.rtDepthMemory, 0); GN_Vk.rtDepthMemory = VK_NULL_HANDLE; }
}

} // namespace GNg
