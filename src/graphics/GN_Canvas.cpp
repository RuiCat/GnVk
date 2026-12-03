// GN_Canvas.cpp — 2D 立即模式画布骨架实现（canvas-c0-c7 C0）。
// 纯 CPU 编排 + 既有 2D API（ViewCur / ImageDraw / sIMAGE::BeginRender/EndRender/
// RenderTargetGet），零 GN_Vk 直引。always-on 守卫（D2/D8）不依赖 GN_DEBUG：
// 漏 End 析构守卫（GN_LogErr+计数+强制 End）与嵌套 Begin 拒绝在 release 同样生效。
#include "GN_Canvas.h"
#include "GN_2D.h"     // ViewCur（活跃 2D 视口校验）
#include "GN_2Ddraw.h" // ImageDraw（CanvasClear）
#include "GN_File.h"   // GN_LogErr

namespace GNg {

namespace {
// 进程级单活跃画布（C18 嵌套拒绝）与漏 End 守卫计数（always-on，release 生效）。
cCANVAS2D *sActiveCanvas = nullptr;
unsigned int sGuardViolations = 0;
} // namespace

// additive 查询（C18）：暴露文件内单活跃画布状态，供层入口（GN_CanvasLayer.cpp）跨文件检测另一画布屏幕会话嵌套。
bool CanvasAnySessionActive() { return sActiveCanvas != nullptr; }

cCANVAS2D::cCANVAS2D() : aTarget(nullptr), aActive(false), aStateDepth(0) {}

cCANVAS2D::~cCANVAS2D() {
    if (!aActive) return;
    // always-on 漏 End 守卫（D2/D8）：取契约允许的 GN_LogErr+守卫断言路径——不 abort
    //（会杀死验收进程），计数可查 + 强制 End 还原引擎状态，避免泄漏活跃 RT/会话。
    ++sGuardViolations;
    GN_LogErr("cCANVAS2D: CanvasBegin 后漏 CanvasEnd（析构守卫 #%u），强制 End 还原", sGuardViolations);
    CanvasEnd();
}

bool cCANVAS2D::CanvasBegin(sIMAGE *target) {
    if (aActive || sActiveCanvas) {
        GN_LogErr("cCANVAS2D::CanvasBegin: 嵌套 Begin 拒绝（已有活跃画布，C18）");
        return false;
    }
    if (!ViewCur) {
        GN_LogErr("cCANVAS2D::CanvasBegin: 无活跃 2D pass（ViewCur 为空）");
        return false;
    }
    // 引擎已在离屏 RT 趟（裸 BeginRender / cLAYER2D 等）也拒绝：RenderTargetGet 是
    // sIMAGE 的 L2 静态查询（返回 activeRT），不构成 GN_Vk 直引。
    if (sIMAGE::RenderTargetGet() != nullptr) {
        GN_LogErr("cCANVAS2D::CanvasBegin: 引擎已在离屏 RT 趟（activeRT 非空），嵌套 Begin 拒绝");
        return false;
    }
    if (target) target->BeginRender(0, false, true); // 离屏 CLEAR（P5 三参；msaa/is3d 扩展留 C6）
    aTarget = target;
    aActive = true;
    sActiveCanvas = this;
    aStateDepth = 0; // C1 预留：会话开始栈深归零
    return true;
}

bool cCANVAS2D::CanvasEnd() {
    if (!aActive) return false; // 幂等 no-op
    // 离屏还原 activeRT/clip/管线缓存/scissor（P5：EndRTRenderPass overlay LOAD 返回）；
    // 屏幕目标 EndRender 由 rtInProgress 守卫自然 no-op。
    if (aTarget) aTarget->EndRender();
    aTarget = nullptr;
    aActive = false;
    if (sActiveCanvas == this) sActiveCanvas = nullptr;
    return true;
}

void cCANVAS2D::CanvasClear(unsigned int color) {
    if (!aActive) {
        GN_LogErr("cCANVAS2D::CanvasClear: 画布未活跃（先 CanvasBegin）");
        return;
    }
    if (aTarget) {
        if (aTarget->width <= 0 || aTarget->height <= 0) return;
        ImageDraw(nullptr, 0, 0, aTarget->width, aTarget->height, color, 0, 0); // NULL 混合整幅覆盖
        return;
    }
    // 屏幕：按实际帧（swapchain/headless）像素尺寸整幅覆盖（与 2D UBO 像素空间同口径）。
    // 修 M-known-defects-59：原取 ViewCur ortho 视口映射，headless 下 ortho(800×600)≠帧(640×1400) 只清上半。
    int fw = 0, fh = 0;
    GN_Get2DFrameSize(&fw, &fh);
    if (fw <= 0 || fh <= 0) return;
    ImageDraw(nullptr, 0, 0, fw, fh, color, 0, 0);
}

bool cCANVAS2D::CanvasActive() const { return aActive; }
sIMAGE *cCANVAS2D::CanvasTarget() const { return aTarget; }
unsigned int cCANVAS2D::CanvasGuardViolations() { return sGuardViolations; }

sCANVAS_SCOPE::sCANVAS_SCOPE(cCANVAS2D &canvas, sIMAGE *target)
    : aCanvas(canvas), aStarted(canvas.CanvasBegin(target)) {}
sCANVAS_SCOPE::~sCANVAS_SCOPE() {
    if (aStarted) aCanvas.CanvasEnd();
}

} // namespace GNg