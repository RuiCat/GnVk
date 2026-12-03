// 2D 帧循环：帧开始/结束、顶点批状态、scissor、延迟上传队列与批提交。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "vkLayerPbr.h" // D0：canonical PBR 材质槽帧首重置
#include "vkValidation.h" // 校验模式下的帧内命令缓冲分段标签

#include <cstring>

namespace GNg {

// ── Scissor 裁剪状态：已收敛进 GN_Vk.s2DRes（B7-1）──────────

// ── 延迟纹理上传队列（帧首处理）：GN_Vk.s2DRes.pendingUploads ──

// ── 渲染通道状态：GN_Vk.s2DRes.inRenderPass ─────────────────

// ── 顶点批状态：GN_Vk.s2DRes.vbuf/vmax/vcnt/lastDS/batch* ───

namespace {
bool SameScissorRect(const VkRect2D &a, const VkRect2D &b) {
    return a.offset.x == b.offset.x && a.offset.y == b.offset.y &&
           a.extent.width == b.extent.width && a.extent.height == b.extent.height;
}
} // namespace

// 给已排队的顶点封批：它们属于**旧**剪裁矩形，之后改矩形不能连带改它们。
// 与 BatchSwitch（描述符集边界）同构，但不碰 lastDS——否则下一批会拿到空描述符集。
// P4：五表同步封批（batchEnd/DS/Pipe/Scissor/Stencil 必须一一对齐，DA-1202-03 教训）。
static inline void SealBatchTables() {
    GN_Vk.s2DDyn.batchEnd.push_back(GN_Vk.vcnt);
    GN_Vk.s2DDyn.batchDS.push_back(GN_Vk.lastDS);
    GN_Vk.s2DDyn.batchPipe.push_back(GN_Vk.lastPipeline);
    GN_Vk.s2DDyn.batchScissor.push_back(GN_Vk.scissorRect);
    sBATCH_STENCIL bs;
    bs.aRef = GN_Vk.stencilRef; bs.aCmpMask = GN_Vk.stencilCmpMask;
    bs.aWriteMask = GN_Vk.stencilWriteMask; bs.aOn = GN_Vk.stencilOn;
    GN_Vk.s2DDyn.batchStencil.push_back(bs);
}
void BatchSwitchScissor() {
    if(GN_Vk.vcnt == 0) return;
    SealBatchTables();
}

void GN_VkSetScissor(int x, int y, int w, int h, bool enable) {
    VkRect2D nr;
    if(enable) {
        nr.offset = {x, y};
        nr.extent = {(uint32_t)w, (uint32_t)h};
    } else {
        nr.offset = {0, 0};
        nr.extent = GN_Vk.swapchainExtent;
    }
    GN_Vk.scissorEnabled = enable;
    if(SameScissorRect(nr, GN_Vk.scissorRect)) return; // 同矩形：不封批、不置脏
    BatchSwitchScissor();
    GN_Vk.scissorRect = nr;
    GN_Vk.scissorDirty = true;
}

// Record batch boundary when descriptor set changes
void BatchSwitch(VkDescriptorSet ds) {
    if(ds == GN_Vk.lastDS) return;
    if(GN_Vk.vcnt > 0) SealBatchTables();
    GN_Vk.lastDS = ds;
}

// DA-1130-05：混合管线切换也须产生批边界（同纹理不同混合模式不能并入同一批，
// 否则 flush 按末批管线绘制会让先画的混合模式失效）。
void BatchSwitchPipeline(VkPipeline pipe) {
    if(pipe == GN_Vk.lastPipeline) return;
    if(GN_Vk.vcnt > 0) SealBatchTables(); // 五张表必须同步 push
    GN_Vk.lastPipeline = pipe;
}

// Flush current batch and apply new scissor if it changed
// F6/A7：批边界已在 GN_VkSetScissor 里封好（每批带自己的矩形），这里只需把矩形落地。
// 保留函数是给既有调用点用的（ImageDraw 等），语义降级为「应用待生效的 scissor」。
void FlushBatchIfScissorDirty() {
    if(!GN_Vk.scissorDirty) return;
    vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &GN_Vk.scissorRect);
    GN_Vk.scissorDirty = false;
}

void FlushVertexBatch() {
    if(GN_Vk.vcnt == 0) return;
    // DA-1130-13：帧末 flush 前必须落地待应用的 scissor 变更。ScissorRectRemove（文本绘制
    // 收尾）只把 scissorDirty 置位、把 scissorRect 恢复为全视口，真正 vkCmdSetScissor 推迟到
    // 下一次绘制的 FlushBatchIfScissorDirty；若文本是帧内最后一笔，没有后续绘制触发它，命令
    // 缓冲就停在最后一个文本剪裁区，flush 把整帧所有批都裁到该区域——表现为「UI 文本之后画的
    // 图像全部消失，只剩最后一批文本」。这里在绘制前补记一次 scissor 修复。
    if(GN_Vk.scissorDirty) {
        vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &GN_Vk.scissorRect);
        GN_Vk.scissorDirty = false;
    }
    // 无条件封最后一批：批次表(batchEnd/DS/Pipe/Scissor)必须一一对齐，
    // 旧实现在 lastDS 为空时跳过 push，会让三张表长度不一致（flush 时越界读/丢几何）。
    SealBatchTables();
    // P4：游标追加上传——同帧多次 flush（掩码趟/RT 趟）不再覆写已录制批引用的顶点区。
    if(GN_Vk.vtxOfs2D + GN_Vk.vcnt > GN_Vk.vmax) {
        if(!GrowVBufIfNeeded(0)) return;
    }
    void *d;
    vkMapMemory(GN_Vk.device, GN_Vk.vertexMemory, (VkDeviceSize)GN_Vk.vtxOfs2D * sizeof(VkVertex), GN_Vk.vcnt * sizeof(VkVertex), 0, &d);
    memcpy(d, GN_Vk.vbuf, GN_Vk.vcnt * sizeof(VkVertex));
    vkUnmapMemory(GN_Vk.device, GN_Vk.vertexMemory);
    uint32_t prevEnd = 0;
    for(size_t i = 0; i < GN_Vk.s2DDyn.batchEnd.size(); i++) {
        uint32_t count = GN_Vk.s2DDyn.batchEnd[i] - prevEnd;
        if(count == 0) continue;
        // DA-1130-05：按批重绑管线，混合模式逐批正确（旧实现整帧只用最后绑定的管线）。
        if(GN_Vk.s2DDyn.batchPipe[i] != VK_NULL_HANDLE)
            vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame],
                              VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.s2DDyn.batchPipe[i]);
        // F6/A7：本批按自己的剪裁矩形绘制（矩形在封批时记录）。
        if(i < GN_Vk.s2DDyn.batchScissor.size())
            vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &GN_Vk.s2DDyn.batchScissor[i]);
        // P4：逐批落地 stencil 命令状态（掩码写入批与颜色测试批参数不同）
        if(i < GN_Vk.s2DDyn.batchStencil.size() && GN_Vk.s2DDyn.batchStencil[i].aOn) {
            const sBATCH_STENCIL &bs = GN_Vk.s2DDyn.batchStencil[i];
            vkCmdSetStencilReference(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_STENCIL_FRONT_AND_BACK, bs.aRef);
            vkCmdSetStencilCompareMask(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_STENCIL_FRONT_AND_BACK, bs.aCmpMask);
            vkCmdSetStencilWriteMask(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_STENCIL_FRONT_AND_BACK, bs.aWriteMask);
        }
        vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame],
                                VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &GN_Vk.s2DDyn.batchDS[i], 0, 0);
        VkDeviceSize offs[] = {(VkDeviceSize)(GN_Vk.vtxOfs2D + prevEnd) * sizeof(VkVertex)};
        vkCmdBindVertexBuffers(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &GN_Vk.vertexBuffer, offs);
        vkCmdDraw(GN_Vk.commandBuffers[GN_Vk.currentFrame], count, 1, 0, 0);
        prevEnd = GN_Vk.s2DDyn.batchEnd[i];
    }
    GN_Vk.vtxOfs2D += GN_Vk.vcnt;
    GN_Vk.vcnt = 0;
    GN_Vk.s2DDyn.batchEnd.clear();
    GN_Vk.s2DDyn.batchDS.clear();
    GN_Vk.s2DDyn.batchPipe.clear();
    GN_Vk.s2DDyn.batchScissor.clear();
    GN_Vk.s2DDyn.batchStencil.clear();
    GN_Vk.lastDS = VK_NULL_HANDLE;
}

// DA-1130-06：只在 GN_VkBeginFrame 的 vkWaitForFences 之后调用（同 releaseRetired3DBuffers）。
// 释放上一帧及更早退休的 2D 顶点缓冲；本帧退休的留到下一帧首，保证已录制命令不读已释放显存。
void releaseRetired2DBuffers() {
    ++GN_Vk.retireTick2D;
    size_t kept = 0;
    for(size_t i = 0; i < GN_Vk.s2DDyn.aRetired2DBuffers.size(); ++i) {
        const sRETIRED_3D_BUFFER &e = GN_Vk.s2DDyn.aRetired2DBuffers[i];
        if(e.aRetireTick < GN_Vk.retireTick2D) {
            if(e.aBuffer != VK_NULL_HANDLE) vkDestroyBuffer(GN_Vk.device, e.aBuffer, nullptr);
            if(e.aMemory != VK_NULL_HANDLE) vkFreeMemory(GN_Vk.device, e.aMemory, nullptr);
        } else {
            GN_Vk.s2DDyn.aRetired2DBuffers[kept++] = e;
        }
    }
    GN_Vk.s2DDyn.aRetired2DBuffers.resize(kept);
}

// Ensure CPU vertex buffer can hold 'need' more vertices.
// DA-1130-06：旧 GPU 缓冲可能仍被当前帧已录制命令引用（中途 FlushVertexBatch /
// Begin3DPass 已上传并绘制），立即销毁会 UAF。改为入退休表，BeginFrame fence 后释放。
// 返回 false 表示扩容失败（OOM），调用方应跳过本次绘制（不再静默越界写）。
bool GrowVBufIfNeeded(uint32_t need) {
    // P4：容量须含 flush 游标（同帧已上传区不可覆写）
    if(GN_Vk.vtxOfs2D + GN_Vk.vcnt + need <= GN_Vk.vmax) return true;
    uint32_t newMax = GN_Vk.vmax ? GN_Vk.vmax : 65536;
    while(GN_Vk.vtxOfs2D + GN_Vk.vcnt + need > newMax) newMax *= 2;
    VkVertex *nb = new VkVertex[newMax];
    if(GN_Vk.vbuf && GN_Vk.vcnt) memcpy(nb, GN_Vk.vbuf, GN_Vk.vcnt * sizeof(VkVertex));
    VkBuffer nbuf = VK_NULL_HANDLE;
    VkDeviceMemory nmem = VK_NULL_HANDLE;
    CreateBuf((VkDeviceSize)newMax * sizeof(VkVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              nbuf, nmem);
    if(nbuf == VK_NULL_HANDLE || nmem == VK_NULL_HANDLE) {
        delete[] nb;
        if(nbuf != VK_NULL_HANDLE) vkDestroyBuffer(GN_Vk.device, nbuf, nullptr);
        if(nmem != VK_NULL_HANDLE) vkFreeMemory(GN_Vk.device, nmem, nullptr);
        static bool s_warned = false;
        if(!s_warned) { std::fprintf(stderr, "[GN_Vk2D] 顶点缓冲扩容失败（OOM），丢弃绘制\n"); s_warned = true; }
        return false;
    }
    delete[] GN_Vk.vbuf;
    GN_Vk.vbuf = nb;
    GN_Vk.vmax = newMax;
    if(GN_Vk.vertexBuffer != VK_NULL_HANDLE || GN_Vk.vertexMemory != VK_NULL_HANDLE) {
        sRETIRED_3D_BUFFER e;
        e.aBuffer = GN_Vk.vertexBuffer;
        e.aMemory = GN_Vk.vertexMemory;
        e.aRetireTick = GN_Vk.retireTick2D;
        GN_Vk.s2DDyn.aRetired2DBuffers.push_back(e);
    }
    GN_Vk.vertexBuffer = nbuf;
    GN_Vk.vertexMemory = nmem;
    return true;
}

bool GN_VkBeginFrame() {
    if(!GN_Vk.initialized) return false;
    // pass 内延迟纹理上传：必须在 vkWaitForFences 之后处理，否则 GPU 还在用旧帧资源。
    vkWaitForFences(GN_Vk.device, 1, &GN_Vk.inFlightFence, VK_TRUE, UINT64_MAX);
    GN_VkLayerPbrFrameReset(); // D0：上一帧 fence 已完成，canonical 材质槽游标归零复用安全
    // 3D 动态缓冲退休表：只有在这里（上一帧 fence 已完成）释放才安全。
    // CSM 4 级在同一 command buffer 内录制，pass 内释放会命中同帧 UAF。
    releaseRetired3DBuffers();
    releaseRetired2DBuffers(); // DA-1130-06：2D 扩容退休缓冲同样在 fence 后释放
    // 3D 绘制偏移按帧单调追加（阴影 4 级 + 主 pass），帧首归零。
    // 旧实现在每个 pass 开头归零，4 级 cascade 的 draw 会在提交前互相覆盖顶点数据。
    GN_Vk.vtxOfs3D = 0;
    GN_Vk.vtxOfs2D = 0; // P4：2D flush 游标帧首归零
    ClipPath2DReset();  // P4：stencil 附件 loadOp=CLEAR，clip 状态同步复位
    GN_Vk.idxOfs3D = 0;
    // 描述符集同步必须在命令缓冲开始录制之前（录制中改写已绑定的 set 会让 CB 失效）。
    applyRingResetIfRequested(); // 纹理解放后作废旧环集（含 vkFreeDescriptorSets，必须先于本帧分配）
    refreshForwardTextureSets(); // 前向 Blinn-Phong 的纹理环集
    refreshGBufferTextureSets(); // G-Buffer 的纹理环集
    // 处理pass内延迟的纹理上传 (必须在vkWaitForFences之后)
    for(int i = 0; i < GN_Vk.pendingUploadCnt; i++) {
        if(GN_Vk.pendingUploads[i].img && GN_Vk.pendingUploads[i].data) {
            GN_Vk.pendingUploads[i].img->DataFill(GN_Vk.pendingUploads[i].data,
                                              GN_Vk.pendingUploads[i].fmt, GN_Vk.pendingUploads[i].w, GN_Vk.pendingUploads[i].h, 0, 0);
        }
        delete[] GN_Vk.pendingUploads[i].data;
    }
    GN_Vk.pendingUploadCnt = 0;
    vkResetFences(GN_Vk.device, 1, &GN_Vk.inFlightFence);
    if(GN_Vk.headless) {
        // 无窗口：没有交换链可 acquire，离屏图按帧轮转（fence 已在上面等过，复用安全）
        const uint32_t n = GN_Vk.swapchainImageCount ? GN_Vk.swapchainImageCount : 1u;
        GN_Vk.currentFrame = (GN_Vk.currentFrame + 1u) % n;
    } else {
        VkResult res = vkAcquireNextImageKHR(GN_Vk.device, GN_Vk.swapchain, UINT64_MAX, GN_Vk.imageAvailable, 0, &GN_Vk.currentFrame);
        if(res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) return false;
    }
    vkResetCommandBuffer(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0);
    VkCommandBufferBeginInfo bi{}; bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(GN_Vk.commandBuffers[GN_Vk.currentFrame], &bi);
    // P4：pass 含 2 附件（颜色+stencil），clearValue 必须给全两个（stencil CLEAR=0）
    VkClearValue cv[2];
    cv[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    cv[1].depthStencil = {0.0f, 0};
    VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = GN_Vk.renderPass;
    rpi.framebuffer = GN_Vk.framebuffers[GN_Vk.currentFrame];
    rpi.renderArea = {{0, 0}, GN_Vk.swapchainExtent};
    rpi.clearValueCount = 2;
    rpi.pClearValues = cv;
    vkCmdBeginRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame], &rpi, VK_SUBPASS_CONTENTS_INLINE);
    GN_Vk.inRenderPass = true; // 标记2D渲染通道活跃
    vkValidationBeginLabel(GN_Vk.commandBuffers[GN_Vk.currentFrame], "frame-2D");
    vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipeline);
    GN_Vk.lastPipeline = GN_Vk.pipeline;
    GN_Vk.lastBlendMode = 1; // DA-1130-05：与帧首绑定的 NORMAL 管线同步，防跨帧 stale 跳过绑管线
    // 初始化动态 scissor 为全视口。
    // 注意：F6/A7 起每批在封批时记录自己的矩形，CPU 侧的 scissorRect 必须与命令缓冲一致，
    // 否则帧首那批会带上 NSDMI 的零矩形（= 全裁掉，画面上什么都没有）。
    {
        VkRect2D fs;
        fs.offset.x = 0;
        fs.offset.y = 0;
        fs.extent = GN_Vk.swapchainExtent;
        vkCmdSetScissor(GN_Vk.commandBuffers[GN_Vk.currentFrame], 0, 1, &fs);
        GN_Vk.scissorRect = fs;
        GN_Vk.scissorEnabled = false;
        GN_Vk.scissorDirty = false;
    }
    VkUBO ubo;
    float L = 0, R = (float)GN_Vk.swapchainExtent.width, T = (float)GN_Vk.swapchainExtent.height, B = 0;
    float proj[16] = {2.0f / (R - L), 0, 0, 0, 0, 2.0f / (T - B), 0, 0, 0, 0, -1, 0, -(R + L) / (R - L), -(T + B) / (T - B), 0, 1};
    memcpy(ubo.proj, proj, sizeof(proj));
    void *data;
    vkMapMemory(GN_Vk.device, GN_Vk.uniformMemory, 0, sizeof(ubo), 0, &data);
    memcpy(data, &ubo, sizeof(ubo));
    vkUnmapMemory(GN_Vk.device, GN_Vk.uniformMemory);
    GN_Vk.vertexCount = 0;
    GN_Vk.vcnt = 0;
    GN_Vk.s2DDyn.batchEnd.clear();
    GN_Vk.s2DDyn.batchDS.clear();
    GN_Vk.s2DDyn.batchPipe.clear();
    GN_Vk.s2DDyn.batchScissor.clear();
    GN_Vk.s2DDyn.batchStencil.clear();
    GN_Vk.lastDS = VK_NULL_HANDLE; // reset for new frame
    return true;
}

void GN_VkEndFrame() {
    if(!GN_Vk.initialized) return;
    // 上传并按批绘制（含按批重绑管线）；与 Begin3DPass 共用同一 flush 实现。
    FlushVertexBatch();
    // 仅在有活跃渲染通道时结束它
    if(GN_Vk.inRenderPass) {
        vkCmdEndRenderPass(GN_Vk.commandBuffers[GN_Vk.currentFrame]);
        GN_Vk.inRenderPass = false;
    }
    vkEndCommandBuffer(GN_Vk.commandBuffers[GN_Vk.currentFrame]);
    if(GN_Vk.headless) {
        // 无窗口：不等待/不信号呈现信号量，也没有 present，提交后由 fence 负责同步
        VkSubmitInfo hsi{}; hsi.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        hsi.commandBufferCount = 1;
        hsi.pCommandBuffers = &GN_Vk.commandBuffers[GN_Vk.currentFrame];
        vkQueueSubmit(GN_Vk.graphicsQueue, 1, &hsi, GN_Vk.inFlightFence);
        return;
    }
    VkSubmitInfo si{}; si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    VkPipelineStageFlags ws[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &GN_Vk.imageAvailable;
    si.pWaitDstStageMask = ws;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &GN_Vk.commandBuffers[GN_Vk.currentFrame];
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &GN_Vk.renderFinished;
    vkQueueSubmit(GN_Vk.graphicsQueue, 1, &si, GN_Vk.inFlightFence);
    VkPresentInfoKHR pi{}; pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &GN_Vk.renderFinished;
    pi.swapchainCount = 1;
    pi.pSwapchains = &GN_Vk.swapchain;
    pi.pImageIndices = &GN_Vk.currentFrame;
    vkQueuePresentKHR(GN_Vk.graphicsQueue, &pi);
}

void GN_VkBegin2DPass() {
    if(!GN_Vk.initialized || GN_Vk.inRenderPass) return; // 已有活跃通道时不重复开
    if(GN_Vk.renderPass2DOverlay == VK_NULL_HANDLE || GN_Vk.framebuffers2DOverlay == nullptr) return;
    if(GN_Vk.framebuffers2DOverlay[GN_Vk.currentFrame] == VK_NULL_HANDLE) return; // P4：stencil 资源失败时不进入
    VkCommandBuffer commandBuffer = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    VkRenderPassBeginInfo rpi{}; rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = GN_Vk.renderPass2DOverlay;
    rpi.framebuffer = GN_Vk.framebuffers2DOverlay[GN_Vk.currentFrame];
    rpi.renderArea = {{0, 0}, GN_Vk.swapchainExtent};
    // P4：颜色 LOAD 沿用 3D 结果，但 stencil 附件 CLEAR 需要 clearValue（2 附件给全）
    VkClearValue ovCv[2];
    ovCv[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    ovCv[1].depthStencil = {0.0f, 0};
    rpi.clearValueCount = 2;
    rpi.pClearValues = ovCv;
    vkCmdBeginRenderPass(commandBuffer, &rpi, VK_SUBPASS_CONTENTS_INLINE);
    GN_Vk.inRenderPass = true;
    ClipPath2DReset(); // P4：overlay stencil loadOp=CLEAR，状态复位
    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipeline);
    GN_Vk.lastPipeline = GN_Vk.pipeline;
    GN_Vk.lastBlendMode = 1; // DA-1130-05：与绑定的 NORMAL 管线同步
    VkRect2D fullScreen = {{0, 0}, GN_Vk.swapchainExtent};
    vkCmdSetScissor(commandBuffer, 0, 1, &fullScreen);
}

// ── 帧结束入口：转发到 vkFrame2d.cpp 的 GN_VkEndFrame ──
void RenderFinish(bool only3d) {
    (void)only3d;
    // Vulkan: end the current frame and present
    GNg::GN_VkEndFrame();
}
} // namespace GNg
