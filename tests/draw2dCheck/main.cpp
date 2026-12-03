// tests/draw2dCheck/main.cpp — 2D 绘制面 golden 验收（2D_LIBRARY_PLAN Phase 0）
//
// 与 uiCheck 互补：不驱动 UI 控件，直接调 GNg 2D 公共面画标准图案 → 像素回读断言。
// 职责：锁住现有 2D 绘制行为（纯色/纹理/四角渐变/粗线段/边框/旋转/嵌套剪裁/6 种混合/文本），
// 后续任何批处理/着色器/画布改动必须先过这里的 parity——与 gpuCheck golden 化（D4）同口径。
// 走 GN_StartRunHeadless（lavapipe 软件 Vulkan），不碰窗口系统。
//
// 色彩口径：离屏目标是 sRGB 格式（format=50），传入颜色按线性解释、写入时 sRGB 编码
// （0xE0→241、0x30→120、0x80→188…）。断言阈值按 sRGB 传递函数校准，锁的是编码后行为。
//
// 用法: ./build-cmake/draw2dCheck    （退出码 = 失败站点数；0 = 全过）
#include <GN.h>
#include "GN_2Dpath.h"
#include "GN_AnimStateMachine2D.h"
#include "GN_2Dlayer.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <vector>

namespace {

int gWidth = 640;
int gHeight = 1400; // P7 可分离混合行扩展（原 1320）
int gFailures = 0;
int gPass = 0;

void report(const char *name, bool ok, const char *detail) {
    std::printf("[%s] %-26s %s\n", ok ? "PASS" : "FAIL", name, detail ? detail : "");
    if (ok) ++gPass; else ++gFailures;
}

GNg::sIMAGE gTex; // 8×8 纯红纹理（纹理采样站点）
bool gTexReady = false;
GNg::sIMAGE gChecker; // 8×8 棋盘 REPEAT wrap（平铺站点）
bool gCheckerReady = false;
GNg::sIMAGE gEdge; // 16×16 左白右黑（模糊边缘站点）
bool gEdgeReady = false;
// P6：路径动画 + 状态机（跨帧存活）
GNg::cPATH_ANIM2D gPathAnim;
bool gPathReady = false;
GNg::cFRAME_RC gSmIdle, gSmRun;
GNg::cANIM_STATE_MACHINE2D gSm;
GN3d::sANIM_PARAMS gSmParams;
uint16_t gSmIdleId = 0xffff, gSmRunId = 0xffff;
bool gSmReady = false;

// ── canvas-c0-c7 C0：画布骨架站点（additive；只在帧0/帧1 运行，golden 基线帧=帧2 逐字节不变）──
GNg::sIMAGE gCanvasRt;   // 离屏画布目标 48×48（帧1 像素站点）
bool gCanvasRtReady = false;
GNg::sIMAGE gGuardRt;    // 漏 End 守卫站点用离屏目标 32×32（帧0）
bool gGuardRtReady = false;
int gCanvasFrame = 0;    // AppDisplay2D 调用计数（=帧号）

const unsigned char *px(const unsigned char *rgba, int w, int x, int y) {
    return rgba + ((size_t)y * w + x) * 4u;
}
int sum3(const unsigned char *p) { return (int)p[0] + p[1] + p[2]; }

// ── C12 全帧 golden sha256 基线（canvas-c0-c7 prep，additive：不改既有站点断言）──
// 逐站点断言只锁采样像素；全帧哈希锁 GN_GrabFrame 整幅 RGBA 字节，任何批处理/着色器/
// 画布改动必须 diff=0。基线文件默认 tests/draw2dCheck/golden_frame.sha256（相对仓库根，
// 与 make draw2dCheck 同 cwd），可用环境变量 DRAW2D_GOLDEN_SHA256 覆盖。首次运行写基线，
// 后续运行逐行比对（格式：宽 高 sha256hex）。SHA-256 为测试本地实现（FIPS 180-4），
// 不新增引擎导出（ABI 只新增约束，C13）。

uint32_t shaRotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

// 一次性 SHA-256：对连续缓冲计算摘要，输出 64 字符小写 hex + NUL。
void sha256Hex(const unsigned char *data, size_t size, char out[65]) {
    static const uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    const size_t padded = ((size + 8) / 64 + 1) * 64; // 0x80 + 零填充 + 64bit 大端长度
    unsigned char blk[64];
    for (size_t off = 0; off < padded; off += 64) {
        for (int i = 0; i < 64; ++i) {
            const size_t idx = off + (size_t)i;
            blk[i] = idx < size ? data[idx] : (unsigned char)(idx == size ? 0x80u : 0u);
        }
        if (off + 64 == padded) {
            const uint64_t bits = (uint64_t)size * 8u;
            for (int i = 0; i < 8; ++i) blk[56 + i] = (unsigned char)(bits >> (56 - 8 * i));
        }
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = ((uint32_t)blk[4 * i] << 24) | ((uint32_t)blk[4 * i + 1] << 16) |
                   ((uint32_t)blk[4 * i + 2] << 8) | (uint32_t)blk[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = shaRotr(w[i - 15], 7) ^ shaRotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = shaRotr(w[i - 2], 17) ^ shaRotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = shaRotr(e, 6) ^ shaRotr(e, 11) ^ shaRotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + s1 + ch + K[i] + w[i];
            const uint32_t s0 = shaRotr(a, 2) ^ shaRotr(a, 13) ^ shaRotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    static const char HEX[] = "0123456789abcdef";
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 4; ++j) {
            out[i * 8 + j * 2]     = HEX[(h[i] >> (28 - 8 * j)) & 0xfu];
            out[i * 8 + j * 2 + 1] = HEX[(h[i] >> (24 - 8 * j)) & 0xfu];
        }
    out[64] = '\0';
}

// 全帧基线比对：首次运行写基线文件并报 PASS；后续运行要求逐字节一致（diff=0）。
void goldenFrameCheck(const unsigned char *rgba, int w, int h, int size) {
    char digest[65];
    sha256Hex(rgba, size > 0 ? (size_t)size : (size_t)w * (size_t)h * 4u, digest);
    const char *path = std::getenv("DRAW2D_GOLDEN_SHA256");
    if (!path || !path[0]) path = "tests/draw2dCheck/golden_frame.sha256";
    char line[160];
    std::snprintf(line, sizeof(line), "%d %d %s\n", w, h, digest);
    char buf[224];
    std::FILE *f = std::fopen(path, "r");
    if (!f) {
        f = std::fopen(path, "w");
        if (!f) {
            std::snprintf(buf, sizeof(buf), "基线文件不可写 %s", path);
            report("d2d.golden.hash", false, buf);
            return;
        }
        std::fputs(line, f);
        std::fclose(f);
        std::snprintf(buf, sizeof(buf), "首次运行写基线 %.16s… (%dx%d)", digest, w, h);
        report("d2d.golden.hash", true, buf);
        return;
    }
    char base[160] = {0};
    const bool got = std::fgets(base, sizeof(base), f) != nullptr;
    std::fclose(f);
    const bool same = got && std::strcmp(base, line) == 0;
    if (same) std::snprintf(buf, sizeof(buf), "全帧 sha256 diff=0 %.16s… (%dx%d)", digest, w, h);
    else std::snprintf(buf, sizeof(buf), "基线不符 base=[%.80s] now=[%.80s]", base, line);
    report("d2d.golden.hash", same, buf);
}

// ── C0 守卫站点（帧0 运行；行为断言，不依赖像素）──
void canvasGuardSites() {
    // 嵌套 Begin 拒绝（C18）：第二次 Begin 返回 false，外层仍活跃，End 正常
    GNg::cCANVAS2D outer;
    const bool first = outer.CanvasBegin(nullptr);
    const bool nested = outer.CanvasBegin(nullptr);
    const bool stillActive = outer.CanvasActive();
    const bool ended = outer.CanvasEnd();
    report("d2d.canvas.guard.nested", first && !nested && stillActive && ended,
           "第二次 Begin 拒绝且外层不受影响");
    // 漏 End always-on 守卫（D2/D8）：析构仍 active → GN_LogErr+计数+强制 End 还原
    const unsigned int before = GNg::cCANVAS2D::CanvasGuardViolations();
    {
        GNg::cCANVAS2D leak;
        if (!gGuardRtReady) {
            gGuardRt.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
            gGuardRtReady = true;
        }
        leak.CanvasBegin(&gGuardRt); // 故意不 End：析构守卫必须触发并还原离屏 pass
    }
    const unsigned int after = GNg::cCANVAS2D::CanvasGuardViolations();
    GNg::cCANVAS2D recover;
    const bool recoverOk = recover.CanvasBegin(nullptr); // 守卫强制 End 后引擎状态可继续用
    recover.CanvasEnd();
    char gbuf[96];
    std::snprintf(gbuf, sizeof(gbuf), "守卫计数 %u→%u，后续 Begin=%d", before, after, (int)recoverOk);
    report("d2d.canvas.guard.missEnd", after == before + 1 && recoverOk, gbuf);
    // sCANVAS_SCOPE RAII：构造 Begin 析构 End
    GNg::cCANVAS2D scoped;
    bool inScope = false;
    {
        GNg::sCANVAS_SCOPE scope(scoped);
        inScope = scoped.CanvasActive();
    }
    report("d2d.canvas.scope.raii", inScope && !scoped.CanvasActive(), "作用域内活跃，出作用域自动 End");
}

// ── C0 像素站点绘制（帧1 运行；帧1 非 golden 基线帧，整幅 Clear 不影响帧2）──
void canvasPixelSites() {
    // 屏幕画布：Begin(nullptr) → Clear 黑 → 画红矩形 → End（屏幕 End no-op）
    GNg::cCANVAS2D screen;
    screen.CanvasBegin(nullptr);
    screen.CanvasClear(0xFF000000u);
    GNg::ImageDraw(nullptr, 40, 200, 60, 40, 0xFFE03030u, 0, 1);
    screen.CanvasEnd();
    // 离屏画布：Begin(&rt) → Clear 黑 → 画绿方块 → End（EndRender 还原主 pass）→ 合成回屏幕
    if (!gCanvasRtReady) {
        gCanvasRt.CreateEmptyToData(48, 48, 1, GNg::CR_RGBA, 1, false, false);
        gCanvasRtReady = true;
    }
    GNg::cCANVAS2D off;
    off.CanvasBegin(&gCanvasRt);
    off.CanvasClear(0xFF000000u);
    GNg::ImageDraw(nullptr, 8, 8, 32, 32, 0xFF30E030u, 0, 1);
    off.CanvasEnd();
    GNg::ImageDraw(&gCanvasRt, 300, 200, 48, 48, 0xFFFFFFFFu, 0, 1);
    // End 还原验证：离屏结束后再画屏幕矩形必须落在主帧（P5/G-F 口径）
    GNg::ImageDraw(nullptr, 400, 200, 40, 40, 0xFF3030E0u, 0, 1);
}

// ── C0 像素站点断言（帧1 独立 grab；不触碰帧2 的 golden 基线比对）──
void canvasPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char cbuf[96];
    const unsigned char *q = px(rgba, w, 70, 220);
    std::snprintf(cbuf, sizeof(cbuf), "(70,220)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.screen.draw", q[0] > 228 && q[1] > 105 && q[1] < 135, cbuf); // E0→241, 30→120
    q = px(rgba, w, 500, 600);
    report("d2d.canvas.screen.clear", sum3(q) < 60, "Clear 黑后矩形外为背景");
    q = px(rgba, w, 324, 224);
    std::snprintf(cbuf, sizeof(cbuf), "(324,224)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.offscreen.draw", q[1] > 228 && q[0] > 105 && q[0] < 135, cbuf);
    q = px(rgba, w, 306, 206);
    report("d2d.canvas.offscreen.clear", sum3(q) < 60, "RT 黑边（绿方块外）");
    q = px(rgba, w, 420, 220);
    std::snprintf(cbuf, sizeof(cbuf), "(420,220)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.offscreen.restore", q[2] > 228 && q[0] > 105 && q[0] < 135, cbuf);
    GN_GrabFrameFree(rgba);
}

// ── canvas-c0-c7 C1：状态栈 + 纯色绘制站点（additive；行为站点帧0，像素站点新独立帧3；
//    帧1=c0 画布像素帧、帧2=golden 基线帧，两者路径零改动）──

// 逐位比对：按字段 memcmp（sCANVAS_STATE 含填充字节，整结构 memcmp 不可靠；
// float 字段按位比较，锁「逐位还原」而非近似相等）。
bool canvasStateSame(const GNg::sCANVAS_STATE &a, const GNg::sCANVAS_STATE &b) {
    return std::memcmp(&a.aTransform, &b.aTransform, sizeof(a.aTransform)) == 0 &&
           std::memcmp(&a.aGlobalAlpha, &b.aGlobalAlpha, sizeof(a.aGlobalAlpha)) == 0 &&
           a.aBlend == b.aBlend &&
           std::memcmp(&a.aClipRect, &b.aClipRect, sizeof(a.aClipRect)) == 0 &&
           a.aHasClip == b.aHasClip &&
           a.aFillColor == b.aFillColor && a.aStrokeColor == b.aStrokeColor &&
           a.aFont == b.aFont &&
           std::memcmp(&a.aLineWidth, &b.aLineWidth, sizeof(a.aLineWidth)) == 0 &&
           a.aLineCap == b.aLineCap && a.aLineJoin == b.aLineJoin;
}

// C1 行为站点（帧0 运行；纯 CPU 断言，不依赖像素）
void canvasStateSites() {
    // 嵌套 Save/Restore parity：两级压栈，弹栈逐级还原
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    GNg::sMAT33 ma; GNg::M33GetMove(&ma, 10.0f, 20.0f);
    cv.CanvasSetTransform(&ma);
    cv.CanvasSetGlobalAlpha(0.25f);
    cv.CanvasSetBlend(GNg::eBLEND_BRIGHT);
    cv.CanvasSetLineWidth(7.0f);
    cv.CanvasSetLineCap(1);
    cv.CanvasSetLineJoin(2);
    const GNg::sCANVAS_STATE stateA = cv.CanvasState();
    cv.CanvasSave();
    GNg::sMAT33 mb; GNg::M33GetScale(&mb, 2.0f, 3.0f);
    cv.CanvasSetTransform(&mb);
    cv.CanvasSetGlobalAlpha(0.75f);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasSetLineWidth(3.0f);
    cv.CanvasSetLineCap(2);
    cv.CanvasSetLineJoin(1);
    const GNg::sCANVAS_STATE stateB = cv.CanvasState();
    cv.CanvasSave();
    cv.CanvasSetGlobalAlpha(1.0f);
    cv.CanvasSetLineWidth(1.0f);
    const bool cDiff = !canvasStateSame(cv.CanvasState(), stateB);
    cv.CanvasRestore();
    const bool backB = canvasStateSame(cv.CanvasState(), stateB);
    cv.CanvasRestore();
    const bool backA = canvasStateSame(cv.CanvasState(), stateA);
    cv.CanvasEnd();
    report("d2d.canvas.state.nestedParity", cDiff && backB && backA, "两级 Save/Restore：C≠B，弹→B，弹→A");

    // Restore 逐位还原：旋转矩阵分量 + 0.1f（非精确二进制 float）按位比对
    GNg::cCANVAS2D cv2;
    cv2.CanvasBegin(nullptr);
    GNg::sMAT33 mr; GNg::M33GetRot(&mr, 33.0f);
    cv2.CanvasSetTransform(&mr);
    cv2.CanvasSetGlobalAlpha(0.1f);
    cv2.CanvasSetLineWidth(2.5f);
    cv2.CanvasSetBlend(GNg::eBLEND_MODULATE);
    cv2.CanvasSetLineCap(2);
    cv2.CanvasSetLineJoin(1);
    const GNg::sCANVAS_STATE snap = cv2.CanvasState();
    cv2.CanvasSave();
    cv2.CanvasSetTransform(nullptr);
    cv2.CanvasSetGlobalAlpha(1.0f);
    cv2.CanvasSetLineWidth(1.0f);
    cv2.CanvasSetBlend(GNg::eBLEND_NULL);
    cv2.CanvasSetLineCap(0);
    cv2.CanvasSetLineJoin(0);
    const bool changed = !canvasStateSame(cv2.CanvasState(), snap);
    cv2.CanvasRestore();
    const bool exact = canvasStateSame(cv2.CanvasState(), snap);
    cv2.CanvasEnd();
    report("d2d.canvas.state.restoreBitwise", changed && exact, "Restore 逐字段 memcmp 逐位还原（旋转矩阵/0.1f alpha）");

    // 栈溢出 always-on 守卫：32 级压满 → 第 33 次拒绝（计数+状态不变）→ 32 级弹回逐位 → 空栈守卫
    GNg::cCANVAS2D cv3;
    cv3.CanvasBegin(nullptr);
    const GNg::sCANVAS_STATE init = cv3.CanvasState();
    const unsigned int gBefore = GNg::cCANVAS2D::CanvasStateGuardViolations();
    cv3.CanvasSave(); // 第 0 级=初始状态
    for (int i = 1; i < GNg::cCANVAS2D::STATE_STACK_MAX; ++i) {
        cv3.CanvasSetGlobalAlpha((float)i / 64.0f);
        cv3.CanvasSave();
    }
    const GNg::sCANVAS_STATE top = cv3.CanvasState();
    cv3.CanvasSave(); // 溢出：depth==STATE_STACK_MAX，守卫拒绝不 OOB
    const unsigned int gAfterPush = GNg::cCANVAS2D::CanvasStateGuardViolations();
    const bool pushGuard = (gAfterPush == gBefore + 1) && canvasStateSame(cv3.CanvasState(), top);
    for (int i = 0; i < GNg::cCANVAS2D::STATE_STACK_MAX; ++i) cv3.CanvasRestore();
    const bool popOk = canvasStateSame(cv3.CanvasState(), init);
    cv3.CanvasRestore(); // 空栈：no-op+告警+计数
    const unsigned int gAfterPop = GNg::cCANVAS2D::CanvasStateGuardViolations();
    const bool popGuard = (gAfterPop == gAfterPush + 1) && canvasStateSame(cv3.CanvasState(), init);
    cv3.CanvasEnd();
    GNg::cCANVAS2D cv4;
    const bool recover = cv4.CanvasBegin(nullptr); // 守卫后引擎仍可用（无 OOB 破坏）
    cv4.CanvasEnd();
    char obuf[96];
    std::snprintf(obuf, sizeof(obuf), "守卫计数 %u→%u→%u，32 级弹回逐位=%d", gBefore, gAfterPush, gAfterPop, (int)popOk);
    report("d2d.canvas.state.overflowGuard", pushGuard && popOk && popGuard && recover, obuf);

    // 空栈 Restore + 默认状态（K4 默认：单位阵/alpha1/NORMAL/lineWidth1）
    GNg::cCANVAS2D cv5;
    cv5.CanvasBegin(nullptr);
    const GNg::sCANVAS_STATE dflt = cv5.CanvasState();
    const unsigned int g0 = GNg::cCANVAS2D::CanvasStateGuardViolations();
    cv5.CanvasRestore();
    const bool guarded = GNg::cCANVAS2D::CanvasStateGuardViolations() == g0 + 1;
    const bool unchanged = canvasStateSame(cv5.CanvasState(), dflt);
    const bool defaults = dflt.aGlobalAlpha == 1.0f && dflt.aBlend == GNg::eBLEND_NORMAL &&
                          dflt.aLineWidth == 1.0f && dflt.aTransform.m11 == 1.0f && dflt.aTransform.m31 == 0.0f;
    cv5.CanvasEnd();
    report("d2d.canvas.state.emptyRestore", guarded && unchanged && defaults, "空栈 no-op+告警+计数，默认状态不变");

    // CanvasTransform 复合语义：MultM33T(当前,xf)=当前先 xf 后；nullptr 语义
    GNg::cCANVAS2D cv6;
    cv6.CanvasBegin(nullptr);
    GNg::sMAT33 t, s;
    GNg::M33GetMove(&t, 10.0f, 20.0f);
    GNg::M33GetScale(&s, 2.0f, 3.0f);
    cv6.CanvasSetTransform(&t);
    cv6.CanvasTransform(&s); // 先平移后缩放：m31=10*2=20，m32=20*3=60
    const bool ts = cv6.CanvasState().aTransform.m11 == 2.0f && cv6.CanvasState().aTransform.m22 == 3.0f &&
                    cv6.CanvasState().aTransform.m31 == 20.0f && cv6.CanvasState().aTransform.m32 == 60.0f;
    cv6.CanvasSetTransform(&s);
    cv6.CanvasTransform(&t); // 先缩放后平移：m31=10，m32=20（平移不被前缩放放大）
    const bool st = cv6.CanvasState().aTransform.m11 == 2.0f &&
                    cv6.CanvasState().aTransform.m31 == 10.0f && cv6.CanvasState().aTransform.m32 == 20.0f;
    cv6.CanvasTransform(nullptr); // no-op
    const bool noop = cv6.CanvasState().aTransform.m31 == 10.0f;
    cv6.CanvasSetTransform(nullptr); // 单位阵
    const bool id = cv6.CanvasState().aTransform.m11 == 1.0f && cv6.CanvasState().aTransform.m31 == 0.0f;
    cv6.CanvasEnd();
    report("d2d.canvas.state.composeOrder", ts && st && noop && id, "MultM33T 当前先 xf 后；nullptr=设单位阵/复合 no-op");

    // 设值器读回 + globalAlpha 钳制 0..1
    GNg::cCANVAS2D cv7;
    cv7.CanvasBegin(nullptr);
    cv7.CanvasSetGlobalAlpha(0.5f);
    cv7.CanvasSetBlend(GNg::eBLEND_DEEPEN);
    cv7.CanvasSetLineWidth(4.0f);
    cv7.CanvasSetLineCap(2);
    cv7.CanvasSetLineJoin(1);
    const bool set = cv7.CanvasState().aGlobalAlpha == 0.5f && cv7.CanvasState().aBlend == GNg::eBLEND_DEEPEN &&
                     cv7.CanvasState().aLineWidth == 4.0f && cv7.CanvasState().aLineCap == 2 && cv7.CanvasState().aLineJoin == 1;
    cv7.CanvasSetGlobalAlpha(2.0f);
    const bool clampHi = cv7.CanvasState().aGlobalAlpha == 1.0f;
    cv7.CanvasSetGlobalAlpha(-1.0f);
    const bool clampLo = cv7.CanvasState().aGlobalAlpha == 0.0f;
    cv7.CanvasEnd();
    report("d2d.canvas.state.setters", set && clampHi && clampLo, "状态设值读回 + alpha 钳制 0..1");
}

// C1 像素站点绘制（帧3 独立像素帧：Clear 黑后画状态驱动内容；不触碰帧1/帧2）
void canvasStatePixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    // 整幅黑底走 C1 FillRect（NULL 混合）：c0 CanvasClear 屏幕路径取 ViewCur ortho
    // （headless 下为默认 800×600，≠实际帧 640×1400，只清上半——越界缺陷已报 lead，
    // 不在 C1 写域修）；FillRect 用实际帧尺寸保证整幅覆盖。
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    // 行A y300..340：纯色 FillRect / StrokeRect / DrawLine（单位阵）+ 恒等 parity
    cv.CanvasFillRect(20, 300, 60, 40, 0xFFE03030u);
    cv.CanvasSetLineWidth(4.0f);
    cv.CanvasStrokeRect(100, 300, 60, 40, 0xFF30E030u);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasDrawLine(200.0f, 320.0f, 280.0f, 320.0f, 0xFFFFFFFFu);
    cv.CanvasFillRect(300, 300, 40, 40, 0xFF30E030u);
    GNg::ImageDraw(nullptr, 360, 300, 40, 40, 0xFF30E030u, 0, 1); // 旧 API 对照
    // 行B y380..410：SetTransform 平移 T(60,0)
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
    cv.CanvasSetTransform(&mv);
    cv.CanvasFillRect(20, 380, 40, 30, 0xFFE03030u); // 落 x80..120
    cv.CanvasSetTransform(nullptr);
    // 行C y460..540：CanvasTransform 复合绕 (100,500) 转 45°（T(-c)·R·T(c)）
    cv.CanvasSave();
    GNg::sMAT33 tn, tp, rot;
    GNg::M33GetMove(&tn, -100.0f, -500.0f);
    GNg::M33GetMove(&tp, 100.0f, 500.0f);
    GNg::M33GetRot(&rot, 45.0f);
    cv.CanvasSetTransform(&tn);
    cv.CanvasTransform(&rot);
    cv.CanvasTransform(&tp);
    cv.CanvasFillRect(80, 480, 40, 40, 0xFFE0E030u); // 菱形
    cv.CanvasRestore();
    // 行D y560..610：复合顺序 ST vs TS（顺序不可交换）
    GNg::sMAT33 sc; GNg::M33GetScale(&sc, 2.0f, 1.0f);
    GNg::sMAT33 mv2; GNg::M33GetMove(&mv2, 30.0f, 0.0f);
    cv.CanvasSave();
    cv.CanvasSetTransform(&sc);
    cv.CanvasTransform(&mv2); // 先缩放后平移 → x310..350
    cv.CanvasFillRect(140, 560, 20, 20, 0xFFE030E0u);
    cv.CanvasRestore();
    cv.CanvasSave();
    cv.CanvasSetTransform(&mv2);
    cv.CanvasTransform(&sc); // 先平移后缩放 → x340..380
    cv.CanvasFillRect(140, 590, 20, 20, 0xFFE08030u);
    cv.CanvasRestore();
    // 行E y640..680：globalAlpha 折入 color alpha + blend 既有参数
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(20, 640, 40, 40, 0xFF202020u); // 底
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    cv.CanvasSetGlobalAlpha(0.5f);
    cv.CanvasFillRect(20, 640, 40, 40, 0xFFFFFFFFu); // ≈199（与旧 normal 格同数学）
    cv.CanvasSetGlobalAlpha(0.0f);
    cv.CanvasFillRect(80, 640, 40, 40, 0xFFFFFFFFu); // alpha0 不可见
    cv.CanvasSetGlobalAlpha(1.0f);
    // 行F y710..790：DrawLine 变换（平移 + 绕 (400,750) 转 90°）
    cv.CanvasSave();
    GNg::sMAT33 mv3; GNg::M33GetMove(&mv3, 0.0f, 40.0f);
    cv.CanvasSetTransform(&mv3);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasDrawLine(200.0f, 720.0f, 280.0f, 720.0f, 0xFFFFFFFFu); // 落 y760
    cv.CanvasRestore();
    cv.CanvasSave();
    GNg::sMAT33 tn2, tp2, rot2;
    GNg::M33GetMove(&tn2, -400.0f, -750.0f);
    GNg::M33GetMove(&tp2, 400.0f, 750.0f);
    GNg::M33GetRot(&rot2, 90.0f);
    cv.CanvasSetTransform(&tn2);
    cv.CanvasTransform(&rot2);
    cv.CanvasTransform(&tp2);
    cv.CanvasDrawLine(360.0f, 750.0f, 440.0f, 750.0f, 0xFFFFFFFFu); // 竖线 x400 y710..790
    cv.CanvasRestore();
    // 行G y800..900：嵌套 Save/Restore 像素 parity（restore 后绘制落外层位置）
    GNg::sMAT33 mv4; GNg::M33GetMove(&mv4, 100.0f, 0.0f);
    cv.CanvasSave();
    cv.CanvasSetTransform(&mv4); // T(100,0)
    cv.CanvasFillRect(20, 800, 40, 40, 0xFFE03030u); // x120..160
    cv.CanvasSave();
    cv.CanvasTransform(&mv4); // T(200,0)
    cv.CanvasFillRect(20, 800, 40, 40, 0xFF30E030u); // x220..260
    cv.CanvasRestore(); // 回 T(100,0)
    cv.CanvasFillRect(20, 840, 40, 20, 0xFF3030E0u); // x120..160 y840..860
    cv.CanvasRestore(); // 回单位阵
    cv.CanvasFillRect(20, 880, 40, 20, 0xFFE0E030u); // x20..60 y880..900
    // 行H y815..855 右：lineWidth 状态（屏幕像素宽）
    cv.CanvasSetLineWidth(10.0f);
    cv.CanvasDrawLine(480.0f, 820.0f, 560.0f, 820.0f, 0xFFFFFFFFu);
    cv.CanvasSetLineWidth(2.0f);
    cv.CanvasDrawLine(480.0f, 850.0f, 560.0f, 850.0f, 0xFFFFFFFFu);
    cv.CanvasEnd();
}

// C1 像素站点断言（帧3 独立 grab；不触碰帧2 的 golden 基线比对）
void canvasStatePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c1.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[96];
    const unsigned char *q = px(rgba, w, 50, 320);
    std::snprintf(buf, sizeof(buf), "(50,320)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c1.fill", q[0] > 228 && q[1] > 105 && q[1] < 135, buf); // E0→241, 30→120
    q = px(rgba, w, 101, 320);
    report("d2d.canvas.c1.strokeEdge", q[1] > 228 && q[0] > 105 && q[0] < 135, "左边框 x100±2 绿");
    q = px(rgba, w, 130, 320);
    report("d2d.canvas.c1.strokeHollow", sum3(q) < 60, "边框中心为背景");
    q = px(rgba, w, 240, 320);
    report("d2d.canvas.c1.line", sum3(q) > 500, "线中心亮");
    q = px(rgba, w, 240, 310);
    report("d2d.canvas.c1.lineOut", sum3(q) < 60, "线外 10px 背景");
    q = px(rgba, w, 320, 320);
    const unsigned char *q2 = px(rgba, w, 380, 320);
    report("d2d.canvas.c1.identityParity", sum3(q) > 400 && std::abs((int)q[0]-q2[0])<6 && std::abs((int)q[1]-q2[1])<6 && std::abs((int)q[2]-q2[2])<6, "画布单位阵 xf 与旧 API 同色");
    q = px(rgba, w, 100, 395);
    report("d2d.canvas.c1.xfTranslateOn", sum3(q) > 400, "T(60,0) 落 x80..120");
    q = px(rgba, w, 40, 395);
    report("d2d.canvas.c1.xfTranslateOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 100, 500);
    report("d2d.canvas.c1.xfRotateCenter", q[0] > 228 && q[1] > 228 && q[2] > 105 && q[2] < 135, "绕心 45° 菱形中心黄");
    q = px(rgba, w, 82, 482);
    report("d2d.canvas.c1.xfRotateCornerOut", sum3(q) < 60, "原角点位置背景");
    q = px(rgba, w, 330, 570);
    report("d2d.canvas.c1.composeST", sum3(q) > 400, "先缩放后平移 x310..350");
    q = px(rgba, w, 370, 570);
    report("d2d.canvas.c1.composeSTout", sum3(q) < 60, "ST 矩形不到 370");
    q = px(rgba, w, 360, 600);
    report("d2d.canvas.c1.composeTS", sum3(q) > 400, "先平移后缩放 x340..380");
    q = px(rgba, w, 40, 660);
    std::snprintf(buf, sizeof(buf), "(40,660)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c1.alphaHalf", q[0] > 170 && q[0] < 225, buf); // ≈199 与旧 normal 格同口径
    q = px(rgba, w, 100, 660);
    report("d2d.canvas.c1.alphaZero", sum3(q) < 60, "alpha0 不可见");
    q = px(rgba, w, 240, 760);
    report("d2d.canvas.c1.lineTranslateOn", sum3(q) > 500, "T(0,40) 线落 y760");
    q = px(rgba, w, 240, 720);
    report("d2d.canvas.c1.lineTranslateOff", sum3(q) < 60, "原 y720 背景");
    q = px(rgba, w, 400, 730);
    report("d2d.canvas.c1.lineRotateOn", sum3(q) > 500, "90° 旋转竖线 x400");
    q = px(rgba, w, 370, 750);
    report("d2d.canvas.c1.lineRotateOff", sum3(q) < 60, "原水平位置背景");
    q = px(rgba, w, 140, 820);
    report("d2d.canvas.c1.nestOuter", q[0] > 228 && q[1] > 105 && q[1] < 135, "外层 T(100) 红 x120..160");
    q = px(rgba, w, 240, 820);
    report("d2d.canvas.c1.nestInner", q[1] > 228 && q[0] > 105 && q[0] < 135, "内层 T(200) 绿 x220..260");
    q = px(rgba, w, 140, 850);
    report("d2d.canvas.c1.nestRestore1", q[2] > 228 && q[0] > 105 && q[0] < 135, "弹回外层 T(100) 蓝");
    q = px(rgba, w, 40, 890);
    report("d2d.canvas.c1.nestRestore0", q[0] > 228 && q[1] > 228 && q[2] > 105 && q[2] < 135, "弹回单位阵黄 x20..60");
    q = px(rgba, w, 240, 850);
    report("d2d.canvas.c1.nestNoLeak", sum3(q) < 60, "内层变换不泄漏到 restore 后绘制");
    q = px(rgba, w, 520, 823);
    report("d2d.canvas.c1.width10on", sum3(q) > 500, "宽 10 覆盖 y823");
    q = px(rgba, w, 520, 812);
    report("d2d.canvas.c1.width10off", sum3(q) < 60, "y812 在宽 10 外");
    q = px(rgba, w, 520, 850);
    report("d2d.canvas.c1.width2on", sum3(q) > 500, "宽 2 中心亮");
    q = px(rgba, w, 520, 845);
    report("d2d.canvas.c1.width2off", sum3(q) < 60, "y845 在宽 2 外");
    GN_GrabFrameFree(rgba);
}
// ── canvas-c0-c7 C2：保留路径 + 填充/描边站点（additive；行为站点帧0，像素站点新独立帧4/5；
//    帧1/2/3 渲染路径零改动，golden 基线帧=帧2 逐字节不变）──

// C2 行为站点（帧0 运行；纯 CPU 断言，不依赖像素）
void canvasPathSites() {
    // record/clear/empty：MoveTo/LineTo 开放轮廓 + Rect 独立闭合轮廓
    GNg::cPATH2D p;
    const bool empty0 = p.PathEmpty();
    p.PathMoveTo(10.0f, 20.0f);
    p.PathLineTo(30.0f, 40.0f);
    p.PathRect(0.0f, 0.0f, 10.0f, 10.0f);
    const int cnt = p.PathContourCount();
    p.PathClear();
    report("d2d.canvas.path.record", empty0 && cnt == 2 && p.PathEmpty() && p.PathContourCount() == 0,
           "MoveTo/LineTo+Rect=2 轮廓，Clear 归零");

    // PathTransform 纯函数：变换副本、原路径逐位不变、nullptr=恒等副本
    p.PathRect(0.0f, 0.0f, 40.0f, 20.0f);
    std::vector<GNg::cPATH2D::sFLAT_CONTOUR> fa, fb, fq, fr;
    p.PathFlatten(fa);
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 100.0f, 50.0f);
    const GNg::cPATH2D q = p.PathTransform(&mv);
    p.PathFlatten(fb);
    q.PathFlatten(fq);
    const GNg::cPATH2D r = p.PathTransform(nullptr);
    r.PathFlatten(fr);
    const bool shapeSame = fa.size() == 1 && fb.size() == 1 && fq.size() == 1 && fr.size() == 1 &&
        fa[0].aPts.size() == fb[0].aPts.size() && fa[0].aPts.size() == fq[0].aPts.size() &&
        fa[0].aPts.size() == fr[0].aPts.size() && fa[0].aPts.size() == 4;
    bool orig = true, moved = true;
    for (size_t i = 0; shapeSame && i < fa[0].aPts.size(); ++i) {
        if (std::memcmp(&fa[0].aPts[i], &fb[0].aPts[i], sizeof(GNg::sVEC2)) != 0) orig = false;
        if (std::fabs(fq[0].aPts[i].x - (fa[0].aPts[i].x + 100.0f)) > 1e-4f ||
            std::fabs(fq[0].aPts[i].y - (fa[0].aPts[i].y + 50.0f)) > 1e-4f) moved = false;
    }
    const bool idcopy = shapeSame &&
        std::memcmp(fr[0].aPts.data(), fa[0].aPts.data(), fa[0].aPts.size() * sizeof(GNg::sVEC2)) == 0;
    report("d2d.canvas.path.transformPure", shapeSame && orig && moved && idcopy,
           "副本 +100/+50，原路径逐位不变，nullptr=恒等副本");

    // flatten：rect 4 点闭合；bezier 细分 >2 点端点精确；arc 90° 终点 (0,10)
    p.PathClear();
    p.PathMoveTo(0.0f, 0.0f);
    p.PathBezier(10.0f, -20.0f, 30.0f, -20.0f, 40.0f, 0.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool bez = fa.size() == 1 && fa[0].aPts.size() > 2 &&
        fa[0].aPts.front().x == 0.0f && fa[0].aPts.front().y == 0.0f &&
        std::fabs(fa[0].aPts.back().x - 40.0f) < 1e-4f && std::fabs(fa[0].aPts.back().y) < 1e-4f;
    p.PathClear();
    p.PathArc(0.0f, 0.0f, 10.0f, 0.0f, 90.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool arc = fa.size() == 1 && fa[0].aPts.size() >= 3 &&
        std::fabs(fa[0].aPts.back().x) < 0.01f && std::fabs(fa[0].aPts.back().y - 10.0f) < 0.01f;
    p.PathClear();
    p.PathRect(0.0f, 0.0f, 10.0f, 10.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool rect = fa.size() == 1 && fa[0].aPts.size() == 4 && fa[0].aClosed;
    report("d2d.canvas.path.flatten", bez && arc && rect, "bezier 细分/arc 终点(0,10)/rect 4 点闭合");

    // close 语义：闭合后当前点=起点，后续 LineTo 自该点起新轮廓
    p.PathClear();
    p.PathMoveTo(0.0f, 0.0f);
    p.PathLineTo(10.0f, 0.0f);
    p.PathLineTo(10.0f, 10.0f);
    p.PathClose();
    p.PathLineTo(20.0f, 20.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool close = fa.size() == 2 && fa[0].aClosed && fa[0].aPts.size() == 3 &&
        fa[1].aPts.size() == 2 && fa[1].aPts[0].x == 0.0f && fa[1].aPts[0].y == 0.0f &&
        fa[1].aPts[1].x == 20.0f && fa[1].aPts[1].y == 20.0f;
    report("d2d.canvas.path.close", close, "close 后 LineTo 自起点起新轮廓");

    // arcTo 切线弧：终点=切点 T1(10,0)，非拐角 (0,0)/(20,0)
    p.PathClear();
    p.PathMoveTo(0.0f, 20.0f);
    p.PathArcTo(0.0f, 0.0f, 20.0f, 0.0f, 10.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool arcto = fa.size() == 1 &&
        std::fabs(fa[0].aPts.back().x - 10.0f) < 0.01f && std::fabs(fa[0].aPts.back().y) < 0.01f;
    report("d2d.canvas.path.arcTo", arcto, "arcTo 终点=切点 (10,0)");

    // ellipse/roundrect：闭合轮廓 + 曲线细分点数
    p.PathClear();
    p.PathEllipse(50.0f, 50.0f, 30.0f, 20.0f);
    p.PathRoundRect(0.0f, 0.0f, 40.0f, 30.0f, 8.0f);
    fa.clear(); p.PathFlatten(fa);
    const bool shapes = fa.size() == 2 && fa[0].aClosed && fa[1].aClosed &&
        fa[0].aPts.size() >= 8 && fa[1].aPts.size() >= 12;
    report("d2d.canvas.path.shapes", shapes, "ellipse/roundrect 闭合轮廓+曲线细分");
}
// C2 填充像素站点绘制（帧4 独立像素帧；黑底走 FillRect 整幅，M-known-defects-59 绕行）
void canvasPathFillPixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    GNg::cPATH2D p;
    // 行A y300..340：rect 填充 + 孔洞（nonzero 默认：外 CW + 孔 CCW）
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(20.0f, 300.0f, 60.0f, 40.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathRect(120.0f, 300.0f, 80.0f, 40.0f);
    p.PathMoveTo(140.0f, 310.0f);
    p.PathLineTo(140.0f, 330.0f);
    p.PathLineTo(180.0f, 330.0f);
    p.PathLineTo(180.0f, 310.0f);
    p.PathClose();
    cv.CanvasFill(p);
    // 行B y400..450：nonzero/evenodd 同向嵌套差异 + nonzero 部分重叠并集
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRect(20.0f, 400.0f, 80.0f, 50.0f);
    p.PathRect(40.0f, 410.0f, 40.0f, 30.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 内绕数 2 → 填
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathRect(160.0f, 400.0f, 80.0f, 50.0f);
    p.PathRect(180.0f, 410.0f, 40.0f, 30.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_EVENODD); // 内深度 1 → 孔
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(280.0f, 400.0f, 60.0f, 40.0f);
    p.PathRect(310.0f, 410.0f, 60.0f, 40.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 部分重叠=并集
    // 行C y500..560：ellipse / roundrect / 孔中岛（nonzero）
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathEllipse(60.0f, 530.0f, 30.0f, 20.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRoundRect(120.0f, 500.0f, 80.0f, 50.0f, 12.0f);
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathRect(240.0f, 500.0f, 80.0f, 60.0f);
    p.PathMoveTo(250.0f, 510.0f);
    p.PathLineTo(250.0f, 550.0f);
    p.PathLineTo(310.0f, 550.0f);
    p.PathLineTo(310.0f, 510.0f);
    p.PathClose();
    p.PathRect(265.0f, 520.0f, 30.0f, 20.0f);
    cv.CanvasFill(p, GNg::eCANVAS_FILL_NONZERO); // 孔 w0、岛 w1 → 岛填
    // 行D y600..670：arc 饼 / bezier 闭合形 / quadratic 闭合形 / arcTo 圆角块
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathMoveTo(60.0f, 640.0f);
    p.PathArc(60.0f, 640.0f, 30.0f, 0.0f, 90.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathMoveTo(140.0f, 660.0f);
    p.PathBezier(160.0f, 600.0f, 200.0f, 600.0f, 220.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathMoveTo(260.0f, 660.0f);
    p.PathQuadratic(290.0f, 600.0f, 320.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE0E030u);
    p.PathMoveTo(360.0f, 660.0f);
    p.PathLineTo(360.0f, 620.0f);
    p.PathArcTo(360.0f, 600.0f, 380.0f, 600.0f, 15.0f);
    p.PathLineTo(420.0f, 600.0f);
    p.PathLineTo(420.0f, 660.0f);
    p.PathClose();
    cv.CanvasFill(p);
    // 行E y720..770：矩阵传值 + PathTransform 纯函数像素版（原路径/副本/旋转副本）
    p.PathClear();
    cv.CanvasSetFillColor(0xFFE03030u);
    p.PathRect(20.0f, 720.0f, 40.0f, 40.0f);
    cv.CanvasSave();
    GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
    cv.CanvasSetTransform(&mv);
    cv.CanvasFill(p); // 落 x80..120
    cv.CanvasRestore();
    p.PathClear();
    cv.CanvasSetFillColor(0xFF30E030u);
    p.PathRect(180.0f, 720.0f, 40.0f, 40.0f);
    GNg::sMAT33 mv2; GNg::M33GetMove(&mv2, 100.0f, 0.0f);
    const GNg::cPATH2D q = p.PathTransform(&mv2);
    cv.CanvasFill(p); // 原路径 x180..220（纯函数不改原路径）
    cv.CanvasFill(q); // 副本 x280..320
    p.PathClear();
    cv.CanvasSetFillColor(0xFF3030E0u);
    p.PathRect(360.0f, 720.0f, 40.0f, 40.0f);
    GNg::sMAT33 tn, tp, rot;
    GNg::M33GetMove(&tn, -380.0f, -740.0f);
    GNg::M33GetMove(&tp, 380.0f, 740.0f);
    GNg::M33GetRot(&rot, 45.0f);
    GNg::sMAT33 rm = tn; GNg::MultM33T(&rm, &rot); GNg::MultM33T(&rm, &tp);
    const GNg::cPATH2D rq = p.PathTransform(&rm);
    cv.CanvasFill(rq); // 菱形中心 (380,740)
    cv.CanvasEnd();
}

// C2 填充像素站点断言（帧4 独立 grab；不触碰帧2 的 golden 基线比对）
void canvasPathFillPixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c2.fillGrab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[96];
    const unsigned char *q;
    // 行A：rect / 孔洞
    q = px(rgba, w, 50, 320);
    std::snprintf(buf, sizeof(buf), "(50,320)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c2.rectIn", q[0] > 228 && q[1] > 105 && q[1] < 135, buf);
    q = px(rgba, w, 90, 320);
    report("d2d.canvas.c2.rectOut", sum3(q) < 60, "rect 外背景");
    q = px(rgba, w, 130, 320);
    report("d2d.canvas.c2.holeRing", q[1] > 228 && q[0] > 105 && q[0] < 135, "孔外环绿");
    q = px(rgba, w, 160, 320);
    report("d2d.canvas.c2.holeEmpty", sum3(q) < 60, "nonzero 孔空（CCW 绕数抵消）");
    // 行B：nonzero/evenodd 差异 + 部分重叠并集
    q = px(rgba, w, 60, 425);
    report("d2d.canvas.c2.nonzeroInner", sum3(q) > 400, "同向嵌套 nonzero 内绕数 2 填");
    q = px(rgba, w, 200, 425);
    report("d2d.canvas.c2.evenoddInner", sum3(q) < 60, "同向嵌套 evenodd 内深度 1 孔");
    q = px(rgba, w, 165, 425);
    report("d2d.canvas.c2.evenoddRing", sum3(q) > 400, "evenodd 外环填");
    q = px(rgba, w, 325, 425);
    report("d2d.canvas.c2.overlapOn", sum3(q) > 400, "nonzero 部分重叠区填（并集）");
    q = px(rgba, w, 360, 445);
    report("d2d.canvas.c2.overlapTail", sum3(q) > 400, "nonzero 单轮廓区填");
    // 行C：ellipse / roundrect / 孔中岛
    q = px(rgba, w, 60, 530);
    report("d2d.canvas.c2.ellipseIn", sum3(q) > 400, "椭圆中心有色");
    q = px(rgba, w, 60, 556);
    report("d2d.canvas.c2.ellipseOut", sum3(q) < 60, "ry=20 外（556）背景");
    q = px(rgba, w, 160, 525);
    report("d2d.canvas.c2.roundIn", sum3(q) > 400, "圆角矩形中心有色");
    q = px(rgba, w, 122, 502);
    report("d2d.canvas.c2.roundCorner", sum3(q) < 60, "尖角位置被切掉");
    q = px(rgba, w, 244, 530);
    report("d2d.canvas.c2.islandRing", sum3(q) > 400, "孔中岛外环有色");
    q = px(rgba, w, 255, 515);
    report("d2d.canvas.c2.islandHole", sum3(q) < 60, "孔区（岛外）空");
    q = px(rgba, w, 280, 530);
    report("d2d.canvas.c2.islandIn", sum3(q) > 400, "孔内岛填（nonzero w1）");
    // 行D：arc 饼 / bezier / quadratic / arcTo
    q = px(rgba, w, 75, 655);
    report("d2d.canvas.c2.arcPieIn", sum3(q) > 400, "90° 饼内有色");
    q = px(rgba, w, 45, 625);
    report("d2d.canvas.c2.arcPieOut", sum3(q) < 60, "对侧象限背景");
    q = px(rgba, w, 180, 640);
    report("d2d.canvas.c2.bezierIn", sum3(q) > 400, "bezier 闭合形内有色");
    q = px(rgba, w, 180, 600);
    report("d2d.canvas.c2.bezierOut", sum3(q) < 60, "曲线顶点上方背景");
    q = px(rgba, w, 290, 645);
    report("d2d.canvas.c2.quadIn", sum3(q) > 400, "quadratic 闭合形内有色");
    q = px(rgba, w, 290, 615);
    report("d2d.canvas.c2.quadOut", sum3(q) < 60, "曲线顶点上方背景");
    q = px(rgba, w, 390, 630);
    report("d2d.canvas.c2.arcToIn", sum3(q) > 400, "arcTo 圆角块内有色");
    q = px(rgba, w, 362, 602);
    report("d2d.canvas.c2.arcToCorner", sum3(q) < 60, "arcTo 圆角切掉处背景");
    // 行E：矩阵传值 / PathTransform 纯函数
    q = px(rgba, w, 100, 740);
    report("d2d.canvas.c2.xfOn", sum3(q) > 400, "T(60,0) 填充落 x80..120");
    q = px(rgba, w, 40, 740);
    report("d2d.canvas.c2.xfOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 200, 740);
    report("d2d.canvas.c2.origIn", sum3(q) > 400, "PathTransform 原路径不变");
    q = px(rgba, w, 300, 740);
    report("d2d.canvas.c2.copyIn", sum3(q) > 400, "变换副本落 x280..320");
    q = px(rgba, w, 380, 740);
    report("d2d.canvas.c2.rotCenter", sum3(q) > 400, "45° 旋转副本菱形中心有色");
    q = px(rgba, w, 362, 722);
    report("d2d.canvas.c2.rotCorner", sum3(q) < 60, "原角点位置背景");
    GN_GrabFrameFree(rgba);
}
// C2 描边像素站点绘制（帧5 独立像素帧：3×3 cap/join 全组合网格 + 屏幕像素宽 + 闭合环）
void canvasStrokePixelSites() {
    GNg::cCANVAS2D cv;
    cv.CanvasBegin(nullptr);
    cv.CanvasSetBlend(GNg::eBLEND_NULL);
    cv.CanvasFillRect(0, 0, gWidth, gHeight, 0xFF000000u);
    cv.CanvasSetBlend(GNg::eBLEND_NORMAL);
    cv.CanvasSetStrokeColor(0xFFFFFFFFu);
    cv.CanvasSetLineWidth(16.0f); // hw=8
    GNg::cPATH2D p;
    const int cx[3] = {20, 220, 420};  // join 列：0=miter 1=round 2=bevel
    const int cy[3] = {300, 470, 640}; // cap 行：0=butt 1=round 2=square
    for (int ci = 0; ci < 3; ++ci) {
        for (int ji = 0; ji < 3; ++ji) {
            cv.CanvasSetLineCap((unsigned char)ci);
            cv.CanvasSetLineJoin((unsigned char)ji);
            p.PathClear();
            p.PathMoveTo((float)(cx[ji] + 20), (float)(cy[ci] + 30));
            p.PathLineTo((float)(cx[ji] + 100), (float)(cy[ci] + 30));
            p.PathLineTo((float)(cx[ji] + 100), (float)(cy[ci] + 110));
            cv.CanvasStroke(p);
        }
    }
    // 屏幕像素宽：S(3,3) 下宽 6 → 屏幕 hw3（不随矩阵缩放成 hw9）
    cv.CanvasSetStrokeColor(0xFFE03030u);
    cv.CanvasSetLineWidth(6.0f);
    cv.CanvasSetLineCap(0);
    cv.CanvasSetLineJoin(0);
    cv.CanvasSave();
    GNg::sMAT33 sc; GNg::M33GetScale(&sc, 3.0f, 3.0f);
    cv.CanvasSetTransform(&sc);
    p.PathClear();
    p.PathMoveTo(20.0f, 270.0f);
    p.PathLineTo(60.0f, 270.0f);
    cv.CanvasStroke(p); // 屏幕 (60,810)-(180,810)
    cv.CanvasRestore();
    // 闭合轮廓描边（rect 环，miter 角）
    cv.CanvasSetStrokeColor(0xFF30E030u);
    cv.CanvasSetLineWidth(8.0f);
    p.PathClear();
    p.PathRect(240.0f, 780.0f, 80.0f, 60.0f);
    cv.CanvasStroke(p);
    // 描边色状态（aStrokeColor 消费）
    cv.CanvasSetStrokeColor(0xFF3030E0u);
    cv.CanvasSetLineWidth(6.0f);
    p.PathClear();
    p.PathMoveTo(400.0f, 790.0f);
    p.PathLineTo(480.0f, 790.0f);
    cv.CanvasStroke(p);
    cv.CanvasEnd();
}

// C2 描边像素站点断言（帧5 独立 grab；9 组合 ×4 探针 + 宽/闭合/色 8）
void canvasStrokePixelCheck() {
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.canvas.c2.strokeGrab", false, "GN_GrabFrame 返回空");
        return;
    }
    const int cx[3] = {20, 220, 420};
    const int cy[3] = {300, 470, 640};
    const char *capName[3] = {"butt", "round", "square"};
    const char *joinName[3] = {"miter", "round", "bevel"};
    char name[64], buf[96];
    for (int ci = 0; ci < 3; ++ci) {
        for (int ji = 0; ji < 3; ++ji) {
            const int x0 = cx[ji], y0 = cy[ci];
            const unsigned char *q;
            // capP：起点前 4px → square/round 有色，butt 背景
            q = px(rgba, w, x0 + 16, y0 + 30);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.capP", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 16, y0 + 30, sum3(q));
            report(name, ci == 0 ? sum3(q) < 60 : sum3(q) > 500, buf);
            // capQ：起点斜外 9.19px → 仅 square 有色（round 半径 8 不及）
            q = px(rgba, w, x0 + 13, y0 + 23);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.capQ", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 13, y0 + 23, sum3(q));
            report(name, ci == 2 ? sum3(q) > 500 : sum3(q) < 60, buf);
            // joinJ：miter 尖内、round 半径外 → 仅 miter 有色
            q = px(rgba, w, x0 + 106, y0 + 23);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.joinJ", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 106, y0 + 23, sum3(q));
            report(name, ji == 0 ? sum3(q) > 500 : sum3(q) < 60, buf);
            // joinK：round 半径内、bevel 斜边外 → miter/round 有色，bevel 背景
            q = px(rgba, w, x0 + 105, y0 + 25);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.joinK", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 105, y0 + 25, sum3(q));
            report(name, ji == 2 ? sum3(q) < 60 : sum3(q) > 500, buf);
            // segOn：水平段内部 → 全组合有色（段 quad 绕向/剔除回归）
            q = px(rgba, w, x0 + 60, y0 + 30);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.segOn", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 60, y0 + 30, sum3(q));
            report(name, sum3(q) > 500, buf);
            // endP：末端外 4px → square/round 有色，butt 背景（末端 cap 绕向回归）
            q = px(rgba, w, x0 + 100, y0 + 114);
            std::snprintf(name, sizeof(name), "d2d.canvas.c2.%s.%s.endP", capName[ci], joinName[ji]);
            std::snprintf(buf, sizeof(buf), "(%d,%d) sum=%d", x0 + 100, y0 + 114, sum3(q));
            report(name, ci == 0 ? sum3(q) < 60 : sum3(q) > 500, buf);
        }
    }
    const unsigned char *q;
    q = px(rgba, w, 170, 810);
    report("d2d.canvas.c2.widthPosOn", sum3(q) > 400, "S(3,3) 线落屏幕 x60..180");
    q = px(rgba, w, 30, 810);
    report("d2d.canvas.c2.widthPosOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 120, 811);
    report("d2d.canvas.c2.widthScreenOn", sum3(q) > 400, "宽 6 屏幕 hw3 覆盖 y811");
    q = px(rgba, w, 120, 816);
    report("d2d.canvas.c2.widthScreenOff", sum3(q) < 60, "y816 在宽 6 外（宽若随矩阵缩放则在此内）");
    q = px(rgba, w, 280, 780);
    report("d2d.canvas.c2.closedEdge", sum3(q) > 400, "闭合环顶边有色");
    q = px(rgba, w, 280, 810);
    report("d2d.canvas.c2.closedHollow", sum3(q) < 60, "环中心背景");
    q = px(rgba, w, 238, 778);
    report("d2d.canvas.c2.closedCorner", sum3(q) > 400, "闭合环 miter 角补几何有色");
    q = px(rgba, w, 440, 790);
    std::snprintf(buf, sizeof(buf), "(440,790)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.canvas.c2.strokeColor", q[2] > 228 && q[0] > 105 && q[0] < 135, buf);
    GN_GrabFrameFree(rgba);
}
void onFrame(int index) {
    if (index == 5) { canvasStrokePixelCheck(); return; } // C2 描边独立像素帧（帧5；golden 基线帧=帧2 不受影响）
    if (index == 4) { canvasPathFillPixelCheck(); return; } // C2 填充独立像素帧（帧4；golden 基线帧=帧2 不受影响）
    if (index == 3) { canvasStatePixelCheck(); return; } // C1 独立像素帧（帧3；golden 基线帧=帧2 不受影响）
    if (index == 1) { canvasPixelCheck(); return; } // C0 画布像素站点（独立帧1，golden 基线帧=帧2 不受影响）
    if (index != 2) return;
    int w = 0, h = 0, size = 0;
    unsigned char *rgba = GN_GrabFrame(&w, &h, &size);
    if (!rgba || w <= 0 || h <= 0) {
        report("d2d.grab", false, "GN_GrabFrame 返回空");
        return;
    }
    char buf[160];

    // ── 纯色 quad ──
    const unsigned char *q = px(rgba, w, 50, 40);
    std::snprintf(buf, sizeof(buf), "(50,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.quad.solid", q[0] > 228 && q[0] < 252 && q[1] > 105 && q[1] < 135, buf); // E0→241, 30→120

    // ── 纹理采样（8×8 红图放大到 40×40）──
    q = px(rgba, w, 120, 40);
    std::snprintf(buf, sizeof(buf), "(120,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.image.sample", q[0] > 150 && q[1] < 100 && q[2] < 100, buf);

    // ── 四角渐变：两个三角形 (TL,TR,BR)+(TL,BR,BL)，中心在对角线上 = (c0+c2)/2 ──
    // c0=红(TL) c1=绿(TR) c2=蓝(BR) c3=白(BL) → 中心≈(127,0,127)。锁的是当前插值行为。
    q = px(rgba, w, 200, 40);
    std::snprintf(buf, sizeof(buf), "中心(200,40)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.grad.center", q[0] > 160 && q[0] < 212 && q[1] < 50 && q[2] > 160 && q[2] < 212, buf); // 线性0.5→sRGB≈188；像素中心略偏对角线带少量白角分量
    q = px(rgba, w, 236, 24);
    report("d2d.grad.cornerTR", q[1] > q[0] + 40 && q[1] > q[2] + 40, "近 TR 角绿主导");
    q = px(rgba, w, 164, 56);
    report("d2d.grad.cornerBL", q[0] > 150 && q[1] > 150 && q[2] > 150, "近 BL 角白");

    // ── 粗线段（水平，宽 8，中心对齐）──
    q = px(rgba, w, 70, 100);
    report("d2d.line.thick", sum3(q) > 500, "线上像素亮");
    q = px(rgba, w, 70, 90);
    report("d2d.line.thickOut", sum3(q) < 60, "线外 10px 处为背景");

    // ── 矩形边框（lw=4）──
    q = px(rgba, w, 152, 100);
    report("d2d.frame.edge", q[1] > 228 && q[0] > 100 && q[0] < 140, "左边框内像素绿（E0→241,30→120）");
    q = px(rgba, w, 190, 100);
    report("d2d.frame.center", sum3(q) < 60, "框中心为背景");

    // ── 旋转 45°（菱形）：中心有色，原角点位置无色 ──
    q = px(rgba, w, 280, 100);
    report("d2d.rot.center", q[0] > 228 && q[1] > 228 && q[2] > 100 && q[2] < 140, "旋转中心黄（E0→241,30→120）");
    q = px(rgba, w, 262, 82);
    report("d2d.rot.cornerOut", sum3(q) < 60, "未旋转角点位置为背景");

    // ── 嵌套剪裁：外(20,140,100,50) ∩ 内(60,160,100,50) = (60,160)-(120,190) ──
    q = px(rgba, w, 80, 170);
    report("d2d.scissor.inside", q[0] > 150 && q[2] > 150 && q[1] < 120, "交集内洋红");
    q = px(rgba, w, 30, 150);
    report("d2d.scissor.outerOnly", sum3(q) < 60, "外框内/交集外被裁");
    q = px(rgba, w, 150, 170);
    report("d2d.scissor.outside", sum3(q) < 60, "外框外被裁");
    q = px(rgba, w, 220, 160);
    report("d2d.scissor.noLeak", q[1] > 228 && q[2] > 228 && q[0] > 100 && q[0] < 140, "撤剪裁后青矩形不被泄漏吞掉");

    // ── 混合模式（每格 40×40，底 + 叠加）──
    q = px(rgba, w, 40, 230);
    report("d2d.blend.null", q[0] > 228 && q[1] > 100 && q[1] < 140, "NULL(0) 直接覆盖为红");
    q = px(rgba, w, 100, 230);
    std::snprintf(buf, sizeof(buf), "(100,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.normal", q[0] > 170 && q[0] < 225 && q[1] > 170 && q[1] < 225, buf); // 线性混合 0.125×0.5+1×0.5≈0.56→sRGB≈199
    q = px(rgba, w, 160, 230);
    std::snprintf(buf, sizeof(buf), "(160,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.bright", q[0] > 160 && q[0] < 215, buf); // 线性加法 0.251×2≈0.50→sRGB≈188
    q = px(rgba, w, 220, 230);
    std::snprintf(buf, sizeof(buf), "(220,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.multiply", q[0] > 110 && q[0] < 165, buf); // 线性乘法 0.502²≈0.25→sRGB≈137
    q = px(rgba, w, 280, 230);
    std::snprintf(buf, sizeof(buf), "(280,230)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.blackmask", q[0] > 135 && q[0] < 195, buf); // 0.753×(1-0.502)≈0.375→sRGB≈165
    q = px(rgba, w, 340, 230);
    report("d2d.blend.dstAlphaMask", q[0] > 228 && q[1] > 100 && q[1] < 140, "DST_ALPHA_MASK(14)：离屏 dstA=1 → src 直通");

    // ── 文本（字库路径）──
    long lit = 0;
    for (int y = 280; y < 312 && y < h; ++y)
        for (int x = 20; x < 100 && x < w; ++x)
            if (sum3(px(rgba, w, x, y)) > 200) ++lit;
    std::snprintf(buf, sizeof(buf), "文本区亮像素=%ld", lit);
    report("d2d.text.pixels", lit > 20, buf);

    // ── P1 图元（行6 y340..400）──
    q = px(rgba, w, 30, 360);
    report("d2d.point.on", sum3(q) > 400, "点中心有色");
    q = px(rgba, w, 30, 350);
    report("d2d.point.off", sum3(q) < 60, "点外为背景");
    q = px(rgba, w, 90, 370);
    report("d2d.circle.center", sum3(q) > 400, "圆心有色");
    q = px(rgba, w, 113, 370);
    report("d2d.circle.edge", sum3(q) > 400, "r-2 处有色");
    q = px(rgba, w, 118, 370);
    report("d2d.circle.out", sum3(q) < 60, "r+3 处背景");
    q = px(rgba, w, 170, 395);
    report("d2d.arc.on", sum3(q) > 400, "90° 弧带中点有色");
    q = px(rgba, w, 170, 370);
    report("d2d.arc.hollow", sum3(q) < 60, "弧心空（非饼）");
    q = px(rgba, w, 267, 370);
    report("d2d.ring.on", sum3(q) > 400, "环带中径有色");
    q = px(rgba, w, 250, 370);
    report("d2d.ring.hollow", sum3(q) < 60, "环心空");
    q = px(rgba, w, 275, 370);
    report("d2d.ring.out", sum3(q) < 60, "环外背景");

    // ── 行7 y410..470：多边形/贝塞尔 ──
    q = px(rgba, w, 70, 427);
    report("d2d.poly.convex", sum3(q) > 400, "凸三角形内部有色");
    q = px(rgba, w, 35, 455);
    report("d2d.poly.convexOut", sum3(q) < 60, "三角形外背景");
    q = px(rgba, w, 150, 445);
    report("d2d.poly.concave", sum3(q) > 400, "凹 L 形左腿内部有色（耳切）");
    q = px(rgba, w, 200, 450);
    report("d2d.poly.notch", sum3(q) < 60, "凹缺口处背景（耳切正确性）");
    q = px(rgba, w, 300, 422);
    report("d2d.bezier.on", sum3(q) > 400, "三次贝塞尔 t=0.5 点有色");
    q = px(rgba, w, 300, 450);
    report("d2d.bezier.off", sum3(q) < 60, "曲线下方背景");

    // ── 行8 y480..545：圆角矩形/二次贝塞尔 ──
    q = px(rgba, w, 80, 505);
    report("d2d.roundrect.center", sum3(q) > 400, "圆角矩形中心有色");
    q = px(rgba, w, 32, 482);
    report("d2d.roundrect.cornerCut", sum3(q) < 60, "尖角位置被切掉");
    q = px(rgba, w, 80, 481);
    report("d2d.roundrect.edge", sum3(q) > 400, "顶边中点有色");
    q = px(rgba, w, 200, 505);
    report("d2d.bezierQuad.on", sum3(q) > 400, "二次贝塞尔 t=0.5 点有色");
    q = px(rgba, w, 200, 530);
    report("d2d.bezierQuad.off", sum3(q) < 60, "曲线下方背景");

    // ── P2 传值变换（行9 y570..630）──
    q = px(rgba, w, 100, 595);
    report("d2d.xf.translateOn", sum3(q) > 400, "T(60,0) 后位置有色");
    q = px(rgba, w, 40, 595);
    report("d2d.xf.translateOff", sum3(q) < 60, "原位置背景");
    q = px(rgba, w, 180, 595);
    const unsigned char *q2 = px(rgba, w, 240, 595);
    report("d2d.xf.identityParity", sum3(q) > 400 && std::abs((int)q[0]-q2[0])<6 && std::abs((int)q[1]-q2[1])<6 && std::abs((int)q[2]-q2[2])<6, "旧 API 与 xf=单位阵 同色");
    q = px(rgba, w, 320, 600);
    report("d2d.xf.rotateCenter", sum3(q) > 400, "绕心 45° 中心有色");
    q = px(rgba, w, 302, 582);
    report("d2d.xf.rotateCornerOut", sum3(q) < 60, "原角点位置背景");

    // ── 行10 y640..710：缩放/复合顺序/椭圆/贝塞尔变换 ──
    q = px(rgba, w, 90, 665);
    report("d2d.xf.scaleOn", sum3(q) > 400, "S(2,1) 加宽区有色");
    q = px(rgba, w, 30, 665);
    report("d2d.xf.scaleOff", sum3(q) < 60, "缩放后原区背景");
    q = px(rgba, w, 330, 660);
    report("d2d.xf.composeST", sum3(q) > 400, "先缩放后平移 x∈[310,350]");
    q = px(rgba, w, 360, 690);
    report("d2d.xf.composeTS", sum3(q) > 400, "先平移后缩放 x∈[340,380]（顺序不可交换）");
    q = px(rgba, w, 485, 600);
    report("d2d.xf.ellipseX", sum3(q) > 400, "绕心 S(2,1) 圆→椭圆 x 半径 40");
    q = px(rgba, w, 450, 625);
    report("d2d.xf.ellipseY", sum3(q) < 60, "y 半径仍 20（25 处背景）");
    q = px(rgba, w, 560, 652);
    report("d2d.xf.bezier", sum3(q) > 400, "贝塞尔 T(0,-10) 后 t=0.5 点有色");

    // ── P3 渐变/平铺（行11 y730..795）──
    q = px(rgba, w, 60, 760);
    report("d2d.radial.center", q[0] > 228 && q[2] < 140, "径向中心=内色红");
    q = px(rgba, w, 83, 760);
    report("d2d.radial.edge", q[2] > 200 && q[0] < 165, "径向外缘≈外色蓝");
    q = px(rgba, w, 72, 760);
    char rbuf2[96];
    std::snprintf(rbuf2, sizeof(rbuf2), "中径(72,760)=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.radial.mid", q[0] > 150 && q[0] < 228 && q[2] > 150 && q[2] < 228 && q[1] > 95 && q[1] < 145, rbuf2);
    q = px(rgba, w, 145, 755);
    report("d2d.linear.hLeft", q[0] > 200 && q[1] < 145, "水平渐变左=红");
    q = px(rgba, w, 190, 755);
    report("d2d.linear.hMid", q[1] > 200 && q[0] < 145 && q[2] < 145, "色标 0.5 处=绿");
    q = px(rgba, w, 235, 755);
    report("d2d.linear.hRight", q[2] > 200 && q[0] < 145, "水平渐变右=蓝");
    q = px(rgba, w, 280, 738);
    report("d2d.linear.vTop", sum3(q) > 600, "垂直渐变顶=白");
    q = px(rgba, w, 280, 794);
    report("d2d.linear.vBottom", sum3(q) < 150, "垂直渐变底≈黑（t=0.983，sRGB 抬升后仍暗）");
    {
        const unsigned char *ta = px(rgba, w, 333, 738);
        const unsigned char *tb = px(rgba, w, 341, 738);
        const unsigned char *tc = px(rgba, w, 349, 738);
        char tbuf[128];
        std::snprintf(tbuf, sizeof(tbuf), "格A=%d 格B=%d 周期点=%d", sum3(ta), sum3(tb), sum3(tc));
        report("d2d.tile.cells", std::abs(sum3(ta) - sum3(tb)) > 300, tbuf);
        report("d2d.tile.period", std::abs(sum3(ta) - sum3(tc)) < 30, "16px 周期重复（接缝一致）");
    }
    // ── 行12 y800..870：内盘径向 ──
    q = px(rgba, w, 65, 830);
    report("d2d.radial.innerDisk", q[0] > 228 && q[1] > 228 && q[2] < 140, "innerR 内纯色盘黄");

    // ── P6 动画（行12 右侧）──
    // 路径动画：3 帧 × 16ms = 48ms / 100ms → t=0.48 → x≈448
    q = px(rgba, w, 448, 830);
    report("d2d.pathAnim.pos", sum3(q) > 400, "路径动画 t=0.48 位置有色");
    q = px(rgba, w, 490, 830);
    report("d2d.pathAnim.notThere", sum3(q) < 60, "终点处尚无标记");
    // 状态机：参数 1=1.0 → idle→run，run 态画红矩形
    q = px(rgba, w, 560, 840);
    report("d2d.sm2d.stateColor", q[0] > 228 && q[1] < 145, "状态机切到 run 态画红");

    // ── P4 stencil 剪裁（行13 y890..950）──
    q = px(rgba, w, 60, 920);
    report("d2d.clip.circleIn", sum3(q) > 400, "圆剪裁内有色");
    q = px(rgba, w, 25, 885);
    report("d2d.clip.circleOut", sum3(q) < 60, "圆外角背景（掩码不污染颜色）");
    q = px(rgba, w, 160, 900);
    report("d2d.clip.popRestore", sum3(q) > 400, "pop 后无剪裁泄漏");
    q = px(rgba, w, 240, 910);
    report("d2d.clip.roundIn", sum3(q) > 400, "圆角矩形内有色");
    q = px(rgba, w, 202, 882);
    report("d2d.clip.roundCorner", sum3(q) < 60, "尖角位置被裁");
    q = px(rgba, w, 360, 900);
    report("d2d.clip.polyIn", sum3(q) > 400, "三角形剪裁内有色");
    q = px(rgba, w, 325, 935);
    report("d2d.clip.polyOut", sum3(q) < 60, "三角形外被裁");
    // ── 行14 y960..1030：嵌套求交 + pop 恢复外层 ──
    q = px(rgba, w, 495, 990);
    report("d2d.clip.nestIn", sum3(q) > 400, "两圆交集内有色");
    q = px(rgba, w, 455, 990);
    report("d2d.clip.nestOutA", sum3(q) < 60, "仅 A 圆区被 B 层裁掉");
    q = px(rgba, w, 465, 1015);
    report("d2d.clip.popOuter", q[0] > 200 && q[2] > 200 && q[1] < 145, "pop 恢复 A 层后 A-only 区有色（洋红）");

    // ── P5 RT 三参 / 图层（行15 y1060..1125，行16 y1120..1180）──
    q = px(rgba, w, 36, 1076);
    report("d2d.rt.loadPreserve", q[0] > 228 && q[1] < 145, "isnew=false LOAD 保留旧内容（红）");
    q = px(rgba, w, 96, 1076);
    report("d2d.rt.clearNew", sum3(q) < 60, "isnew=true CLEAR 后透明（背景）");
    q = px(rgba, w, 192, 1091);
    char mbuf[96];
    std::snprintf(mbuf, sizeof(mbuf), "msaa 边缘=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.rt.msaaEdge", sum3(q) > 100 && sum3(q) < 430, mbuf);
    q = px(rgba, w, 292, 1091);
    report("d2d.rt.msaaHard", sum3(q) < 60 || sum3(q) > 430, "1x 同位置硬边（0 或满）");
    q = px(rgba, w, 420, 1080);
    char lbuf[96];
    std::snprintf(lbuf, sizeof(lbuf), "层混合=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.layer.mix", q[0] > 155 && q[0] < 230 && q[1] > 155 && q[1] < 230 && q[2] < 150, lbuf);
    q = px(rgba, w, 520, 1080);
    report("d2d.layer.order", q[0] > 228 && q[1] < 145, "层序交换后不透明红在上");
    q = px(rgba, w, 580, 1140);
    report("d2d.layer.invisible", q[0] > 228 && q[1] < 145, "隐藏层不参与合成");
    q = px(rgba, w, 450, 1150);
    report("d2d.layer.noPollute", sum3(q) < 60, "离屏层内容不泄漏到主帧");

    // ── P7 固定功能混合 + TextDraw（行17 y1220..1270）──
    q = px(rgba, w, 40, 1240);
    char sbuf[96];
    std::snprintf(sbuf, sizeof(sbuf), "screen=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.screen", q[0] > 200 && q[0] < 245, sbuf); // 0.5 screen 0.5=0.75→sRGB≈224
    q = px(rgba, w, 100, 1240);
    std::snprintf(sbuf, sizeof(sbuf), "darken=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.blend.darken", q[0] > 140 && q[0] < 195, sbuf); // min(0.753,0.376)=0.376→sRGB≈165
    {
        long lit = 0;
        for (int y = 1220; y < 1252 && y < h; ++y)
            for (int x = 160; x < 240 && x < w; ++x)
                if (sum3(px(rgba, w, x, y)) > 200) ++lit;
        std::snprintf(sbuf, sizeof(sbuf), "TextDraw 亮像素=%ld", lit);
        report("d2d.textDraw", lit > 20, sbuf);
    }

    // ── P7 DitherBlur（行17 右侧 x300..420）──
    q = px(rgba, w, 316, 1236);
    char bbuf[96];
    std::snprintf(bbuf, sizeof(bbuf), "模糊边缘=(%d,%d,%d)", q[0], q[1], q[2]);
    report("d2d.ditherBlur.blur", sum3(q) > 150 && sum3(q) < 620, bbuf); // 锐边应 0 或满，模糊中间值
    {
        int mn = 999, mx = -1;
        for (int y = 1224; y < 1252; y += 3)
            for (int x = 364; x < 392; x += 3) {
                int v = px(rgba, w, x, y)[0];
                if (v < mn) mn = v; if (v > mx) mx = v;
            }
        std::snprintf(bbuf, sizeof(bbuf), "抖动 spread=%d (min%d max%d)", mx - mn, mn, mx);
        report("d2d.ditherBlur.dither", mx - mn > 30, bbuf); // Bayer 抖动产生方差
    }

    // ── P7 可分离混合（行18 y1290..1330，base 0x40 / overlay 0xC0，线性 0.251/0.753）──
    // W3C 解析期望（sRGB 编码后）：soft≈166 hard≈207 dodge≈255 screen≈232 burn≈16 excl≈206
    {
        int sx[6] = {40, 100, 160, 220, 280, 340};
        int exp[6] = {166, 207, 255, 232, 16, 206};
        const char *nm[6] = {"soft", "hard", "dodge", "screen", "burn", "excl"};
        char nbuf[64];
        for (int i = 0; i < 6; ++i) {
            q = px(rgba, w, sx[i], 1310);
            std::snprintf(nbuf, sizeof(nbuf), "d2d.sep.%s", nm[i]);
            char vbuf[80];
            std::snprintf(vbuf, sizeof(vbuf), "%s=(%d,%d,%d) exp≈%d", nm[i], q[0], q[1], q[2], exp[i]);
            report(nbuf, std::abs((int)q[0] - exp[i]) < 30, vbuf);
        }
    }

    // C12 全帧 sha256 基线站点（additive：不改上方任何既有断言）
    goldenFrameCheck(rgba, w, h, size);

    GN_GrabFrameFree(rgba);
}

} // namespace

extern "C" {

GN_CALL void AppInit() {}
GN_CALL void AppUnInit() {}
GN_CALL void AppRun(uint nTime) { (void)nTime; }
GN_CALL void AppDisplay3D(uint nTime) { (void)nTime; }

GN_CALL void AppDisplay2D(uint nTime) {
    (void)nTime;
    if (!GNg::ViewCur) return;

    // 字体先行（历史兼容，与 uiCheck 同口径）：初始化字体图集与 2D 默认纹理。
    GN::RunRec.aFont.OutText("warmup", 0, 480, 20, 120, 20, 0xFFFFFFFFu);

    if (!gTexReady) {
        unsigned char data[8 * 8 * 4];
        for (int i = 0; i < 8 * 8; ++i) {
            data[i * 4 + 0] = 0xE0; data[i * 4 + 1] = 0x20;
            data[i * 4 + 2] = 0x20; data[i * 4 + 3] = 0xFF;
        }
        gTex.CreateEmptyToData(8, 8, 1, GNg::CR_RGBA, 1, false, false);
        gTex.DataFill(data, GNg::CR_RGBA, 8, 8, 0, 0, nullptr, false);
        gTexReady = true;
    }

    // 行1：纯色 / 纹理 / 四角渐变
    GNg::ImageDraw(0, 20, 20, 60, 40, 0xFFE03030u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(&gTex, 100, 20, 40, 40, 0xFFFFFFFFu, 0, 1, 0, 0, 0, 0);
    GNg::ImageDraw4P(0, 160, 20, 80, 40, 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFFFFu, 1);

    // 行2：粗线段 / 边框 / 旋转
    GNg::Draw2DLine(0, 20, 100, 120, 100, 8, 0.5f, 0xFFFFFFFFu);
    GNg::LineFrame2dDraw(150, 80, 80, 40, 4, 0xFF30E030u, 1);
    GNg::ImageDrawRot(0, 260, 80, 40, 40, 45.0f, 0.5f, 0.5f, 0xFFE0E030u, 0);

    // 行3：嵌套剪裁（外 ∩ 内）+ 撤剪裁后无泄漏
    GNg::ViewCur->ScissorRectSetup(20, 140, 100, 50);
    GNg::ViewCur->ScissorRectSetup(60, 160, 100, 50, true);
    GNg::ImageDraw(0, 20, 140, 160, 80, 0xFFE020E0u, 0, 0, 0, 0, 0, 0);
    GNg::ViewCur->ScissorRectRemove();
    GNg::ViewCur->ScissorRectRemove();
    GNg::ImageDraw(0, 200, 140, 40, 40, 0xFF30E0E0u, 0, 0, 0, 0, 0, 0);

    // 行4：混合模式六格（底 + 叠加，同 rect）
    GNg::ImageDraw(0, 20, 210, 40, 40, 0xFF404040u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 20, 210, 40, 40, 0xFFE03030u, 0, 0, 0, 0, 0, 0); // NULL
    GNg::ImageDraw(0, 80, 210, 40, 40, 0xFF202020u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 80, 210, 40, 40, 0x80FFFFFFu, 0, 1, 0, 0, 0, 0); // NORMAL α=0.5
    GNg::ImageDraw(0, 140, 210, 40, 40, 0xFF404040u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 140, 210, 40, 40, 0xFF404040u, 0, 2, 0, 0, 0, 0); // BRIGHT 加法
    GNg::ImageDraw(0, 200, 210, 40, 40, 0xFF808080u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 200, 210, 40, 40, 0xFF808080u, 0, 11, 0, 0, 0, 0); // MODULATE 正片叠底
    GNg::ImageDraw(0, 260, 210, 40, 40, 0xFFC0C0C0u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 260, 210, 40, 40, 0x80000000u, 0, 5, 0, 0, 0, 0); // BLACK_MASK dst×(1-srcA)
    GNg::ImageDraw(0, 320, 210, 40, 40, 0xFF606060u, 0, 0, 0, 0, 0, 0);
    GNg::ImageDraw(0, 320, 210, 40, 40, 0xFFE03030u, 0, 14, 0, 0, 0, 0); // DST_ALPHA_MASK src×dstA

    // 行5：文本
    GN::RunRec.aFont.OutText("2D golden", 0, 20, 280, 120, 30, 0xFFFFFFFFu);

    // 行6：点 / 圆 / 弧 / 环（P1 图元）
    GNg::Draw2DPoint(30, 360, 8, 0xFFE06030u);
    GNg::Draw2DCircle(90, 370, 25, 0xFF30E060u);
    GNg::Draw2DArc(170, 370, 25, 0, 180, 8, 0xFF6030E0u);
    GNg::Draw2DRing(250, 370, 12, 22, 0xFFE0E030u);

    // 行7：凸/凹多边形 + 三次贝塞尔
    GNg::sVEC2 tri3[3] = {GNg::sVEC2(30, 410), GNg::sVEC2(110, 410), GNg::sVEC2(70, 460)};
    GNg::Draw2DPolygon(tri3, 3, 0xFF30E0E0u);
    GNg::sVEC2 concave[6] = {GNg::sVEC2(140, 410), GNg::sVEC2(220, 410), GNg::sVEC2(220, 430),
                             GNg::sVEC2(160, 430), GNg::sVEC2(160, 460), GNg::sVEC2(140, 460)};
    GNg::Draw2DPolygon(concave, 6, 0xFFE030E0u);
    GNg::Draw2DBezier(GNg::sVEC2(260, 460), GNg::sVEC2(280, 410), GNg::sVEC2(320, 410),
                      GNg::sVEC2(340, 460), 6, 0xFF60E030u);

    // 行8：圆角矩形 + 二次贝塞尔
    GNg::Draw2DRoundRect(30, 480, 100, 50, 12, 0xFFE08030u);
    GNg::Draw2DBezierQuad(GNg::sVEC2(160, 530), GNg::sVEC2(200, 480), GNg::sVEC2(240, 530),
                          6, 0xFF3080E0u);

    // 行9：P2 传值变换（sMAT33 行向量口径；MultM33T(A,B)=先A后B）
    {
        GNg::sMAT33 mv; GNg::M33GetMove(&mv, 60.0f, 0.0f);
        GNg::ImageDraw(0, 20, 580, 40, 30, 0xFFE03030u, 0, 1, 0, 0, 0, 0, &mv);
        GNg::ImageDraw(0, 160, 580, 40, 30, 0xFF30E030u, 0, 1); // 旧 API
        GNg::sMAT33 id(true);
        GNg::ImageDraw(0, 220, 580, 40, 30, 0xFF30E030u, 0, 1, 0, 0, 0, 0, &id); // xf=单位阵
        // 绕 (320,600) 转 45°：M = T(-c)·R·T(c)
        GNg::sMAT33 tn, tp, rot, m;
        GNg::M33GetMove(&tn, -320.0f, -600.0f);
        GNg::M33GetMove(&tp, 320.0f, 600.0f);
        GNg::M33GetRot(&rot, 45.0f);
        m = tn; GNg::MultM33T(&m, &rot); GNg::MultM33T(&m, &tp);
        GNg::ImageDraw(0, 300, 580, 40, 40, 0xFFE0E030u, 0, 1, 0, 0, 0, 0, &m);
    }
    // 行10：缩放 / 复合顺序 / 椭圆 / 贝塞尔变换
    {
        GNg::sMAT33 sc; GNg::M33GetScale(&sc, 2.0f, 1.0f);
        GNg::ImageDraw(0, 20, 650, 30, 30, 0xFF30E0E0u, 0, 1, 0, 0, 0, 0, &sc);
        GNg::sMAT33 mv; GNg::M33GetMove(&mv, 30.0f, 0.0f);
        GNg::sMAT33 st = sc; GNg::MultM33T(&st, &mv); // 先缩放后平移
        GNg::ImageDraw(0, 140, 650, 20, 20, 0xFFE030E0u, 0, 1, 0, 0, 0, 0, &st);
        GNg::sMAT33 ts = mv; GNg::MultM33T(&ts, &sc); // 先平移后缩放
        GNg::ImageDraw(0, 140, 680, 20, 20, 0xFFE08030u, 0, 1, 0, 0, 0, 0, &ts);
        // 绕 (450,600) S(2,1)：圆 → 椭圆
        GNg::sMAT33 tn, tp, m;
        GNg::M33GetMove(&tn, -450.0f, -600.0f);
        GNg::M33GetMove(&tp, 450.0f, 600.0f);
        m = tn; GNg::MultM33T(&m, &sc); GNg::MultM33T(&m, &tp);
        GNg::Draw2DCircle(450, 600, 20, 0xFF60E030u, 1, 0, &m);
        GNg::sMAT33 bm; GNg::M33GetMove(&bm, 0.0f, -10.0f);
        GNg::Draw2DBezier(GNg::sVEC2(520, 700), GNg::sVEC2(540, 650), GNg::sVEC2(580, 650),
                          GNg::sVEC2(600, 700), 6, 0xFF3080E0u, 1, &bm);
    }

    // 行11：P3 径向/线性渐变 + 图案平铺
    GNg::Draw2DRadialGradient(60, 760, 0, 25, 0xFFE03030u, 0xFF3030E0u);
    {
        GNg::sGRAD_STOP h3[3] = {{0.0f, 0xFFE03030u}, {0.5f, 0xFF30E030u}, {1.0f, 0xFF3030E0u}};
        GNg::Draw2DLinearGradient(140, 735, 100, 40, h3, 3, false);
        GNg::sGRAD_STOP v2[2] = {{0.0f, 0xFFFFFFFFu}, {1.0f, 0xFF000000u}};
        GNg::Draw2DLinearGradient(260, 735, 40, 60, v2, 2, true);
    }
    if (!gCheckerReady) {
        // 8×8 棋盘（4px 格）：TL/BR 白、TR/BL 黑；REPEAT wrap 供平铺
        unsigned char cd[8 * 8 * 4];
        for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
            bool white = ((x < 4) == (y < 4));
            unsigned char v = white ? 0xE0 : 0x20;
            int i = (y * 8 + x) * 4;
            cd[i] = v; cd[i + 1] = v; cd[i + 2] = v; cd[i + 3] = 0xFF;
        }
        // ImageLoadFromMem 要 PNG 编码；裸 RGBA 走 CreateEmptyToData+DataFill，
        // wrap 字段在创建前设 REPEAT（sampler 创建时读取）
        gChecker.vkWrapU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        gChecker.vkWrapV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        gChecker.CreateEmptyToData(8, 8, 1, GNg::CR_RGBA, 1, false, false);
        gChecker.DataFill(cd, GNg::CR_RGBA, 8, 8, 0, 0, nullptr, false);
        gCheckerReady = true;
    }
    GNg::Draw2DTile(&gChecker, 330, 735, 80, 40, 5.0f, 2.5f); // 16px 周期

    // 行12：内盘径向（innerR=10 内纯黄，10..25 黄→紫）
    GNg::Draw2DRadialGradient(60, 830, 10, 25, 0xFFE0E030u, 0xFF8030E0u);

    // P6：路径动画标记（直线样条 (400,830)→(500,830)，100ms，每帧 16ms）
    if (!gPathReady) {
        GNg::sVEC2 pp[2] = {GNg::sVEC2(400, 830), GNg::sVEC2(500, 830)};
        gPathAnim.Init(pp, 2, 100.0f);
        gPathReady = true;
    }
    gPathAnim.UpdateRun(16);
    {
        GNg::sVEC2 pos;
        if (gPathAnim.PosGet(pos)) GNg::Draw2DCircle(pos.x, pos.y, 6, 0xFF30E0E0u);
    }
    // P6：状态机驱动绘制决策（idle 绿 / run 红；第 2 帧起参数置 1 触发切换）
    if (!gSmReady) {
        gSmIdle.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        gSmRun.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        gSmIdleId = gSm.AddState("idle", &gSmIdle, true);
        gSmRunId = gSm.AddState("run", &gSmRun, true);
        gSm.AddTransition(gSmIdleId, gSmRunId, 1, GN3d::eANIM_CMP_GT, 0.5f);
        gSm.SetInitial(gSmIdleId);
        gSm.Start();
        gSmReady = true;
    }
    gSmParams.Set(1, 1.0f);
    gSm.Update(16, gSmParams);
    {
        unsigned int c = (gSm.CurrentState() == gSmRunId) ? 0xFFE03030u : 0xFF30E030u;
        GNg::ImageDraw(0, 540, 820, 40, 40, c, 0, 1);
    }

    // 行13：P4 stencil 剪裁（每段 push→画→pop，验证恢复）
    GNg::ClipPath2DPushCircle(60, 920, 25);
    GNg::ImageDraw(0, 20, 880, 80, 80, 0xFF30E060u, 0, 1);
    GNg::ClipPath2DPop();
    GNg::ImageDraw(0, 140, 880, 40, 40, 0xFFE03030u, 0, 1); // pop 后应可见
    GNg::ClipPath2DPushRoundRect(200, 880, 80, 60, 15);
    GNg::ImageDraw(0, 195, 875, 90, 70, 0xFFE08030u, 0, 1);
    GNg::ClipPath2DPop();
    {
        GNg::sVEC2 tri[3] = {GNg::sVEC2(320, 880), GNg::sVEC2(400, 880), GNg::sVEC2(360, 940)};
        GNg::ClipPath2DPush(tri, 3);
        GNg::ImageDraw(0, 315, 875, 90, 70, 0xFF30E0E0u, 0, 1);
        GNg::ClipPath2DPop();
    }
    // 行14：嵌套求交（A∩B）→ pop 恢复 A → 重画验证
    GNg::ClipPath2DPushCircle(480, 990, 30);
    GNg::ClipPath2DPushCircle(510, 990, 30);
    GNg::ImageDraw(0, 440, 950, 120, 80, 0xFFE0E030u, 0, 1);
    GNg::ClipPath2DPop(); // 剩 A 层
    GNg::ImageDraw(0, 440, 1000, 60, 30, 0xFFE030E0u, 0, 1); // A-only 区 (465,1015) 应可见
    GNg::ClipPath2DPop();

    // 行15：P5 BeginRender 三参（isnew LOAD/CLEAR + msaa resolve）
    {
        static GNg::sIMAGE rtA, rtM4, rtM1;
        if (!rtA.vkImage) rtA.CreateEmptyToData(32, 32, 1, GNg::CR_RGBA, 1, false, false);
        rtA.BeginRender(0, false, true);
        GNg::ImageDraw(0, 0, 0, 32, 32, 0xFFE03030u, 0, 1);
        rtA.EndRender();
        rtA.BeginRender(0, false, false); // LOAD：应保留红
        rtA.EndRender();
        GNg::ImageDraw(&rtA, 20, 1060, 32, 32, 0xFFFFFFFFu, 0, 1);
        rtA.BeginRender(0, false, true); // CLEAR：透明
        rtA.EndRender();
        GNg::ImageDraw(&rtA, 80, 1060, 32, 32, 0xFFFFFFFFu, 0, 1);
        // msaa：三角形 (0,0),(64,0),(0,64)，边缘 x+y=64 恰过像素中心 (32.5,31.5)
        if (!rtM4.vkImage) rtM4.CreateEmptyToData(64, 64, 1, GNg::CR_RGBA, 1, false, false);
        if (!rtM1.vkImage) rtM1.CreateEmptyToData(64, 64, 1, GNg::CR_RGBA, 1, false, false);
        float vt[8] = {0, 0, 64, 0, 0, 64, 0, 64};
        rtM4.BeginRender(4, false, true);
        GNg::ImageDraw4P(0, vt, 0xFF30E030u, 0, 1, 0, 0, 1, 1);
        rtM4.EndRender();
        GNg::ImageDraw(&rtM4, 160, 1060, 64, 64, 0xFFFFFFFFu, 0, 1);
        rtM1.BeginRender(1, false, true);
        GNg::ImageDraw4P(0, vt, 0xFF30E030u, 0, 1, 0, 0, 1, 1);
        rtM1.EndRender();
        GNg::ImageDraw(&rtM1, 260, 1060, 64, 64, 0xFFFFFFFFu, 0, 1);
    }
    // 行15/16：图层合成（mix → 层序交换 → 隐藏层）
    {
        static GNg::cLAYER2D lay1, lay2;
        static GNg::cLAYER2D_STACK stack;
        static bool layReady = false;
        if (!layReady) {
            lay1.Begin(40, 40); GNg::ImageDraw(0, 0, 0, 40, 40, 0xFFE03030u, 0, 1); lay1.End();
            lay2.Begin(40, 40); GNg::ImageDraw(0, 0, 0, 40, 40, 0xFF30E030u, 0, 1); lay2.End();
            lay2.aOpacity = 0.5f;
            stack.Add(&lay1); stack.Add(&lay2);
            layReady = true;
        }
        // 每帧归一化层序与可见性（静态对象跨帧残留会污染下一帧）
        if (stack.At(0) != &lay1) stack.MoveOrder(0, 1);
        lay2.aVisible = true;
        lay1.aX = 400; lay1.aY = 1060; lay2.aX = 400; lay2.aY = 1060;
        stack.DrawComposite(); // mix：[红,绿0.5] → 混合
        stack.MoveOrder(1, 0); // → [绿0.5,红]
        lay1.aX = 500; lay2.aX = 500;
        stack.DrawComposite(); // 不透明红在上
        lay2.aVisible = false;
        lay1.aX = 560; lay1.aY = 1120; lay2.aX = 560; lay2.aY = 1120;
        stack.DrawComposite(); // 隐藏层不参与
    }

    // 行17：P7 screen/darken 混合 + TextDraw（默认字体回退）
    GNg::ImageDraw(0, 20, 1220, 40, 40, 0xFF808080u, 0, 1);
    GNg::ImageDraw(0, 20, 1220, 40, 40, 0xFF808080u, 0, 9);  // screen
    GNg::ImageDraw(0, 80, 1220, 40, 40, 0xFFC0C0C0u, 0, 1);
    GNg::ImageDraw(0, 80, 1220, 40, 40, 0xFF606060u, 0, 6);  // darken
    GNg::TextDraw(nullptr, "TXT", 160, 1220, 80, 30);

    // P7 DitherBlur：左白右黑边缘图，blur=4 模糊边缘；平灰 dither=1 抖动
    if (!gEdgeReady) {
        unsigned char ed[16 * 16 * 4];
        for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
            unsigned char v = (x < 8) ? 0xFF : 0x00;
            int i = (y * 16 + x) * 4;
            ed[i] = v; ed[i+1] = v; ed[i+2] = v; ed[i+3] = 0xFF;
        }
        gEdge.CreateEmptyToData(16, 16, 1, GNg::CR_RGBA, 1, false, false);
        gEdge.DataFill(ed, GNg::CR_RGBA, 16, 16, 0, 0, nullptr, false);
        gEdgeReady = true;
    }
    GNg::ImageDrawDitherBlur(&gEdge, 300, 1220, 32, 32, 0xFFFFFFFFu, 0, 1, 4, 0.0f);
    GNg::ImageDrawDitherBlur(nullptr, 360, 1220, 32, 32, 0xFF808080u, 0, 1, 0, 1.0f);

    // 行18：6 种可分离混合（反馈环）base 0x40 + overlay 0xC0
    {
        int sx[6] = {20, 80, 140, 200, 260, 320};
        unsigned short modes[6] = {3, 12, 13, 4, 7, 10}; // soft hard dodge screen burn excl
        for (int i = 0; i < 6; ++i) {
            GNg::ImageDraw(0, sx[i], 1290, 40, 40, 0xFF404040u, 0, 1);
            GNg::ImageDraw(0, sx[i], 1290, 40, 40, 0xFFC0C0C0u, 0, modes[i]);
        }
    }

    // ── canvas-c0-c7 C0 画布骨架站点（additive）：只在帧0/帧1 运行；帧2=golden 基线帧逐字节不变 ──
    if (gCanvasFrame == 0) canvasGuardSites();
    else if (gCanvasFrame == 1) canvasPixelSites();
    ++gCanvasFrame;

    // ── canvas-c0-c7 C1 站点调度（additive，c0 上行零改动）：gCanvasFrame 已自增，
    //    ==1 即刚完成帧0 调度（行为站点），==4 即帧3（C1 独立像素帧，与 c0 帧1 无关）──
    if (gCanvasFrame == 1) canvasStateSites();
    if (gCanvasFrame == 4) canvasStatePixelSites();

    // ── canvas-c0-c7 C2 站点调度（additive，c0/c1 上行零改动）：==1 帧0 行为站点，
    //    ==5 帧4 填充像素帧，==6 帧5 描边像素帧（gCanvasFrame 已自增）──
    if (gCanvasFrame == 1) canvasPathSites();
    if (gCanvasFrame == 5) canvasPathFillPixelSites();
    if (gCanvasFrame == 6) canvasStrokePixelSites();
} // AppDisplay2D

} // extern "C"

int main(int argc, char **argv) {
    if (argc > 1) gWidth = std::atoi(argv[1]);
    if (argc > 2) gHeight = std::atoi(argv[2]);
    GN_InitLoadCallBackFunc(AppInit, AppUnInit);
    GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
    const bool ok = GN_StartRunHeadless((short)gWidth, (short)gHeight, 6, onFrame); // C2 新独立像素帧4/5（帧0..3 路径不变；帧数行为唯一既有行改动）
    if (!ok) report("d2d.init", false, "GN_StartRunHeadless 初始化失败");
    std::printf("---- DRAW2D CHECK SUMMARY: pass=%d fail=%d ----\n", gPass, gFailures);
    return gFailures == 0 ? 0 : 1;
}
