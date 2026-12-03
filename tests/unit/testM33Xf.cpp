// testM33Xf.cpp — 2D 库 P2 传值变换的矩阵代数验收（纯 CPU）。
// 口径：sMAT33 行向量（p' = p·M，平移在第三行 m31/m32）；M33GetRot 角度=度；
// MultM33T(&A,&B) = A·B = 先 A 后 B。像素级验收在 draw2dCheck 的 d2d.xf.* 站点。
#include <GN.h>
#include "testFramework.h"

#include <cmath>

namespace {
GNg::sVEC2 xform(const GNg::sMAT33 &m, float x, float y) {
    GNg::sVEC2 q;
    q.x = x * m.m11 + y * m.m21 + m.m31;
    q.y = x * m.m12 + y * m.m22 + m.m32;
    return q;
}
} // namespace

TEST_CASE(m33XfIdentity) {
    GNg::sMAT33 m(true);
    GNg::sVEC2 p = xform(m, 12.5f, -7.25f);
    CHECK_NEAR(p.x, 12.5f, 1e-5f);
    CHECK_NEAR(p.y, -7.25f, 1e-5f);
}

TEST_CASE(m33XfRot90) {
    GNg::sMAT33 m;
    GNg::M33GetRot(&m, 90.0f);
    GNg::sVEC2 p = xform(m, 1.0f, 0.0f);
    CHECK_NEAR(p.x, 0.0f, 1e-4f);
    CHECK_NEAR(p.y, 1.0f, 1e-4f);
}

TEST_CASE(m33XfMultOrder) {
    // 先缩放后平移：(10,0)·S(2,1)·T(30,0) = (50,0)
    GNg::sMAT33 s, t, m;
    GNg::M33GetScale(&s, 2.0f, 1.0f);
    GNg::M33GetMove(&t, 30.0f, 0.0f);
    m = s;
    GNg::MultM33T(&m, &t);
    GNg::sVEC2 p = xform(m, 10.0f, 0.0f);
    CHECK_NEAR(p.x, 50.0f, 1e-3f);
    // 先平移后缩放：(10,0)·T(30,0)·S(2,1) = (80,0) —— 顺序不可交换
    m = t;
    GNg::MultM33T(&m, &s);
    p = xform(m, 10.0f, 0.0f);
    CHECK_NEAR(p.x, 80.0f, 1e-3f);
}

TEST_CASE(m33XfRotAroundCenter) {
    // 绕 (100,100) 转 90°：中心不动，(110,100) → (100,110)
    GNg::sMAT33 tn, tp, r, m;
    GNg::M33GetMove(&tn, -100.0f, -100.0f);
    GNg::M33GetMove(&tp, 100.0f, 100.0f);
    GNg::M33GetRot(&r, 90.0f);
    m = tn;
    GNg::MultM33T(&m, &r);
    GNg::MultM33T(&m, &tp);
    GNg::sVEC2 c = xform(m, 100.0f, 100.0f);
    CHECK_NEAR(c.x, 100.0f, 1e-3f);
    CHECK_NEAR(c.y, 100.0f, 1e-3f);
    GNg::sVEC2 p = xform(m, 110.0f, 100.0f);
    CHECK_NEAR(p.x, 100.0f, 1e-3f);
    CHECK_NEAR(p.y, 110.0f, 1e-3f);
}

TEST_CASE(m33XfScaleNonUniform) {
    GNg::sMAT33 m;
    GNg::M33GetScale(&m, 2.0f, 0.5f);
    GNg::sVEC2 p = xform(m, 10.0f, 10.0f);
    CHECK_NEAR(p.x, 20.0f, 1e-4f);
    CHECK_NEAR(p.y, 5.0f, 1e-4f);
}
