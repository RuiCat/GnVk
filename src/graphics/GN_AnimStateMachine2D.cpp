// GN_AnimStateMachine2D.cpp — 2D 动画状态机实现（2D_LIBRARY_PLAN P6）。
#include "GN_AnimStateMachine2D.h"

#include <cmath>
#include <cstring>

namespace GNg {

cANIM_STATE_MACHINE2D::cANIM_STATE_MACHINE2D()
    : aInitial(0xffff), aCurrent(0xffff), aStarted(false), aChanged(false),
      aPrevNorm(0), aFiredNum(0) {}
cANIM_STATE_MACHINE2D::~cANIM_STATE_MACHINE2D() { Clear(); }

void cANIM_STATE_MACHINE2D::Clear() {
    aStates.clear(); aTrans.clear(); aEvents.clear();
    aInitial = aCurrent = 0xffff;
    aStarted = aChanged = false; aPrevNorm = 0; aFiredNum = 0;
}

bool cANIM_STATE_MACHINE2D::validState(uint16_t s) const { return s < aStates.size(); }

uint16_t cANIM_STATE_MACHINE2D::AddState(const char *name, cFRAME_RC *frame, bool loop) {
    if (!frame || aStates.size() >= 0xfffe) return 0xffff;
    sSTATE2D st; st.aName = name; st.aFrame = frame; st.aLoop = loop;
    aStates.push_back(st);
    aTrans.push_back(std::vector<sTRANS2D>());
    aEvents.push_back(std::vector<sEVENT2D>());
    return (uint16_t)(aStates.size() - 1);
}

bool cANIM_STATE_MACHINE2D::AddTransition(uint16_t from, uint16_t target, GN3d::eANIM_PARAM param,
                                          GN3d::eANIM_COMPARE compare, float threshold,
                                          float exitTime, uint32_t priority) {
    if (!validState(from) || !validState(target)) return false;
    sTRANS2D t; t.aTarget = target; t.aParam = param; t.aCompare = compare;
    t.aThreshold = threshold; t.aTrigger = -1;
    t.aExitTime = exitTime < 0 ? 0 : (exitTime > 1 ? 1 : exitTime);
    t.aPriority = priority;
    aTrans[from].push_back(t);
    return true;
}

bool cANIM_STATE_MACHINE2D::AddTransitionOnTrigger(uint16_t from, uint16_t target,
                                                   GN3d::eANIM_PARAM trigger,
                                                   float exitTime, uint32_t priority) {
    if (!validState(from) || !validState(target)) return false;
    sTRANS2D t; t.aTarget = target; t.aParam = trigger; t.aCompare = GN3d::eANIM_CMP_NONE;
    t.aThreshold = 0; t.aTrigger = (int32_t)trigger;
    t.aExitTime = exitTime < 0 ? 0 : (exitTime > 1 ? 1 : exitTime);
    t.aPriority = priority;
    aTrans[from].push_back(t);
    return true;
}

bool cANIM_STATE_MACHINE2D::AddEvent(uint16_t state, float normalizedTime, uint16_t eventId) {
    if (!validState(state)) return false;
    sEVENT2D e; e.aNorm = normalizedTime; e.aId = eventId;
    aEvents[state].push_back(e);
    return true;
}

bool cANIM_STATE_MACHINE2D::SetInitial(uint16_t state) {
    if (!validState(state)) return false;
    aInitial = state;
    return true;
}

void cANIM_STATE_MACHINE2D::enterState(uint16_t s) {
    aCurrent = s;
    aChanged = true;
    aPrevNorm = 0;
    cFRAME_RC *f = aStates[s].aFrame;
    unsigned int st = f->zStarttime, en = f->zEndtime;
    if (en <= st) en = st + 1; // 未初始化时长的守卫
    f->SetTimeControl(0, st, en, aStates[s].aLoop ? eAM_LOOP : eAM_ONCE_KEEP);
    // 进入事件（norm<=0）
    for (size_t i = 0; i < aEvents[s].size(); ++i)
        if (aEvents[s][i].aNorm <= 0.0f) fireEvent(aEvents[s][i].aId);
}

bool cANIM_STATE_MACHINE2D::Start() {
    if (aStarted || !validState(aInitial)) return false;
    aStarted = true;
    aChanged = false;
    enterState(aInitial);
    aChanged = false; // Start 不算帧内切换
    return true;
}

void cANIM_STATE_MACHINE2D::Stop() { aStarted = false; aCurrent = 0xffff; }

void cANIM_STATE_MACHINE2D::fireEvent(uint16_t id) {
    if (aFiredNum < ANIM2D_MAX_FIRED_EVENTS) aFired[aFiredNum++] = id;
}

void cANIM_STATE_MACHINE2D::collectEvents(float prev, float curr, bool looped) {
    const std::vector<sEVENT2D> &ev = aEvents[aCurrent];
    for (size_t i = 0; i < ev.size(); ++i) {
        float n = ev[i].aNorm;
        if (n <= 0.0f) continue; // 进入事件已在 enterState 处理
        bool hit;
        if (looped) hit = (n > prev && n <= 1.0f) || (n >= 0.0f && n <= curr);
        else hit = (n > prev && n <= curr);
        if (hit) fireEvent(ev[i].aId);
    }
}

bool cANIM_STATE_MACHINE2D::Update(float dtMs, GN3d::sANIM_PARAMS &params) {
    if (!aStarted || !validState(aCurrent)) return false;
    aChanged = false;
    unsigned int dt = (dtMs > 0 && std::isfinite(dtMs)) ? (unsigned int)dtMs : 0;
    for (uint32_t chain = 0; chain < ANIM2D_MAX_CHAIN; ++chain) {
        cFRAME_RC *f = aStates[aCurrent].aFrame;
        if (dt > 0) f->PlayFrame(dt);
        unsigned int st = f->zStarttime, en = f->zEndtime;
        float dur = (en > st) ? (float)(en - st) : 1.0f;
        float norm = (float)(f->zNowtime - st) / dur;
        if (norm < 0) norm = 0;
        if (norm > 1) norm = 1;
        bool looped = aStates[aCurrent].aLoop && norm < aPrevNorm;
        collectEvents(aPrevNorm, norm, looped);
        aPrevNorm = norm;
        // 转换评估（exitTime 门槛 + 参数比较 + 触发器；优先级最大者胜，并列取先注册）
        const std::vector<sTRANS2D> &tr = aTrans[aCurrent];
        int best = -1; uint32_t bestPri = 0;
        for (size_t i = 0; i < tr.size(); ++i) {
            const sTRANS2D &t = tr[i];
            if (norm < t.aExitTime) continue;
            if (t.aTrigger >= 0 && !params.Triggered((GN3d::eANIM_PARAM)t.aTrigger)) continue;
            if (t.aCompare != GN3d::eANIM_CMP_NONE) {
                float v = params.Get(t.aParam);
                bool ok = false;
                switch (t.aCompare) {
                case GN3d::eANIM_CMP_LT: ok = v < t.aThreshold; break;
                case GN3d::eANIM_CMP_LE: ok = v <= t.aThreshold; break;
                case GN3d::eANIM_CMP_GT: ok = v > t.aThreshold; break;
                case GN3d::eANIM_CMP_GE: ok = v >= t.aThreshold; break;
                case GN3d::eANIM_CMP_EQ: ok = v == t.aThreshold; break;
                case GN3d::eANIM_CMP_NE: ok = v != t.aThreshold; break;
                default: break;
                }
                if (!ok) continue;
            }
            if (best < 0 || t.aPriority > bestPri) { best = (int)i; bestPri = t.aPriority; }
        }
        if (best < 0) break;
        enterState(tr[best].aTarget);
        dt = 0; // 级联切换当帧不再推进新状态时间（与 3D 版同口径）
    }
    // 触发器帧末清空（"本帧"语义）
    for (int i = 0; i < GN3d::ANIM_PARAM_MAX; ++i) params.aTrigger[i] = false;
    return true;
}

uint16_t cANIM_STATE_MACHINE2D::CurrentState() const { return aCurrent; }
cFRAME_RC *cANIM_STATE_MACHINE2D::CurrentFrame() const {
    return validState(aCurrent) ? aStates[aCurrent].aFrame : 0;
}
bool cANIM_STATE_MACHINE2D::StateChanged() const { return aChanged; }
bool cANIM_STATE_MACHINE2D::Finished() const {
    if (!aStarted || !validState(aCurrent) || aStates[aCurrent].aLoop) return false;
    cFRAME_RC *f = aStates[aCurrent].aFrame;
    return f->zEndtime > f->zStarttime && f->zNowtime >= f->zEndtime;
}
float cANIM_STATE_MACHINE2D::NormalizedTime() const {
    if (!validState(aCurrent)) return 0;
    cFRAME_RC *f = aStates[aCurrent].aFrame;
    if (f->zEndtime <= f->zStarttime) return 0;
    float n = (float)(f->zNowtime - f->zStarttime) / (float)(f->zEndtime - f->zStarttime);
    return n < 0 ? 0 : (n > 1 ? 1 : n);
}
bool cANIM_STATE_MACHINE2D::ConsumeEvent(uint16_t eventId) {
    for (uint32_t i = 0; i < aFiredNum; ++i) {
        if (aFired[i] == eventId) {
            for (uint32_t j = i + 1; j < aFiredNum; ++j) aFired[j - 1] = aFired[j];
            --aFiredNum;
            return true;
        }
    }
    return false;
}

} // namespace GNg
