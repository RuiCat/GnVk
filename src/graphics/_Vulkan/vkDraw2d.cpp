// 2D 绘制：纹理/纯色四边形、逐顶点色、旋转与边框（写入共享顶点批）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"
#include "GN_Pipeline.h" // c4a：BlendFeedbackStencilPipeline（反馈环 stencil 变体）

#include <cmath>
#include <cstring>

namespace GNg {

namespace {

// F3（UI_REFACTOR_PLAN §3 A3）：2D 绘制只认 `img->vkDescriptorSet`，取不到就退回
// `GN_Vk.defaultDS`（1×1 纯白纹理）。于是「有 vkImageView 但描述符集还没建」的图
// （最典型：字体图集在 Vulkan 就绪前创建、或 GrowAtlas 换图后旧集悬垂）会被当成白图，
// 表现为整块实心白——这正是「首笔可见字形渲染成实心块」的机制。
// 这里补上惰性补建，避免静默用错纹理；建不出来就不画（img==nullptr 的纯色绘制仍走 defaultDS）。
void EnsureImageDescriptorSet(sIMAGE *img) {
    if(!img || img->vkDescriptorSet || !img->vkImageView || !img->vkSampler) return;
    if(!GN_Vk.device || !GN_Vk.descriptorPool) return;
    VkDescriptorSetAllocateInfo dsai{};
    dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsai.descriptorPool = GN_Vk.descriptorPool;
    dsai.descriptorSetCount = 1;
    dsai.pSetLayouts = &GN_Vk.descriptorLayout;
    VkDescriptorSet ds = VK_NULL_HANDLE;
    if(vkAllocateDescriptorSets(GN_Vk.device, &dsai, &ds) != VK_SUCCESS) return;
    VkDescriptorBufferInfo dbi = {GN_Vk.uniformBuffer, 0, sizeof(VkUBO)};
    VkDescriptorImageInfo dii = {img->vkSampler, img->vkImageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wds[2]{};
    wds[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds[0].dstSet = ds;
    wds[0].dstBinding = 0;
    wds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    wds[0].descriptorCount = 1;
    wds[0].pBufferInfo = &dbi;
    wds[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds[1].dstSet = ds;
    wds[1].dstBinding = 1;
    wds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    wds[1].descriptorCount = 1;
    wds[1].pImageInfo = &dii;
    vkUpdateDescriptorSets(GN_Vk.device, 2, wds, 0, 0);
    img->vkDescriptorSet = ds;
}

// 统一取绘制用描述符集：图片自有集 → 惰性补建 → defaultDS（仅 img==nullptr 的纯色绘制）。
VkDescriptorSet ResolveDrawDescriptorSet(sIMAGE *img) {
    if(img) {
        if(!img->vkDescriptorSet) EnsureImageDescriptorSet(img);
        if(img->vkDescriptorSet) return img->vkDescriptorSet;
        return VK_NULL_HANDLE; // 有图却建不出集：宁可不画，也不画成白块
    }
    return GN_Vk.defaultDS;
}

} // namespace

// P7：可分离混合反馈环——mode→管线索引；立即绘制（专用 layout/DS，读 dst input attachment）。
static int blendModeIdx(unsigned short m) {
    switch(m) { case 3:return 0; case 4:return 1; case 7:return 2; case 10:return 3; case 12:return 4; case 13:return 5; default:return -1; }
}
static void drawBlendImmediate(sIMAGE *img, int x, int y, int w, int h, unsigned int color, int mi, const sMAT33 *xf) {
    if(GN_Vk.rtInProgress || !GN_Vk.pipelineBlend[mi] || !GN_Vk.blendDS) {
        // RT 无反馈环/管线未建：回退 NORMAL（登记）；xf 仍必须生效（c4a：反馈分支丢变换缺陷修复）
        ImageDraw(img, x, y, w, h, color, 0, 1, 0, 0, 0, 0, xf);
        return;
    }
    FlushVertexBatch();
    VkDescriptorBufferInfo dbi = {GN_Vk.uniformBuffer, 0, sizeof(VkUBO)};
    VkSampler sm = img ? img->vkSampler : GN_Vk.defaultSampler;
    VkImageView vw = img ? img->vkImageView : GN_Vk.defaultImageView;
    VkDescriptorImageInfo dii = {sm, vw, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo inp = {VK_NULL_HANDLE, GN_Vk.swapchainViews[GN_Vk.currentFrame], VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wds[3]{};
    wds[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds[0].dstSet = GN_Vk.blendDS; wds[0].dstBinding = 0;
    wds[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; wds[0].descriptorCount = 1; wds[0].pBufferInfo = &dbi;
    wds[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds[1].dstSet = GN_Vk.blendDS; wds[1].dstBinding = 1;
    wds[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wds[1].descriptorCount = 1; wds[1].pImageInfo = &dii;
    wds[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    wds[2].dstSet = GN_Vk.blendDS; wds[2].dstBinding = 2;
    wds[2].descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT; wds[2].descriptorCount = 1; wds[2].pImageInfo = &inp;
    vkUpdateDescriptorSets(GN_Vk.device, 3, wds, 0, 0);
    float dw = w ? w : (img ? (float)img->width : 1.0f), dh = h ? h : (img ? (float)img->height : 1.0f);
    float ue = img ? img->uRange : 1.0f, ve = img ? img->vRange : 1.0f;
    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f,
          b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    float x2 = x + dw, y2 = y + dh;
    // c4a：xf 在 CPU 侧过矩阵（与 imageDrawImpl 同口径）；nullptr 路径顶点逐位不变。
    float cx[4] = {(float)x, x2, x2, (float)x}, cy[4] = {(float)y, (float)y, y2, y2};
    if(xf) {
        for(int i = 0; i < 4; ++i) {
            float tx = cx[i] * xf->m11 + cy[i] * xf->m21 + xf->m31;
            float ty = cx[i] * xf->m12 + cy[i] * xf->m22 + xf->m32;
            cx[i] = tx; cy[i] = ty;
        }
    }
    VkVertex vv[6] = {{cx[0],cy[0],0,0,r,g,b,a},{cx[1],cy[1],ue,0,r,g,b,a},
                      {cx[2],cy[2],ue,ve,r,g,b,a},{cx[0],cy[0],0,0,r,g,b,a},
                      {cx[2],cy[2],ue,ve,r,g,b,a},{cx[3],cy[3],0,ve,r,g,b,a}};
    if(GN_Vk.vtxOfs2D + 6 > GN_Vk.vmax) { if(!GrowVBufIfNeeded(6)) return; }
    void *d;
    vkMapMemory(GN_Vk.device, GN_Vk.vertexMemory, (VkDeviceSize)GN_Vk.vtxOfs2D * sizeof(VkVertex), 6 * sizeof(VkVertex), 0, &d);
    memcpy(d, vv, sizeof(vv));
    vkUnmapMemory(GN_Vk.device, GN_Vk.vertexMemory);
    // c4a：剪裁激活时反馈绘制必须走 stencil 测试变体（原变体 aStencilTest=false 会绕过剪裁）。
    // 未激活时保持原变体（golden 帧2 路径逐位不变）。
    VkPipeline pipe = GN_Vk.pipelineBlend[mi];
    bool stencilTest = false;
    if(GN_Vk.clip2dLevel > 0) {
        VkPipeline sp = BlendFeedbackStencilPipeline(mi);
        if(sp != VK_NULL_HANDLE) { pipe = sp; stencilTest = true; }
    }
    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.blendPipelineLayout, 0, 1, &GN_Vk.blendDS, 0, 0);
    vkCmdSetScissor(cb, 0, 1, &GN_Vk.scissorRect);
    if(stencilTest) {
        vkCmdSetStencilReference(cb, VK_STENCIL_FRONT_AND_BACK, GN_Vk.stencilRef);
        vkCmdSetStencilCompareMask(cb, VK_STENCIL_FRONT_AND_BACK, GN_Vk.stencilCmpMask);
        vkCmdSetStencilWriteMask(cb, VK_STENCIL_FRONT_AND_BACK, 0);
    }
    VkDeviceSize offs[] = {(VkDeviceSize)GN_Vk.vtxOfs2D * sizeof(VkVertex)};
    vkCmdBindVertexBuffers(cb, 0, 1, &GN_Vk.vertexBuffer, offs);
    vkCmdDraw(cb, 6, 1, 0, 0);
    GN_Vk.vtxOfs2D += 6;
    GN_Vk.lastPipeline = pipe;
    GN_Vk.lastDS = VK_NULL_HANDLE;
}

// 2D 绘制
// P2（2D_LIBRARY_PLAN，Q5 传值）：xf 为可选仿射矩阵（sMAT33 行向量口径），
// 顶点在批组装时过矩阵；nullptr 跳过变换，旧路径逐位不变。
static void imageDrawImpl(sIMAGE *img, int x, int y, int w, int h, unsigned int color, unsigned short texID, unsigned short blendmode, float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    if(!GN_Vk.initialized) return;
    // Allow null image for solid color drawing (used by text/line drawing)
    if(img && !img->vkImageView) return;
    // P7：可分离混合走反馈环立即绘制（读 dst）
    {
        int bmi = blendModeIdx(blendmode);
        if(bmi >= 0 && GN_Vk.pipelineBlend[bmi]) { drawBlendImmediate(img, x, y, w, h, color, bmi, xf); return; }
    }
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds == VK_NULL_HANDLE) return;
    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);
    // P4：管线选择收口 Select2DPipeline（RT/主/overlay × clip 态 × 混合）；
    // 以管线身份为封批触发（同混合不同 clip 态也会换管线 → 正确封批）。
    {
        VkPipeline pipe = Select2DPipeline(blendmode);
        if(pipe != GN_Vk.lastPipeline && pipe != VK_NULL_HANDLE) {
            BatchSwitchPipeline(pipe); // DA-1130-05：管线切换产生批边界 + 更新 lastPipeline
            vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        }
        GN_Vk.lastBlendMode = blendmode;
    }
    float u0 = (u1 == 0 && v1 == 0 && u2 == 0 && v2 == 0) ? 0.0f : u1, v0 = (u1 == 0 && v1 == 0 && u2 == 0 && v2 == 0) ? 0.0f : v1;
    float ue = (u1 == 0 && v1 == 0 && u2 == 0 && v2 == 0) ? (img ? img->uRange : 1.0f) : u2, ve = (u1 == 0 && v1 == 0 && u2 == 0 && v2 == 0) ? (img ? img->vRange : 1.0f) : v2;
    // ── texID 子纹理映射 (多帧图集: 9-slice, GB2312字体等) ──
    if(img && img->texnum > 1 && texID < img->texnum) {
        // 最优行列网格布局
        int cols, rows;
        if(img->texnum == 9) {
            cols = 3;
            rows = 3;
        } else if(img->texnum <= 2) {
            cols = img->texnum;
            rows = 1;
        } else {
            cols = (int)ceilf(sqrtf((float)img->texnum));
            rows = (int)ceilf((float)img->texnum / (float)cols);
        }
        int tid = texID > 0 ? (int)texID : 0;
        int col = tid % cols, row = tid / cols;
        float fw = 1.0f / (float)cols; // 单帧在图集中的归一化宽
        float fh = 1.0f / (float)rows; // 单帧在图集中的归一化高
        if(u1 == 0 && v1 == 0 && u2 == 0 && v2 == 0) {
            // 无显式UV: 使用整帧
            u0 = img->uRange * col * fw;
            v0 = img->vRange * row * fh;
            ue = img->uRange * (col + 1) * fw;
            ve = img->vRange * (row + 1) * fh;
        } else {
            // 显式UV偏移到图集中对应帧的位置
            u0 = img->uRange * (col * fw + u1 * fw);
            v0 = img->vRange * (row * fh + v1 * fh);
            ue = img->uRange * (col * fw + u2 * fw);
            ve = img->vRange * (row * fh + v2 * fh);
        }
    }
    float dw = w ? w : (img ? (float)img->width : 1.0f), dh = h ? h : (img ? (float)img->height : 1.0f);
    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f, b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    float x2 = x + dw, y2 = y + dh;
    // DA-1130-08：纯色（img=null）+ 方向标记 ⇒ 方向性 alpha 渐变（颜色选择器透明条/运行指示器淡入）。
    // 方向指「透明起始边」：LEFT 左透明→右不透明，TOP 上透明→下不透明，余类推；NULL 均匀。
    if(img == nullptr && GN_Vk.alphaDirection != 0) {
        auto pack = [&](float al) -> unsigned int {
            unsigned int A = (unsigned int)(al * 255.0f + 0.5f) & 0xffu;
            unsigned int R = (unsigned int)(r * 255.0f + 0.5f) & 0xffu;
            unsigned int G = (unsigned int)(g * 255.0f + 0.5f) & 0xffu;
            unsigned int B = (unsigned int)(b * 255.0f + 0.5f) & 0xffu;
            return (A << 24) | (R << 16) | (G << 8) | B;
        };
        const unsigned int full = pack(a), zero = pack(0.0f);
        unsigned int c0 = full, c1 = full, c2 = full, c3 = full; // TL TR BR BL
        switch(GN_Vk.alphaDirection) {
            case 1: c0 = zero; c3 = zero; break; // eNEAR_LEFT
            case 2: c1 = zero; c2 = zero; break; // eNEAR_RIGHT
            case 3: c0 = zero; c1 = zero; break; // eNEAR_TOP
            case 4: c2 = zero; c3 = zero; break; // eNEAR_BOTTOM
            default: break;
        }
        ImageDraw4P(nullptr, x, y, (int)dw, (int)dh, c0, c1, c2, c3, blendmode, xf);
        return;
    }
    float cx[4] = {(float)x, x2, x2, (float)x}, cy[4] = {(float)y, (float)y, y2, y2};
    if(xf) {
        for(int i = 0; i < 4; ++i) {
            float tx = cx[i] * xf->m11 + cy[i] * xf->m21 + xf->m31;
            float ty = cx[i] * xf->m12 + cy[i] * xf->m22 + xf->m32;
            cx[i] = tx; cy[i] = ty;
        }
    }
    VkVertex vv[6] = {{cx[0], cy[0], u0, v0, r, g, b, a}, {cx[1], cy[1], ue, v0, r, g, b, a}, {cx[2], cy[2], ue, ve, r, g, b, a}, {cx[0], cy[0], u0, v0, r, g, b, a}, {cx[2], cy[2], ue, ve, r, g, b, a}, {cx[3], cy[3], u0, ve, r, g, b, a}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}

// 旧签名转发（符号不变，行为逐位不变）
void ImageDraw(sIMAGE *img, int x, int y, int w, int h, unsigned int color, unsigned short texID, unsigned short blendmode, float u1, float v1, float u2, float v2) {
    imageDrawImpl(img, x, y, w, h, color, texID, blendmode, u1, v1, u2, v2, nullptr);
}
// P2 新重载：显式传矩阵（Q5 传值，无全局状态）
void ImageDraw(sIMAGE *img, int x, int y, int w, int h, unsigned int color, unsigned short texID, unsigned short blendmode, float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    imageDrawImpl(img, x, y, w, h, color, texID, blendmode, u1, v1, u2, v2, xf);
}

void LineFrame2dDraw(int x, int y, int w, int h, int lw, unsigned int color, unsigned short blend) {
    if(!GN_Vk.initialized) return;
    FlushBatchIfScissorDirty();
    // Simplified: draw 4 thin rects
    ImageDraw(0, x, y, w, lw, color, 0, 0, 0, 0, 0, 0);
    ImageDraw(0, x, y + h - lw, w, lw, color, 0, 0, 0, 0, 0, 0);
    ImageDraw(0, x, y, lw, h, color, 0, 0, 0, 0, 0, 0);
    ImageDraw(0, x + w - lw, y, lw, h, color, 0, 0, 0, 0, 0, 0);
}

// 4-vertex quad with per-vertex colors — supports gradient effects
static void imageDraw4PImpl(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int c0, unsigned int c1,
                 unsigned int c2, unsigned int c3,
                 unsigned short blend, const sMAT33 *xf) {
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds == VK_NULL_HANDLE) return;

    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);

    {
        VkPipeline pipe = Select2DPipeline(blend);
        if(pipe != GN_Vk.lastPipeline && pipe != VK_NULL_HANDLE) {
            BatchSwitchPipeline(pipe);
            vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        }
        GN_Vk.lastBlendMode = blend;
    }
    auto fc = [](unsigned int c) -> float { return ((c >> 24) & 0xff) / 255.0f; };
    auto fr = [](unsigned int c) -> float { return ((c >> 16) & 0xff) / 255.0f; };
    auto fg = [](unsigned int c) -> float { return ((c >> 8) & 0xff) / 255.0f; };
    auto fb = [](unsigned int c) -> float { return (c & 0xff) / 255.0f; };
    float u0 = 0.0f, v0 = 0.0f, ue = img ? img->uRange : 1.0f, ve = img ? img->vRange : 1.0f;
    float x2 = x + w, y2 = y + h;
    float cx[4] = {(float)x, x2, x2, (float)x}, cy[4] = {(float)y, (float)y, y2, y2};
    if(xf) {
        for(int i = 0; i < 4; ++i) {
            float tx = cx[i] * xf->m11 + cy[i] * xf->m21 + xf->m31;
            float ty = cx[i] * xf->m12 + cy[i] * xf->m22 + xf->m32;
            cx[i] = tx; cy[i] = ty;
        }
    }
    VkVertex vv[6] = {
        {cx[0], cy[0], u0, v0, fr(c0), fg(c0), fb(c0), fc(c0)},
        {cx[1], cy[1], ue, v0, fr(c1), fg(c1), fb(c1), fc(c1)},
        {cx[2], cy[2], ue, ve, fr(c2), fg(c2), fb(c2), fc(c2)},
        {cx[0], cy[0], u0, v0, fr(c0), fg(c0), fb(c0), fc(c0)},
        {cx[2], cy[2], ue, ve, fr(c2), fg(c2), fb(c2), fc(c2)},
        {cx[3], cy[3], u0, ve, fr(c3), fg(c3), fb(c3), fc(c3)}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int c0, unsigned int c1, unsigned int c2, unsigned int c3,
                 unsigned short blend) {
    imageDraw4PImpl(img, x, y, w, h, c0, c1, c2, c3, blend, nullptr);
}
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int c0, unsigned int c1, unsigned int c2, unsigned int c3,
                 unsigned short blend, const sMAT33 *xf) {
    imageDraw4PImpl(img, x, y, w, h, c0, c1, c2, c3, blend, xf);
}

// Float-vertex overload: uses caller-provided vertex positions
static void imageDraw4PVtImpl(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds == VK_NULL_HANDLE) return;
    (void)texID;

    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);

    {
        VkPipeline pipe = Select2DPipeline(blend);
        if(pipe != GN_Vk.lastPipeline && pipe != VK_NULL_HANDLE) {
            BatchSwitchPipeline(pipe);
            vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        }
        GN_Vk.lastBlendMode = blend;
    }
    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f, b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    float px[4] = {vt[0], vt[2], vt[4], vt[6]}, py[4] = {vt[1], vt[3], vt[5], vt[7]};
    if(xf) {
        for(int i = 0; i < 4; ++i) {
            float tx = px[i] * xf->m11 + py[i] * xf->m21 + xf->m31;
            float ty = px[i] * xf->m12 + py[i] * xf->m22 + xf->m32;
            px[i] = tx; py[i] = ty;
        }
    }
    VkVertex vv[6] = {
        {px[0], py[0], u1, v1, r, g, b, a}, {px[1], py[1], u2, v1, r, g, b, a}, {px[2], py[2], u2, v2, r, g, b, a}, {px[0], py[0], u1, v1, r, g, b, a}, {px[2], py[2], u2, v2, r, g, b, a}, {px[3], py[3], u1, v2, r, g, b, a}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2) {
    imageDraw4PVtImpl(img, vt, color, texID, blend, u1, v1, u2, v2, nullptr);
}
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    imageDraw4PVtImpl(img, vt, color, texID, blend, u1, v1, u2, v2, xf);
}

// P3（2D_LIBRARY_PLAN）：任意四顶点 + 逐顶点色（径向渐变环带用；浮点版单色与矩形版四角的合体）。
static void imageDraw4PColorImpl(sIMAGE *img, float *vt, unsigned int c0, unsigned int c1,
                 unsigned int c2, unsigned int c3, unsigned short blend,
                 float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) { GN_Vk.vmax = 65536; GN_Vk.vbuf = new VkVertex[GN_Vk.vmax]; }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds == VK_NULL_HANDLE) return;
    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);
    {
        VkPipeline pipe = Select2DPipeline(blend);
        if(pipe != GN_Vk.lastPipeline && pipe != VK_NULL_HANDLE) {
            BatchSwitchPipeline(pipe);
            vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        }
        GN_Vk.lastBlendMode = blend;
    }
    auto fc = [](unsigned int c) -> float { return ((c >> 24) & 0xff) / 255.0f; };
    auto fr = [](unsigned int c) -> float { return ((c >> 16) & 0xff) / 255.0f; };
    auto fg = [](unsigned int c) -> float { return ((c >> 8) & 0xff) / 255.0f; };
    auto fb = [](unsigned int c) -> float { return (c & 0xff) / 255.0f; };
    float px[4] = {vt[0], vt[2], vt[4], vt[6]}, py[4] = {vt[1], vt[3], vt[5], vt[7]};
    if(xf) {
        for(int i = 0; i < 4; ++i) {
            float tx = px[i] * xf->m11 + py[i] * xf->m21 + xf->m31;
            float ty = px[i] * xf->m12 + py[i] * xf->m22 + xf->m32;
            px[i] = tx; py[i] = ty;
        }
    }
    VkVertex vv[6] = {
        {px[0], py[0], u1, v1, fr(c0), fg(c0), fb(c0), fc(c0)},
        {px[1], py[1], u2, v1, fr(c1), fg(c1), fb(c1), fc(c1)},
        {px[2], py[2], u2, v2, fr(c2), fg(c2), fb(c2), fc(c2)},
        {px[0], py[0], u1, v1, fr(c0), fg(c0), fb(c0), fc(c0)},
        {px[2], py[2], u2, v2, fr(c2), fg(c2), fb(c2), fc(c2)},
        {px[3], py[3], u1, v2, fr(c3), fg(c3), fb(c3), fc(c3)}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}
void ImageDraw4PColor(sIMAGE *img, float *vt, unsigned int c0, unsigned int c1,
                 unsigned int c2, unsigned int c3, unsigned short blend,
                 float u1, float v1, float u2, float v2) {
    imageDraw4PColorImpl(img, vt, c0, c1, c2, c3, blend, u1, v1, u2, v2, nullptr);
}
void ImageDraw4PColor(sIMAGE *img, float *vt, unsigned int c0, unsigned int c1,
                 unsigned int c2, unsigned int c3, unsigned short blend,
                 float u1, float v1, float u2, float v2, const sMAT33 *xf) {
    imageDraw4PColorImpl(img, vt, c0, c1, c2, c3, blend, u1, v1, u2, v2, xf);
}

// Rotation drawing: apply 2D rotation around center point (cx,cy within 0..1)
void ImageDrawRot(sIMAGE *img, int x, int y, int w, int h,
                  float angle, float cx, float cy,
                  unsigned int color, int frame_id) {
    (void)frame_id;
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    FlushBatchIfScissorDirty();
    float rad = angle * 3.14159265f / 180.0f;
    float co = cosf(rad), si = sinf(rad);
    float px[4] = {0.0f, (float)w, (float)w, 0.0f};
    float py[4] = {0.0f, 0.0f, (float)h, (float)h};
    for(int i = 0; i < 4; i++) {
        float dx = px[i] - cx * w, dy = py[i] - cy * h;
        px[i] = x + cx * w + dx * co - dy * si;
        py[i] = y + cy * h + dx * si + dy * co;
    }
    float u0 = 0.0f, v0 = 0.0f, ue = img ? img->uRange : 1.0f, ve = img ? img->vRange : 1.0f;
    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f, b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    VkVertex vv[6] = {
        {px[0], py[0], u0, v0, r, g, b, a}, {px[1], py[1], ue, v0, r, g, b, a}, {px[2], py[2], ue, ve, r, g, b, a}, {px[0], py[0], u0, v0, r, g, b, a}, {px[2], py[2], ue, ve, r, g, b, a}, {px[3], py[3], u0, ve, r, g, b, a}};
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    // DA-1130-05：统一走批表（BatchSwitch + 帧末 flush），不再自行立即 flush，
    // 避免绕过批边界表导致与 scissor/混合状态错位。
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds != VK_NULL_HANDLE) {
        BatchSwitch(ds);
        vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);
    }
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}

void ImageDrawDitherBlur(sIMAGE *img, int x, int y, int w, int h,
                         unsigned int color, unsigned short tid,
                         unsigned short blend, int blur, float dither) {
    // P7（Q4=实现）：源纹理 3×3 高斯模糊（blur 半径）+ Bayer 有序抖动（dither 幅度）。
    // 专用管线/layout（push constant），立即绘制不走主批 flush（layout 含 push range 不兼容）。
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.pipelineDitherBlur || !GN_Vk.blurPipelineLayout) {
        ImageDraw(img, x, y, w, h, color, tid, blend); // 管线未建如实回退
        return;
    }
    (void)tid; (void)blend; // 模糊管线固定 NORMAL 混合；tid 子图映射暂不支持（登记）
    FlushVertexBatch(); // 先落地 pending 普通批
    VkDescriptorSet ds = ResolveDrawDescriptorSet(img);
    if(ds == VK_NULL_HANDLE) return;
    float dw = w ? w : (img ? (float)img->width : 1.0f);
    float dh = h ? h : (img ? (float)img->height : 1.0f);
    float u0 = 0, v0 = 0, ue = img ? img->uRange : 1.0f, ve = img ? img->vRange : 1.0f;
    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f,
          b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    float x2 = x + dw, y2 = y + dh;
    VkVertex vv[6] = {{(float)x,(float)y,u0,v0,r,g,b,a},{x2,(float)y,ue,v0,r,g,b,a},
                      {x2,y2,ue,ve,r,g,b,a},{(float)x,(float)y,u0,v0,r,g,b,a},
                      {x2,y2,ue,ve,r,g,b,a},{(float)x,y2,u0,ve,r,g,b,a}};
    if(GN_Vk.vtxOfs2D + 6 > GN_Vk.vmax) { if(!GrowVBufIfNeeded(6)) return; }
    void *d;
    vkMapMemory(GN_Vk.device, GN_Vk.vertexMemory, (VkDeviceSize)GN_Vk.vtxOfs2D * sizeof(VkVertex), 6 * sizeof(VkVertex), 0, &d);
    memcpy(d, vv, sizeof(vv));
    vkUnmapMemory(GN_Vk.device, GN_Vk.vertexMemory);
    VkCommandBuffer cb = GN_Vk.commandBuffers[GN_Vk.currentFrame];
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineDitherBlur);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.blurPipelineLayout, 0, 1, &ds, 0, 0);
    struct { float tx, ty, blur, dither; } pc;
    pc.tx = img && img->width ? 1.0f / img->width : 1.0f;
    pc.ty = img && img->height ? 1.0f / img->height : 1.0f;
    pc.blur = (float)(blur > 0 ? blur : 0);
    pc.dither = dither < 0 ? 0 : (dither > 1 ? 1 : dither);
    vkCmdPushConstants(cb, GN_Vk.blurPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16, &pc);
    vkCmdSetScissor(cb, 0, 1, &GN_Vk.scissorRect);
    VkDeviceSize offs[] = {(VkDeviceSize)GN_Vk.vtxOfs2D * sizeof(VkVertex)};
    vkCmdBindVertexBuffers(cb, 0, 1, &GN_Vk.vertexBuffer, offs);
    vkCmdDraw(cb, 6, 1, 0, 0);
    GN_Vk.vtxOfs2D += 6;
    GN_Vk.lastPipeline = GN_Vk.pipelineDitherBlur; // 下一笔普通绘制据此重绑
    GN_Vk.lastDS = ds;
}

void ImageDrawMP(sIMAGE *img, sDRAW_RANGE *ranges, int count,
                 unsigned int color, unsigned short blend) {
    for(int i = 0; i < count; i++)
        ImageDraw(img, (int)ranges[i].x, (int)ranges[i].y,
                  (int)ranges[i].w, (int)ranges[i].h, color, ranges[i].tid, blend,
                  ranges[i].u1, ranges[i].v1, ranges[i].u2, ranges[i].v2);
}

void Draw2DAlphaDirectionSet(unsigned char dir) {
    GN_Vk.alphaDirection = dir; // DA-1130-08：纯色绘制方向性 alpha 渐变
}
unsigned char Draw2DAlphaDirectionGet() {
    return GN_Vk.alphaDirection;
}

// Alpha color key state（B7-2：收敛进 GN_Vk.s2DRes.alphaColorKey）
void SetAlphaColorKey(unsigned int color) {
    GN_Vk.alphaColorKey = color;
}

// Extended ImageDraw with full UV control
void ImageDrawFull(sIMAGE *img, int x, int y, int w, int h,
                   unsigned int color, unsigned short texID,
                   unsigned short blend, float u1, float v1, float u2, float v2) {
    ImageDraw(img, x, y, w, h, color, texID, blend, u1, v1, u2, v2);
}

// Quick text draw — convenience wrapper
// Full implementation requires cTEXT_ART (GN_2D.h); stubbed for now as
// actual text rendering goes through cTEXT_ART::Show() / GN_RunTextOut
void TextDraw(void *textArt, const char *text, int x, int y, int w, int h) {
    // P7（Q4 裁决=实现）：接 cTEXT_ART::OutText（内部 ImageDrawMP 字库 quad 路径）。
    // textArt 为空时回退引擎默认字体 GN::RunRec.aFont，使裸调用也可用。
    if(!text) return;
    GNg::cTEXT_ART *ta = textArt ? (GNg::cTEXT_ART *)textArt : &GN::RunRec.aFont;
    ta->OutText((char *)text, 0, x, y, w, h);
}

// Draw2DLine — line segment (GN_Vk.h float-overload version)
void Draw2DLine(sIMAGE *img, float x1, float y1, float x2, float y2,
                float width, float center) {
    if(!GN_Vk.initialized) return;
    // Compute perpendicular direction and build a rotated thin quad
    float dx = x2 - x1, dy = y2 - y1;
    float len = sqrtf(dx * dx + dy * dy);
    if(len < 0.001f) return;
    float nx = -dy / len, ny = dx / len; // perpendicular
    float hw = width * 0.5f;
    float cOff = (center - 0.5f) * width;
    float ox = nx * cOff, oy = ny * cOff;
    float px[4] = {x1 + ox - nx * hw, x2 + ox - nx * hw, x2 + ox + nx * hw, x1 + ox + nx * hw};
    float py[4] = {y1 + oy - ny * hw, y2 + oy - ny * hw, y2 + oy + ny * hw, y1 + oy + ny * hw};
    float vt[8] = {px[0], py[0], px[1], py[1], px[2], py[2], px[3], py[3]};
    ImageDraw4P(img, vt, 0xffffffff, 0, 0, 0.0f, 0.0f, 1.0f, 1.0f);
}

} // namespace GNg
