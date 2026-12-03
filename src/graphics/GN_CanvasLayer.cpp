// GN_CanvasLayer.cpp — 离屏画布 ↔ cLAYER2D 集成（canvas-c0-c7 C6，L2；C19/C27/C28）。
//
// 设计：离屏画布即 cLAYER2D 的绘制面——同一套 RT 机制的两个消费方。层 Begin 负责
// 建/复用目标并进入 RT pass（恒 CLEAR），画布会话只把绘制落进该目标；层 End/Draw/
// DrawComposite 把层纹理合成回主帧。画布不复制任何 RT 创建/销毁逻辑（零 GN_Vk 直引）。
//
// 累积路径（C28，如实登记选择）：选「每帧全量重绘」——cLAYER2D::Begin 恒 CLEAR
//（GN_2Dlayer.cpp:18），每次开层会话都清空，所以动态层必须每帧重画全部内容；不实现
// isnew=false 的 LOAD 增量（cLAYER2D 无该入口，改库不在本批写域）。静态层跨帧保留的
// 做法=不重开 Begin（RT 内容自然保留），其可见性/层序/位置等静态状态须由调用方每帧
// 归一化（跨帧残留会污染下一帧；帧10 站点以「先断言残留、再归一化、再合成」取证）。
// 另登记：MSAA+LOAD 组合在库层本就退化为 CLEAR（vkRenderTarget.cpp:51/60：多重采样
// 瞬态缓冲无法继承旧内容），故该组合即使将来有入口也不具备累积语义。
//
// MSAA 辅助图守卫（C27）：msaa 颜色图是全局单实例、按 (w,h,samples) 缓存，尺寸变更时
// 在 vkRenderTarget.cpp:102-104 立即销毁 view/image/memory（旧 framebuffer 在 :211 才
// 销毁）——同一命令缓冲内先录制了尺寸 A 的 msaa pass、再录制尺寸 B，会使已录制命令
// 引用已销毁句柄（同帧多尺寸 UAF）。本入口用「帧内尺寸闩锁」拒绝同帧变更：首个 msaa>1
// 层会话锁定 (w,h,samples)，之后不同尺寸被拒绝（GN_LogErr+计数+false），调用方在帧
// 边界调用 CanvasLayerFrameReset() 解锁。已知边界（登记）：闩锁只覆盖本入口，原始
// sIMAGE::BeginRender / 引擎其他 msaa RT 的尺寸变更不在覆盖内（本批不改 _Vulkan）；
// 首帧首次 msaa 层会话无法感知引擎本帧既有辅助图尺寸，若不同仍会触发销毁（残留风险，
// 建议 lead 在 _Vulkan 侧改为帧内保活/延迟销毁）。
//
// 剪裁/C19：层目标无 stencil 附件，CanvasClipPath 在层会话沿用 c4b 规则降级（告警+计数+
// false）；层 Begin/End 作为一次 RT 往返会清 stencil 并把后端 scissor 复位为全屏，画布
// 屏幕会话的 Save/Restore 由 c4b 账本按记录几何重推 stencil 层、按栈顶回填 scissor（复用，
// 帧10 站点取证）。
// 单活跃画布（登记）：本入口能检测本对象已活跃、引擎已在 RT 趟（含其它画布的层会话），
// 但看不到 GN_Canvas.cpp 文件内 static sActiveCanvas——另一画布的屏幕会话不被检测；建议
// lead 集成批把该静态量以 additive 查询暴露（本批写域不含 GN_Canvas.cpp）。
#include "GN_Canvas.h"
#include "GN_2Dlayer.h" // cLAYER2D（层 Begin/End/Draw）
#include "GN_2D.h"     // ViewCur（活跃 2D pass 校验）
#include "GN_File.h"   // GN_LogErr

namespace GNg {

namespace {
// 层守卫计数（进程级，验收断言用）与 msaa 辅助图帧内尺寸闩锁（全局单实例的同口径）。
unsigned int sLayerGuardViolations = 0;
bool sMsaaLocked = false;
int sMsaaLockW = 0;
int sMsaaLockH = 0;
int sMsaaLockSamples = 1;

// 记一次守卫：告警 + 计数（不 abort，验收进程可继续）。
void layerGuard(const char *what) {
    ++sLayerGuardViolations;
    GN_LogErr("cCANVAS2D 离屏层守卫: %s", what);
}

// 后端/库的采样数钳制口径：2/4 原样，其余按单采样（vkRenderTarget.cpp:172 同口径）。
int msaaClampSamples(int msaa) { return (msaa == 2 || msaa == 4) ? msaa : 1; }

// 闩锁检查：同帧内只允许一个 msaa 辅助图尺寸（C27）；未锁时放行，成功后由调用方加锁。
bool msaaAuxSizeAllowed(int w, int h, int samples) {
    if (samples <= 1 || !sMsaaLocked) return true;
    return w == sMsaaLockW && h == sMsaaLockH && samples == sMsaaLockSamples;
}
} // namespace

// ── 层会话入口 ─────────────────────────────────────────────────────────────

bool cCANVAS2D::CanvasBeginLayer(cLAYER2D *layer, int w, int h, int msaa) {
    if (!layer) {
        layerGuard("CanvasBeginLayer 空层指针（需要有效 cLAYER2D）");
        return false;
    }
    if (aActive) {
        layerGuard("CanvasBeginLayer 本画布已活跃（嵌套 Begin 拒绝，C18）");
        return false;
    }
    if (w <= 0 || h <= 0) {
        layerGuard("CanvasBeginLayer 宽高必须 >0（层目标尺寸非法）");
        return false;
    }
    if (!ViewCur) {
        layerGuard("CanvasBeginLayer 无活跃 2D pass（ViewCur 为空）");
        return false;
    }
    // 引擎已在离屏 RT 趟（裸 BeginRender / cLAYER2D 直接 Begin / 其它画布的层会话）时
    // 拒绝：activeRT 非空说明命令缓冲正处 RT pass，再开层会话会嵌套渲染通道。
    if (sIMAGE::RenderTargetGet() != nullptr) {
        layerGuard("CanvasBeginLayer 引擎已在离屏 RT 趟（activeRT 非空），嵌套拒绝");
        return false;
    }
    // 另一画布屏幕会话活跃（sActiveCanvas 经 additive 查询暴露）→ 嵌套拒绝（C18，修 c6 升级①）。
    if (CanvasAnySessionActive()) {
        layerGuard("CanvasBeginLayer 另一画布屏幕会话活跃，嵌套拒绝（C18）");
        return false;
    }
    const int samples = msaaClampSamples(msaa);
    if (!msaaAuxSizeAllowed(w, h, samples)) {
        layerGuard("CanvasBeginLayer 同帧 MSAA 辅助图尺寸变更拒绝（C27：先 CanvasLayerFrameReset）");
        return false;
    }
    // 层 Begin = RT 入口（建/复用目标 + CLEAR + 进 pass）。画布不复制目标创建逻辑。
    if (!layer->Begin(w, h, msaa)) {
        layerGuard("CanvasBeginLayer 层 Begin 失败（目标创建失败）");
        return false;
    }
    if (samples > 1 && !sMsaaLocked) {
        sMsaaLocked = true;
        sMsaaLockW = w;
        sMsaaLockH = h;
        sMsaaLockSamples = samples;
    }
    aTarget = &layer->aTarget; // 非拥有：目标生命周期归层对象
    aLayer = layer;
    aActive = true;
    aStateDepth = 0; // 与 CanvasBegin 同口径：会话开始栈深归零（剪裁账本按 c4b 不变式校验）
    return true;
}

cLAYER2D *cCANVAS2D::CanvasLayer() const {
    // CanvasEnd 由 c0 实现（本批不改），不清 aLayer；以目标指针校验避免残留指针误报。
    if (!aActive || !aTarget || !aLayer) return nullptr;
    return (aTarget == &aLayer->aTarget) ? aLayer : nullptr;
}

int cCANVAS2D::CanvasLayerMsaaLockedSamples() { return sMsaaLocked ? sMsaaLockSamples : 0; }

void cCANVAS2D::CanvasLayerFrameReset() {
    // 帧边界归一化：解锁尺寸闩锁（不触碰任何层内容/静态状态——那些归调用方每帧重置）。
    sMsaaLocked = false;
    sMsaaLockW = 0;
    sMsaaLockH = 0;
    sMsaaLockSamples = 1;
}

unsigned int cCANVAS2D::CanvasLayerGuardViolations() { return sLayerGuardViolations; }

} // namespace GNg