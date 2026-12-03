#ifndef _GN_ANIM_STATE_MACHINE_2D_H_
#define _GN_ANIM_STATE_MACHINE_2D_H_
// GN_AnimStateMachine2D.h — 2D 动画状态机（2D_LIBRARY_PLAN P6）。
//
// 参照 3D cANIM_STATE_MACHINE 的状态/转换/参数表/事件语义，驱动 cFRAME_RC/cFRAME
// 图筐动画（idle/run/jump 式 2D 角色动画）。参数表/比较枚举复用 GN3d（通用，不重复造）。
// 边界（如实登记）：
//   * 2D 帧动画切换是**即时**的，无 crossFade（cFRAME 无混合播放器）；
//   * 状态机 Start 后记住当前图筐并在 Update 里驱动 PlayFrame——手工播放与状态驱动
//     不可各跑一份时间轴（与 3D 版同教训）；
//   * 一次 Update 最多级联 4 次转换（防瞬时环）；dt<=0/NaN 按 0（转换照常评估）；
//   * 事件按归一化时间跨越触发（loop 回绕处理）；触发器每帧末清空；
//   * 图筐指针非拥有（生命周期归调用方）；本层不碰渲染全局、可纯 CPU 单测
//     （PlayFrame 内的 ImageDraw 有 initialized 守卫，无设备时 no-op）。
#include "containers/baseTypes.h"
#include "GN_Frame.h"             // cFRAME_RC
#include "GN_3Danim.h"            // GN3d::sANIM_PARAMS / eANIM_PARAM（通用参数表）
#include "GN_AnimStateMachine.h"  // GN3d::eANIM_COMPARE（通用比较枚举）

#include <cstdint>
#include <vector>

namespace GNg {

const uint32_t ANIM2D_MAX_CHAIN = 4;
const uint32_t ANIM2D_MAX_FIRED_EVENTS = 16;

class GN_API cANIM_STATE_MACHINE2D {
  public:
    cANIM_STATE_MACHINE2D();
    ~cANIM_STATE_MACHINE2D();
    void Clear();

    //添加状态(名字, 图筐动画, 是否循环)返回状态编号（失败 0xffff）
    uint16_t AddState(const char *name, cFRAME_RC *frame, bool loop = true);
    //添加转换(源状态, 目标状态, 参数, 比较, 阈值, 退出时间门槛 0..1, 优先级)
    bool AddTransition(uint16_t from, uint16_t target, GN3d::eANIM_PARAM param,
                       GN3d::eANIM_COMPARE compare, float threshold,
                       float exitTime = 0.0f, uint32_t priority = 0);
    //添加触发器转换(源状态, 目标状态, 触发器参数, 退出时间门槛, 优先级)
    bool AddTransitionOnTrigger(uint16_t from, uint16_t target, GN3d::eANIM_PARAM trigger,
                                float exitTime = 0.0f, uint32_t priority = 0);
    //添加事件(状态, 归一化时间 0..1（<=0 进入时触发一次）, 事件编号)
    bool AddEvent(uint16_t state, float normalizedTime, uint16_t eventId);
    bool SetInitial(uint16_t state);
    bool Start();
    void Stop();
    //更新(帧间隔毫秒, 参数表)返回是否仍在运行；触发器在本帧末清空
    bool Update(float dtMs, GN3d::sANIM_PARAMS &params);

    uint16_t CurrentState() const;
    cFRAME_RC *CurrentFrame() const;
    bool StateChanged() const; //本帧是否切换过
    bool Finished() const;     //非 loop 状态已播到末尾
    float NormalizedTime() const;
    bool ConsumeEvent(uint16_t eventId); //取走一个已触发事件（有返回 true）

  private:
    struct sSTATE2D { const char *aName; cFRAME_RC *aFrame; bool aLoop; };
    struct sTRANS2D {
        uint16_t aTarget; GN3d::eANIM_PARAM aParam; GN3d::eANIM_COMPARE aCompare;
        float aThreshold; int32_t aTrigger; float aExitTime; uint32_t aPriority;
    };
    struct sEVENT2D { float aNorm; uint16_t aId; };
    std::vector<sSTATE2D> aStates;
    std::vector<std::vector<sTRANS2D> > aTrans;
    std::vector<std::vector<sEVENT2D> > aEvents;
    uint16_t aInitial, aCurrent;
    bool aStarted, aChanged;
    float aPrevNorm;
    uint16_t aFired[ANIM2D_MAX_FIRED_EVENTS];
    uint32_t aFiredNum;
    bool validState(uint16_t s) const;
    void enterState(uint16_t s);
    void collectEvents(float prev, float curr, bool looped);
    void fireEvent(uint16_t id);
};

}; // namespace GNg
#endif // _GN_ANIM_STATE_MACHINE_2D_H_
