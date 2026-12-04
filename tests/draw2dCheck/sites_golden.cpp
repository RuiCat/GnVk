// tests/draw2dCheck/sites_golden.cpp — 帧2 golden 基线帧站点（98 旧站点 + 全帧 sha256；自 main.cpp 逐字移入）
//
// 职责：onFrame(2) 的断言体 + 测试本地 SHA-256（FIPS 180-4）与基线比对（goldenFrameCheck）。
// 帧2 渲染路径在 main.cpp AppDisplay2D（逐字节不变）；本文件只像素回读断言，不新增引擎导出。
#include "draw2dCheck.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <vector>

namespace {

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

// 全帧基线比对（选项3：哈希排除文本区，跨环境健壮）：首次运行写基线文件并报 PASS；
// 后续要求逐字节一致（diff=0）。文本字形渲染随 FreeType/驱动版本变化（环境敏感），
// 故哈希前掩码文本区——文本行为由语义站点（d2d.text.pixels/d2d.textDraw）守卫，
// 整帧哈希只锁确定性几何像素。掩码区=帧2 三处文本绘制位置 + padding（字形溢出余量）。
void goldenFrameCheck(const unsigned char *rgba, int w, int h, int size) {
    static const int TEXT_REGIONS[][4] = {
        {476, 16, 604, 44},    // warmup (480,20,120,20)
        {16, 276, 144, 316},   // "2D golden" (20,280,120,30)
        {156, 1216, 244, 1256} // "TXT" TextDraw (160,1220,80,30)
    };
    const size_t bytes = size > 0 ? (size_t)size : (size_t)w * (size_t)h * 4u;
    std::vector<unsigned char> masked(rgba, rgba + bytes);
    for (const auto &r : TEXT_REGIONS) {
        const int x0 = r[0] < 0 ? 0 : r[0], y0 = r[1] < 0 ? 0 : r[1];
        const int x1 = r[2] > w ? w : r[2], y1 = r[3] > h ? h : r[3];
        for (int y = y0; y < y1; ++y)
            std::memset(masked.data() + ((size_t)y * w + x0) * 4u, 0, (size_t)(x1 - x0) * 4u);
    }
    char digest[65];
    sha256Hex(masked.data(), bytes, digest);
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

} // namespace

// 帧2 golden 基线帧断言：98 旧站点 + 全帧 sha256 基线（原 onFrame(index==2) 内联体逐字移动）。
void goldenFrameSites() {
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
