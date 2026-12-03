// GN_CanvasClip.cpp — 画布剪裁/合成（canvas-c0-c7 C4b，L2；C16/C17/C19/C25）。
//
// 剪裁状态按 §5.4e 全局归属、不做画布私有剪裁栈：
//  ① CanvasClipRect 压 ViewCur->ScissorRectSetup/Remove 的全局嵌套 scissor 栈（is_include=true
//     求交），与 UI 直接调用可互操作；空集/退化/栈满在画布侧拒绝并计数（库 RectOverlap 对
//     空集产生负宽→uint32 巨幅，画布不复制该 OOB 口径，C15/A4-1）。
//  ② CanvasClipPath：cPATH2D → 0.5px 细分 → 当前矩阵 CPU 变换到目标像素空间 →
//     ClipPath2DPushEx（C4a：多轮廓 INVERT 位平面，evenodd 孔洞/≤8 层求交）。RT/离屏会话
//     无 stencil 附件时库返回 false，画布如实降级（GN_LogErr + CanvasClipGuardViolations），
//     不静默（K1 错误语义）。
//  ③ Save/Restore 账本（C19）：C1 状态栈只按值还原 sCANVAS_STATE；全局 scissor 栈与 stencil
//     位平面是栈外状态，本文件在两个 additive 钩子里管理：
//     - Save 记录 scissor 栈深 + 画布路径层数 + 本画布 push 游标；
//     - Restore 只弹本画布入栈的 scissor 层（顶层不是本画布层=UI/外部交错→停止回收、不误弹）；
//     - RT 往返（EndRTRenderPass:301 的 ClipPath2DReset）清空 stencil 后，按记录的目标空间
//       轮廓几何重推画布路径层（pop-only 在 CLEAR 后失效，故存几何重推）；
//     - RT 返回把后端 scissor 复位为全屏但 L2 栈不动=不对称（登记）：Restore 末尾按栈顶
//       矩形回填后端 scissor，使 Restore 之后剪裁重新生效；RT 期间/返回后未 Restore 前的
//       绘制不保证被 scissor 裁剪（已知不对称，本阶段不改 _Vulkan/vkRenderTarget.cpp）。
//  ④ 合成：CanvasSetBlend 经 canvasBlendClamp 钳到 0..14（越界→NORMAL+守卫计数）；
//     CanvasSetGlobalAlpha 的 0..1/NaN 钳制由 C1 已有实现负责（本批不改）。blend 按值透传
//     既有绘制（K1）；blend×context 有效矩阵站点在 sites_c4b.cpp 断言。
//  ⑤ 封批（C25/DA-1202-02）：新增全局态变更全部经库入口——ScissorRectSetup→
//     GN_VkSetScissor 在批级 scissor 变化处封批；ClipPath2DPushEx 掩码趟先 FlushVertexBatch。
//     画布不直接改后端状态、不复制封批逻辑。栈外全局态登记（C25）：alphaDirection 影响
//     画布纯色绘制（ImageDraw 方向性 alpha，帧8站点锁定）；alphaColorKey 无读取方，
//     画布行为不受影响。
// 零 GN_Vk 直引；错误语义=return false/no-op + 告警，不静默。
#include "GN_Canvas.h"
#include "GN_2D.h"     // ViewCur（全局 scissor 栈）
#include "GN_2Ddraw.h" // ClipPath2DPushEx / Pop / Active（C4a）
#include "GN_File.h"   // GN_LogErr

#include <vector>

namespace GNg {

namespace {
// 剪裁/合成守卫计数（C20 退化语义：拒绝 + 计数 + 告警，不静默；进程级，验收断言用）。
unsigned int sClipGuardViolations = 0;
// 全局 scissor 嵌套栈上限（与 GN_2D.cpp 的 GN_SCISSOR_LV_NUM=32 同口径；库溢出仅
// GN_DEBUG 日志且无 return→OOB 写，画布侧先检查，不复制该口径 C15/A4-1）。
const int kScissorStackMax = 32;

// 记一次守卫：告警 + 计数（不 abort，验收进程可继续）。
void clipGuard(const char *what) {
    ++sClipGuardViolations;
    GN_LogErr("cCANVAS2D 剪裁/合成守卫: %s", what);
}
} // namespace

// ── 合成态：合法混合值域钳制（C25；CanvasSetBlend 的 additive 钩子调用）──────

eBLEND_MODE canvasBlendClamp(eBLEND_MODE blend) {
    const int value = (int)blend;
    if (value < (int)eBLEND_NULL || value > (int)eBLEND_DST_ALPHA_MASK) {
        clipGuard("CanvasSetBlend 非法混合值（有效 0..14），钳到 NORMAL");
        return eBLEND_NORMAL;
    }
    return blend;
}

unsigned int cCANVAS2D::CanvasClipGuardViolations() { return sClipGuardViolations; }
int cCANVAS2D::CanvasClipLayerCount() const { return aClipLayerCount; }

int cCANVAS2D::CanvasScissorDepth() const {
    if (!aActive || !ViewCur) return 0;
    return (int)ViewCur->ScissorRectGet(nullptr);
}

// ── 账本（C19）：会话残留清理、stencil 重推、Save/Restore 钩子 ──────────────

void cCANVAS2D::canvasClipDropRecords() {
    // 只清画布账本，不弹全局层：新 pass 的 stencil 已 CLEAR；全局 scissor 栈归调用方/UI
    // 配对，画布在会话重置时无从判断哪些层是自己的，贸然弹会误伤 UI 的 push。
    aClipSnapDepth = 0;
    aClipLayerCount = 0;
    aScissorPushCount = 0;
}

void cCANVAS2D::canvasClipSyncLedger() {
    // 不变式：aClipSnapDepth == aStateDepth（Save/Restore 成对更新）。CanvasBegin 只归零
    // aStateDepth（c0 实现，本阶段不改）；不等即上一会话残留 → 清记录（不弹全局层）。
    if (aClipSnapDepth == aStateDepth) return;
    clipGuard("剪裁账本与状态栈深不一致（跨会话残留），清记录不弹全局层");
    canvasClipDropRecords();
}

void cCANVAS2D::canvasClipEnsureStencil() {
    if (aClipLayerCount <= 0) return;
    if (ClipPath2DActive()) return; // 栈仍有效：画布在本会话内独占库 stencil 栈（登记）
    if (!ViewCur) {
        clipGuard("stencil 重推缺少活跃视口，丢弃画布路径剪裁记录");
        aClipLayerCount = 0;
        return;
    }
    int pushed = 0;
    for (; pushed < aClipLayerCount; ++pushed) {
        const sCANVAS_CLIP_LAYER &layer = aClipLayers[pushed];
        if (layer.aPts.empty() || layer.aEnds.empty()) break;
        if (!ClipPath2DPushEx(layer.aPts.data(), (int)layer.aPts.size(),
                              layer.aEnds.data(), (int)layer.aEnds.size(), layer.aRule))
            break;
    }
    if (pushed == aClipLayerCount) return; // 全部重推成功
    for (int i = 0; i < pushed; ++i) ClipPath2DPop(); // 回滚已重推的部分
    aClipLayerCount = 0;
    clipGuard("RT 清空 stencil 后画布路径剪裁几何重推失败，降级为无路径剪裁");
}

void cCANVAS2D::canvasClipOnSave() {
    if (aClipSnapDepth != aStateDepth - 1) {
        // 正常不变式：Save 已 push 状态（aStateDepth=旧值+1），账本应停在旧值。
        clipGuard("CanvasSave 前剪裁账本错位（跨会话残留），清理记录");
        canvasClipDropRecords();
    }
    if (aClipSnapDepth >= STATE_STACK_MAX) {
        clipGuard("CanvasSave 剪裁账本栈满（与状态栈同上限）");
        return;
    }
    const int scissor = ViewCur ? (int)ViewCur->ScissorRectGet(nullptr) : 0;
    aClipSnapScissor[aClipSnapDepth] = scissor;
    aClipSnapLayer[aClipSnapDepth] = aClipLayerCount;
    aClipSnapPush[aClipSnapDepth] = aScissorPushCount;
    ++aClipSnapDepth;
}

void cCANVAS2D::canvasClipOnRestore() {
    if (aClipSnapDepth <= 0) return; // 空状态栈已由 C1 守卫拦截；无快照不动作
    if (aClipSnapDepth != aStateDepth + 1) {
        // Restore 已弹状态栈（aStateDepth 少 1），账本应多 1；不等=错位，保守清理不弹全局层。
        clipGuard("CanvasRestore 剪裁账本错位，保守清理记录（不弹全局层）");
        canvasClipDropRecords();
        return;
    }
    --aClipSnapDepth;
    const int targetScissor = aClipSnapScissor[aClipSnapDepth];
    const int targetLayers = aClipSnapLayer[aClipSnapDepth];
    const int targetPush = aClipSnapPush[aClipSnapDepth];

    // ① stencil 位平面：RT 往返已清空时先按几何重推，再弹回 Save 时层数（C19）。
    canvasClipEnsureStencil();
    if (aClipLayerCount > targetLayers) {
        int remain = aClipLayerCount - targetLayers;
        while (remain-- > 0 && ClipPath2DActive()) ClipPath2DPop();
        aClipLayerCount = targetLayers;
    } else if (aClipLayerCount < targetLayers) {
        // 重推降级后层数缺口：按账本修正，后续 ensure 会再尝试（失败再降级并计数）。
        clipGuard("Restore 目标路径剪裁层数大于当前（重推降级残留），按账本修正");
        aClipLayerCount = targetLayers;
    }

    if (!ViewCur) {
        clipGuard("CanvasRestore 缺少活跃视口，scissor 层无法回收（登记）");
        return;
    }

    // ② scissor：只回收本画布在 Save 后压入的层；顶层不是本画布则停止（不误弹 UI）。
    while (aScissorPushCount > targetPush) {
        const int ownDepth = aScissorPushLog[aScissorPushCount - 1];
        const int cur = (int)ViewCur->ScissorRectGet(nullptr);
        if (cur == ownDepth + 1) {
            ViewCur->ScissorRectRemove();
            --aScissorPushCount;
            continue;
        }
        if (cur <= ownDepth) { // 本层已被外部弹掉：只回收账本
            --aScissorPushCount;
            continue;
        }
        clipGuard("CanvasRestore 遇外部/UI scissor 层位于画布层之上，停止回收（不误弹）");
        aScissorPushCount = targetPush;
        break;
    }
    // ③ RT 不对称（C19 登记）：RT 返回把后端 vkCmd scissor 复位为全屏与目标尺寸（直接
    //    vkCmdSetScissor，不改 GN_Vk.scissorRect 缓存），L2 全局栈也不动 → 同矩形回填会被
    //    GN_VkSetScissor 的 SameScissorRect 早退吃掉。这里用「栈顶 Remove+Setup 重放」强制
    //    缓存失效：净栈深/矩形不变，下一次绘制由 FlushBatchIfScissorDirty 落地。仅当本画布
    //    层是栈顶（finalDepth==targetScissor）时做；外部/UI 层交错时不动其栈。
    //    残留不对称（登记）：RT 期间/返回后未 Restore 前的绘制不保证被 scissor 裁剪。
    const int finalDepth = (int)ViewCur->ScissorRectGet(nullptr);
    if (finalDepth != targetScissor) {
        clipGuard("CanvasRestore 后 scissor 栈深与 Save 快照不一致（外部层交错，登记）");
    } else if (finalDepth > 0) {
        sRECT top;
        ViewCur->ScissorRectGet(&top);
        ViewCur->ScissorRectRemove();
        ViewCur->ScissorRectSetup(top.left, top.top, top.right - top.left, top.bottom - top.top, true);
    }
}

// ── 矩形剪裁：全局 scissor 栈（§5.4e，不做画布私有栈）──────────────────────

bool cCANVAS2D::CanvasClipRect(int x, int y, int w, int h) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasClipRect: 画布未活跃（先 CanvasBegin）");
        return false;
    }
    if (!ViewCur) { clipGuard("CanvasClipRect 无活跃视口"); return false; }
    canvasClipSyncLedger();
    if (w <= 0 || h <= 0) {
        clipGuard("CanvasClipRect 宽高必须 >0（空/负矩形拒绝：全局栈无法表达空集）");
        return false;
    }
    const int depth = (int)ViewCur->ScissorRectGet(nullptr);
    if (depth >= kScissorStackMax) {
        clipGuard("CanvasClipRect 全局 scissor 栈已满（32 层）");
        return false;
    }
    if (depth > 0) {
        sRECT top, req, inter;
        ViewCur->ScissorRectGet(&top);
        req.Init(x, y, x + w, y + h);
        RectOverlap(&inter, &req, &top);
        if (!RectIsFront(&inter)) {
            clipGuard("CanvasClipRect 与当前剪裁区求交为空（拒绝，避免负宽）");
            return false;
        }
    }
    if (aScissorPushCount >= STATE_STACK_MAX) {
        clipGuard("CanvasClipRect 画布 push 账本已满");
        return false;
    }
    ViewCur->ScissorRectSetup(x, y, w, h, true); // 全局栈内求交（与 UI 同栈，§5.4e）
    aScissorPushLog[aScissorPushCount++] = depth;
    aState.aHasClip = true;
    aState.aClipRect.Init(x, y, x + w, y + h);
    return true;
}

// ── 路径剪裁：库 P4/C4a stencil 位平面（evenodd/孔洞多轮廓）────────────────

bool cCANVAS2D::CanvasClipPath(const cPATH2D &path, eCANVAS_FILL_RULE rule) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasClipPath: 画布未活跃（先 CanvasBegin）");
        return false;
    }
    if (aTarget) {
        clipGuard("CanvasClipPath 在离屏画布会话中无 stencil 附件（如实降级）");
        return false;
    }
    if (rule != eCANVAS_FILL_NONZERO && rule != eCANVAS_FILL_EVENODD) {
        clipGuard("CanvasClipPath 非法填充规则（0=nonzero 1=evenodd）");
        return false;
    }
    canvasClipSyncLedger();
    std::vector<cPATH2D::sFLAT_CONTOUR> contours;
    path.PathFlatten(contours);
    std::vector<sVEC2> pts;
    std::vector<int> ends;
    for (size_t i = 0; i < contours.size(); ++i) {
        const std::vector<sVEC2> &c = contours[i].aPts;
        if (c.size() < 3) continue; // 裁剪语义：开放轮廓隐式闭合；<3 点无面积
        const size_t oldSize = pts.size();
        pts.resize(oldSize + c.size());
        M33TransformCoords(pts.data() + oldSize, c.data(), (int)c.size(), &aState.aTransform);
        ends.push_back((int)pts.size());
    }
    if (ends.empty()) {
        clipGuard("CanvasClipPath 空路径/轮廓点数不足（降级为无此层剪裁）");
        return false;
    }
    canvasClipEnsureStencil();
    if (aClipLayerCount >= CLIP_LAYER_MAX) {
        clipGuard("CanvasClipPath 路径剪裁层已达 8 层上限（库位平面容量）");
        return false;
    }
    if (!ClipPath2DPushEx(pts.data(), (int)pts.size(), ends.data(), (int)ends.size(), (int)rule)) {
        clipGuard("CanvasClipPath stencil 推入失败（RT 趟/无 stencil/层满，如实降级）");
        return false;
    }
    sCANVAS_CLIP_LAYER &layer = aClipLayers[aClipLayerCount];
    layer.aPts = pts;   // 目标像素空间几何：RT 清空 stencil 后按此重推（C19）
    layer.aEnds = ends;
    layer.aRule = (int)rule;
    ++aClipLayerCount;
    aState.aHasClip = true; // 状态视图：剪裁启用（矩形字段仅矩形剪裁时更新）
    return true;
}

} // namespace GNg