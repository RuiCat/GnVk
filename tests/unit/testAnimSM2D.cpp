// testAnimSM2D.cpp — 2D 库 P6 动画状态机验收（纯 CPU；PlayFrame 内 ImageDraw 有守卫）。
#include <GN.h>
#include "GN_AnimStateMachine2D.h"
#include "testFramework.h"

namespace {
struct Fixture {
    GNg::cFRAME_RC idle, run;
    GNg::cANIM_STATE_MACHINE2D sm;
    GN3d::sANIM_PARAMS params;
    uint16_t sIdle, sRun;
    Fixture() {
        idle.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        run.SetTimeControl(0, 0, 1000, GNg::eAM_LOOP);
        sIdle = sm.AddState("idle", &idle, true);
        sRun = sm.AddState("run", &run, true);
        sm.SetInitial(sIdle);
    }
};
}

TEST_CASE(sm2dParamTransition) {
    Fixture f;
    f.sm.AddTransition(f.sIdle, f.sRun, 1, GN3d::eANIM_CMP_GT, 0.5f);
    CHECK(f.sm.Start());
    f.params.Set(1, 0.0f);
    f.sm.Update(16, f.params);
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sIdle);
    f.params.Set(1, 1.0f);
    f.sm.Update(16, f.params);
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sRun);
    CHECK(f.sm.StateChanged());
    CHECK(f.sm.CurrentFrame() == &f.run);
}

TEST_CASE(sm2dTriggerConsumed) {
    Fixture f;
    f.sm.AddTransitionOnTrigger(f.sIdle, f.sRun, 2);
    f.sm.Start();
    f.params.Trigger(2);
    f.sm.Update(16, f.params);
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sRun);
    // 触发器帧末清空：再加 run→idle 的触发转换，同触发器不应再触发
    f.sm.AddTransitionOnTrigger(f.sRun, f.sIdle, 2);
    f.sm.Update(16, f.params);
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sRun);
}

TEST_CASE(sm2dExitTimeGate) {
    Fixture f;
    f.sm.AddTransition(f.sIdle, f.sRun, 1, GN3d::eANIM_CMP_GT, 0.5f, 0.5f);
    f.sm.Start();
    f.params.Set(1, 1.0f);
    f.sm.Update(100, f.params); // norm=0.1 < 0.5 门槛
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sIdle);
    for (int i = 0; i < 5; ++i) f.sm.Update(100, f.params); // norm>=0.5
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sRun);
}

TEST_CASE(sm2dEventsAndFinish) {
    Fixture f;
    f.sm.AddEvent(f.sIdle, 0.0f, 10);  // 进入事件
    f.sm.AddEvent(f.sIdle, 0.5f, 11);  // 跨越事件
    f.sm.Start();
    CHECK(f.sm.ConsumeEvent(10));
    f.sm.Update(600, f.params); // 跨越 0.5
    CHECK(f.sm.ConsumeEvent(11));
    CHECK(!f.sm.ConsumeEvent(11)); // 已取走
    // 非循环 Finished
    GNg::cFRAME_RC once;
    once.SetTimeControl(0, 0, 100, GNg::eAM_ONCE_KEEP);
    GNg::cANIM_STATE_MACHINE2D sm2;
    uint16_t s = sm2.AddState("once", &once, false);
    sm2.SetInitial(s); sm2.Start();
    sm2.Update(150, f.params);
    CHECK(sm2.Finished());
}

TEST_CASE(sm2dZeroDtStillEvaluates) {
    Fixture f;
    f.sm.AddTransitionOnTrigger(f.sIdle, f.sRun, 3);
    f.sm.Start();
    f.params.Trigger(3);
    f.sm.Update(0, f.params); // dt=0 转换照常评估
    CHECK_EQ((int)f.sm.CurrentState(), (int)f.sRun);
}
