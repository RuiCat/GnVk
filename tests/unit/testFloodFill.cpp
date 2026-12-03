// testFloodFill.cpp — 2D 库 P3 flood fill 验收（纯 CPU 内存操作）。
#include <GN.h>
#include "testFramework.h"

#include <cstring>
#include <vector>

namespace {
// 32bpp BGRA 写入（与 plotPixel 字节序一致）
void put(std::vector<unsigned char> &m, int w, int x, int y, unsigned int c) {
    unsigned char *p = m.data() + ((size_t)y * w + x) * 4;
    p[0] = c & 0xff; p[1] = (c >> 8) & 0xff; p[2] = (c >> 16) & 0xff; p[3] = (c >> 24) & 0xff;
}
unsigned int get(const std::vector<unsigned char> &m, int w, int x, int y) {
    const unsigned char *p = m.data() + ((size_t)y * w + x) * 4;
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned int)p[3] << 24);
}
} // namespace

TEST_CASE(floodFillBasicInterior) {
    const int W = 16, H = 16;
    std::vector<unsigned char> m(W * H * 4);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        bool border = (x == 0 || y == 0 || x == W - 1 || y == H - 1);
        put(m, W, x, y, border ? 0xFF000000u : 0xFFFFFFFFu);
    }
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 32, 8, 8, 0xFF00FF00u, 0);
    CHECK_EQ(get(m, W, 8, 8), 0xFF00FF00u);   // 内部被填
    CHECK_EQ(get(m, W, 1, 1), 0xFF00FF00u);   // 连通内部全填
    CHECK_EQ(get(m, W, 0, 8), 0xFF000000u);   // 边界不被越过
    CHECK_EQ(get(m, W, 15, 15), 0xFF000000u);
}

TEST_CASE(floodFillEdgeSeedNoCrash) {
    const int W = 8, H = 8;
    std::vector<unsigned char> m(W * H * 4, 0xFF);
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 32, 0, 0, 0xFF123456u, 0);
    CHECK_EQ(get(m, W, 7, 7), 0xFF123456u); // 全连通填满
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 32, -1, 0, 0xFF000000u, 0); // 越界种子 no-op
    GNg::Draw2DFloodFillToMem(nullptr, W, H, 32, 0, 0, 0, 0);              // 空指针 no-op
    CHECK(true);
}

TEST_CASE(floodFillTolerance) {
    const int W = 8, H = 1;
    std::vector<unsigned char> m(W * 4);
    for (int x = 0; x < W; ++x) put(m, W, x, 0, 0xFF808080u + (unsigned)x); // 微噪声
    put(m, W, 7, 0, 0xFF000000u); // 障碍
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 32, 0, 0, 0xFF00FF00u, 16);
    CHECK_EQ(get(m, W, 5, 0), 0xFF00FF00u); // 容差内被填
    CHECK_EQ(get(m, W, 7, 0), 0xFF000000u); // 容差外不填
}

TEST_CASE(floodFillSameColorNoop) {
    const int W = 4, H = 4;
    std::vector<unsigned char> m(W * H * 4);
    for (int i = 0; i < W * H; ++i) put(m, W, i % W, i / W, 0xFF204060u);
    // 新色==种子色：必须 no-op 返回（防死循环），不得挂起
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 32, 1, 1, 0xFF204060u, 0);
    CHECK_EQ(get(m, W, 2, 2), 0xFF204060u);
}

TEST_CASE(floodFill16Bit) {
    const int W = 4, H = 4;
    std::vector<unsigned char> m(W * H * 2, 0xFF); // RGB565 白
    GNg::Draw2DFloodFillToMem(m.data(), W, H, 16, 2, 2, 0xFFFF0000u, 0);
    unsigned short v = (unsigned short)(m[((size_t)2 * W + 2) * 2] | (m[((size_t)2 * W + 2) * 2 + 1] << 8));
    CHECK_EQ((int)(v >> 11), 31); // 红通道满
    CHECK_EQ((int)(v & 0x1F), 0); // 蓝通道零
}
