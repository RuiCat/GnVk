// testPath2D.cpp — 2D 库 P6 样条路径/路径动画验收（纯 CPU）。
#include <GN.h>
#include "GN_2Dpath.h"
#include "testFramework.h"
#include <cmath>

namespace {
GNg::sVEC2 pt(float x, float y) { return GNg::sVEC2(x, y); }
}

TEST_CASE(splineCatmullPassesPoints) {
    GNg::sVEC2 pts[4] = {pt(0, 0), pt(10, 5), pt(20, 0), pt(30, 5)};
    GNg::sVEC2 o;
    CHECK(GNg::SampleSpline2D(pts, 4, 0.0f, o));
    CHECK_NEAR(o.x, 0.0f, 1e-3f); CHECK_NEAR(o.y, 0.0f, 1e-3f);
    CHECK(GNg::SampleSpline2D(pts, 4, 1.0f / 3.0f, o)); // 段边界 = 控制点 p1
    CHECK_NEAR(o.x, 10.0f, 1e-3f); CHECK_NEAR(o.y, 5.0f, 1e-3f);
    CHECK(GNg::SampleSpline2D(pts, 4, 1.0f, o));
    CHECK_NEAR(o.x, 30.0f, 1e-3f); CHECK_NEAR(o.y, 5.0f, 1e-3f);
}

TEST_CASE(splineClosedContinuity) {
    GNg::sVEC2 pts[3] = {pt(0, 0), pt(10, 0), pt(5, 10)};
    GNg::sVEC2 a, b;
    CHECK(GNg::SampleSpline2D(pts, 3, 0.0f, a, true));
    CHECK(GNg::SampleSpline2D(pts, 3, 1.0f, b, true));
    CHECK_NEAR(a.x, b.x, 1e-3f); CHECK_NEAR(a.y, b.y, 1e-3f); // 闭合首尾相接
}

TEST_CASE(splineBezierMidpoint) {
    GNg::sVEC2 pts[4] = {pt(0, 0), pt(0, 10), pt(10, 10), pt(10, 0)};
    GNg::sVEC2 o;
    CHECK(GNg::SampleSpline2D(pts, 4, 0.5f, o, false, GNg::eSPLINE2D_BEZIER));
    CHECK_NEAR(o.x, 5.0f, 1e-3f); CHECK_NEAR(o.y, 7.5f, 1e-3f); // (p0+3p1+3p2+p3)/8
    CHECK(!GNg::SampleSpline2D(pts, 5, 0.5f, o, false, GNg::eSPLINE2D_BEZIER)); // 5 点非法
    CHECK(!GNg::SampleSpline2D(nullptr, 4, 0.5f, o));
}

TEST_CASE(pathAnimProgressAndDone) {
    GNg::sVEC2 pts[2] = {pt(0, 0), pt(100, 0)};
    GNg::cPATH_ANIM2D anim;
    CHECK(anim.Init(pts, 2, 100.0f));
    GNg::sVEC2 o;
    anim.UpdateRun(50);
    CHECK(anim.PosGet(o));
    CHECK_NEAR(o.x, 50.0f, 1e-3f);
    CHECK(!anim.Done());
    anim.UpdateRun(60); // 超时长钳制
    CHECK(anim.Done());
    CHECK(anim.PosGet(o));
    CHECK_NEAR(o.x, 100.0f, 1e-3f);
    anim.Restart();
    CHECK(!anim.Done());
    CHECK_NEAR(anim.Progress(), 0.0f, 1e-5f);
}

TEST_CASE(pathAnimLoopAndEase) {
    GNg::sVEC2 pts[2] = {pt(0, 0), pt(100, 0)};
    GNg::cPATH_ANIM2D anim;
    CHECK(anim.Init(pts, 2, 100.0f, false, GNg::eEASE_QUAD_IN, GNg::eSPLINE2D_CATMULL_ROM, true));
    anim.UpdateRun(150); // 循环回绕到 50
    GNg::sVEC2 o;
    CHECK(anim.PosGet(o));
    CHECK_NEAR(o.x, 25.0f, 1e-3f); // quad_in(0.5)=0.25
    CHECK(!anim.Done()); // 循环永不 Done
    anim.UpdateRun(-5); // 负 dt 不推进
    CHECK_NEAR(anim.Progress(), 0.5f, 1e-5f);
}
