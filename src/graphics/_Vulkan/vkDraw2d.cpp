// 2D 绘制：纹理/纯色四边形、逐顶点色、旋转与边框（写入共享顶点批）。
#include <GN.h>
#include "GN_Vk.h"
#include "vkInternal.h"

#include <cmath>
#include <cstring>

namespace GNg {

// 2D 绘制
void ImageDraw(sIMAGE *img, int x, int y, int w, int h, unsigned int color, unsigned short texID, unsigned short blendmode, float u1, float v1, float u2, float v2) {
    if(!GN_Vk.initialized) return;
    // Allow null image for solid color drawing (used by text/line drawing)
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds;
    if(img && img->vkDescriptorSet) ds = img->vkDescriptorSet;
    else if(GN_Vk.defaultDS) ds = GN_Vk.defaultDS;
    else return;
    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);
    // Select blend pipeline per draw call
    // B7-5：混排管线缓存已迁 GN_Vk.s2DRes.lastBlendMode（初值 1=eBLEND_NORMAL）。
    if(blendmode != GN_Vk.lastBlendMode) {
        VkPipeline pipe = GN_Vk.pipeline; // default: eBLEND_NORMAL (1)
        switch(blendmode) {
            case 0: pipe = GN_Vk.pipelineNull; break; // NULL: no blend
            case 2: pipe = GN_Vk.pipelineBright; break; // BRIGHT: additive
            case 11:
                pipe = GN_Vk.pipelineMultiply;
                break; // MODULATE: multiply
            case 14: pipe = GN_Vk.pipelineDstAlphaMask; break; // DST_ALPHA_MASK: src×dstA（DA-1130-07）
            case 5: pipe = GN_Vk.pipelineBlackMask; break; // BLACK_MASK: dst×(1-srcA)（DA-1130-07）
            // 其余 Photoshop 类模式（3/4/6/7/8/9/10/12/13）需原始公式/着色器数学，暂 fallback NORMAL。
            default: pipe = GN_Vk.pipeline; break;
        }
        BatchSwitchPipeline(pipe); // DA-1130-05：管线切换产生批边界 + 更新 lastPipeline
        vkCmdBindPipeline(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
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
        ImageDraw4P(nullptr, x, y, (int)dw, (int)dh, c0, c1, c2, c3, blendmode);
        return;
    }
    VkVertex vv[6] = {{(float)x, (float)y, u0, v0, r, g, b, a}, {x2, (float)y, ue, v0, r, g, b, a}, {x2, y2, ue, ve, r, g, b, a}, {(float)x, (float)y, u0, v0, r, g, b, a}, {x2, y2, ue, ve, r, g, b, a}, {(float)x, y2, u0, ve, r, g, b, a}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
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
void ImageDraw4P(sIMAGE *img, int x, int y, int w, int h,
                 unsigned int c0, unsigned int c1,
                 unsigned int c2, unsigned int c3,
                 unsigned short blend) {
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds;
    if(img && img->vkDescriptorSet) ds = img->vkDescriptorSet;
    else if(GN_Vk.defaultDS) ds = GN_Vk.defaultDS;
    else return;

    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);

    auto fc = [](unsigned int c) -> float { return ((c >> 24) & 0xff) / 255.0f; };
    auto fr = [](unsigned int c) -> float { return ((c >> 16) & 0xff) / 255.0f; };
    auto fg = [](unsigned int c) -> float { return ((c >> 8) & 0xff) / 255.0f; };
    auto fb = [](unsigned int c) -> float { return (c & 0xff) / 255.0f; };
    float u0 = 0.0f, v0 = 0.0f, ue = img ? img->uRange : 1.0f, ve = img ? img->vRange : 1.0f;
    float x2 = x + w, y2 = y + h;
    VkVertex vv[6] = {
        {(float)x, (float)y, u0, v0, fr(c0), fg(c0), fb(c0), fc(c0)},
        {(float)x2, (float)y, ue, v0, fr(c1), fg(c1), fb(c1), fc(c1)},
        {(float)x2, (float)y2, ue, ve, fr(c2), fg(c2), fb(c2), fc(c2)},
        {(float)x, (float)y, u0, v0, fr(c0), fg(c0), fb(c0), fc(c0)},
        {(float)x2, (float)y2, ue, ve, fr(c2), fg(c2), fb(c2), fc(c2)},
        {(float)x, (float)y2, u0, ve, fr(c3), fg(c3), fb(c3), fc(c3)}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
}

// Float-vertex overload: uses caller-provided vertex positions
void ImageDraw4P(sIMAGE *img, float *vt, unsigned int color, unsigned short texID,
                 unsigned short blend, float u1, float v1, float u2, float v2) {
    if(!GN_Vk.initialized) return;
    if(img && !img->vkImageView) return;
    if(!GN_Vk.vbuf) {
        GN_Vk.vmax = 65536;
        GN_Vk.vbuf = new VkVertex[GN_Vk.vmax];
    }
    FlushBatchIfScissorDirty();
    VkDescriptorSet ds;
    if(img && img->vkDescriptorSet) ds = img->vkDescriptorSet;
    else if(GN_Vk.defaultDS) ds = GN_Vk.defaultDS;
    else return;
    (void)texID;

    BatchSwitch(ds);
    vkCmdBindDescriptorSets(GN_Vk.commandBuffers[GN_Vk.currentFrame], VK_PIPELINE_BIND_POINT_GRAPHICS, GN_Vk.pipelineLayout, 0, 1, &ds, 0, 0);

    float r = ((color >> 16) & 0xff) / 255.0f, g = ((color >> 8) & 0xff) / 255.0f, b = (color & 0xff) / 255.0f, a = ((color >> 24) & 0xff) / 255.0f;
    VkVertex vv[6] = {
        {vt[0], vt[1], u1, v1, r, g, b, a}, {vt[2], vt[3], u2, v1, r, g, b, a}, {vt[4], vt[5], u2, v2, r, g, b, a}, {vt[0], vt[1], u1, v1, r, g, b, a}, {vt[4], vt[5], u2, v2, r, g, b, a}, {vt[6], vt[7], u1, v2, r, g, b, a}};
    if(!GrowVBufIfNeeded(6)) return;
    memcpy(GN_Vk.vbuf + GN_Vk.vcnt, vv, sizeof(vv));
    GN_Vk.vcnt += 6;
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
    VkDescriptorSet ds = (img && img->vkDescriptorSet) ? img->vkDescriptorSet : GN_Vk.defaultDS;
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
    ImageDraw(img, x, y, w, h, color, tid, blend);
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
    (void)textArt;
    (void)text;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    // Text rendering in Vulkan is handled by GN_RunTextOut (core/GN_RunRec.cpp)
    // and cTEXT_ART::Show (graphics/GN_Font.cpp) which use ImageDrawMP internally.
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
