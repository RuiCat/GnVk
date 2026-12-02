// testLayout.cpp — DA-1130-09 排版行计数饱和回归（纯 CPU，不依赖 GPU）。
// 原 uint8 jnum 超 255 回绕到 0 致 jnums2[jnum-1] 下溢（ASan 栈破坏）。修复后 <=255 行
// 行为不变、>256 行并入末行不越界。本测试在 make asan 下跑可捕获越界回流。
#include <GN.h>
#include "testFramework.h"

#include <cstring>
#include <vector>

namespace {

// 跑一次排版，返回绘制单元数；row_num/tw/th 输出。
int runArrange(const std::vector<char> &text, unsigned char &row_num, short &tw, short &th,
               unsigned char auto_enter, int w = 200, int h = 200) {
    GNg::sDRAW_RANGE *buf = nullptr;
    int buf_count = 0;
    unsigned short row_sids[256] = {};
    row_num = 0; tw = 0; th = 0;
    GNg::sARRANGE_FMT fmt(false, 0.0f, 0.0f, 8, 16, 8, 16, auto_enter);
    int n = GNg::ComputeArrangeRangeData(&buf, buf_count, const_cast<char *>(text.data()), 0,
                                         0, 0, w, h, 0, 0, &fmt, 1, 1.0f, 1.0f,
                                         row_sids, &row_num, &tw, &th);
    delete[] buf;
    return n;
}

std::vector<char> makeText(int rows, int cols) {
    std::vector<char> t;
    for(int r = 0; r < rows; ++r) {
        for(int c = 0; c < cols; ++c) t.push_back('a' + (c % 26));
        t.push_back('\n');
    }
    t.push_back(0);
    return t;
}

} // namespace

// 小文本排版回归：2 行 × 2 字 ⇒ 4 个绘制单元、2 行（<=255 行行为不变的守卫）。
TEST_CASE(layoutSmallTextRegression) {
    std::vector<char> t = {'a', 'b', '\n', 'c', 'd', 0};
    unsigned char row_num = 0; short tw = 0, th = 0;
    int n = runArrange(t, row_num, tw, th, GNg::eENTER_NULL);
    CHECK_EQ(n, 4);
    CHECK_EQ((int)row_num, 2);
}

// 超 256 行：不越界（ASan 守卫），行计数饱和 <=255。
TEST_CASE(layoutOver256RowsNoOverflow) {
    std::vector<char> t = makeText(300, 3);
    unsigned char row_num = 0; short tw = 0, th = 0;
    int n = runArrange(t, row_num, tw, th, GNg::eENTER_LEFT_RIGHT);
    CHECK(n >= 0);
    CHECK((int)row_num <= 255);
}

// 单行超 256 字：不越界（ASan 守卫）。
TEST_CASE(layoutOver256ColsNoOverflow) {
    std::vector<char> t = makeText(1, 300);
    unsigned char row_num = 0; short tw = 0, th = 0;
    int n = runArrange(t, row_num, tw, th, GNg::eENTER_NULL);
    CHECK(n >= 0);
    CHECK((int)row_num <= 255);
}

// 恰好 255/256 行边界：不越界。
TEST_CASE(layoutRowBoundaryNoOverflow) {
    for(int rows = 254; rows <= 257; ++rows) {
        std::vector<char> t = makeText(rows, 2);
        unsigned char row_num = 0; short tw = 0, th = 0;
        int n = runArrange(t, row_num, tw, th, GNg::eENTER_LEFT_RIGHT);
        CHECK(n >= 0);
        CHECK((int)row_num <= 255);
    }
}
// F4 回归（UI_REFACTOR_PLAN §3 A2）：sARRANGE_FMT 默认构造必须与全局默认
// ArrangeFmt(false) 逐位等价。此前默认构造是空实现，十个成员全未初始化，
// 任何局部 fmt 在 Init() 之前被读取都是 UB（ASan/UBSan 下表现为随机行为）。
TEST_CASE(layoutArrangeFmtDefaultInit) {
    GNg::sARRANGE_FMT a;
    const GNg::sARRANGE_FMT &g = GNg::ArrangeFmt; // 全局默认 ArrangeFmt(false)
    CHECK(a.rect_fill == false);
    CHECK(a.rect_fill == g.rect_fill);
    CHECK(a.near_pointU == g.near_pointU);
    CHECK(a.near_pointV == g.near_pointV);
    CHECK(a.i_compartment == g.i_compartment);
    CHECK(a.j_compartment == g.j_compartment);
    CHECK(a.width == g.width);
    CHECK(a.height == g.height);
    CHECK(a.auto_enter == g.auto_enter);
    CHECK(a.erect_print == g.erect_print);
    CHECK(a.overturn_print == g.overturn_print);
    // 构造后立刻参与排版（i/j_compartment 均为 0）。DA-1202-01：这里此前会 SIGFPE
    // （615/616 处 `ww / parm->i_compartment` 整数除零，被未初始化脏值掩盖至今）。
    std::vector<char> t = makeText(3, 4);
    unsigned char row_num = 0; short tw = 0, th = 0;
    GNg::sDRAW_RANGE *buf = nullptr; int buf_count = 0; unsigned short row_sids[256] = {};
    int n = GNg::ComputeArrangeRangeData(&buf, buf_count, t.data(), 0, 0, 0, 60, 40, 0, 0, &a,
                                        0, 1.0f, 1.0f, row_sids, &row_num, &tw, &th);
    CHECK(n >= 0);
    delete[] buf;
}
