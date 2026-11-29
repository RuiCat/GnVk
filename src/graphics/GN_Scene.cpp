// GN_Scene.cpp — 场景级剔除 / LOD / 排序（P6）。
//
// 三条口径（都有用例，见 tests/unit/testScene.cpp）：
//   1. 排序键是"相机到实体世界 AABB 中心的距离"（不是到原点、也不是到某个顶点）：
//      AABB 中心对模型平移稳定，不会因为网格顶点分布不均而抖动。
//   2. 不透明由近到远（早写深度、挡住后面的 overdraw）；透明由远到近（混合正确）。
//      两组各自排序，不混在一起 —— 透明物体必须全部在不透明之后。
//   3. 剔除一律走 `cMESH_CONTROLLER::Prepare`（它刷新 AABB 并与视锥求交），
//      本文件**不复制一份** AABB/视锥判断：两份实现必然漂移。

#include <GN.h>
#include "GN_Scene.h"

#include <algorithm>
#include <cmath>

namespace GN3d {

sDRAW_ITEM::sDRAW_ITEM() : aEntity(nullptr), aDistance(0.0f), aTransparent(false) {}

sSELECTION_CHANGE::sSELECTION_CHANGE() : aChanged(false), aDeselected(false) {}

cSCENE::cSCENE()
    : aPrimary(nullptr), aPolicy(), aPhysics(nullptr), aCull(true), aSort(true),
      aOcclusionCull(false), aCulled(0), aRejected(0), aOccluded(0), aDepthW(0), aDepthH(0) {}

bool cSCENE::Add(cENTITY *entity) {
    if(entity == nullptr) return false;
    for(size_t i = 0; i < aEntities.size(); ++i) {
        if(aEntities[i] == entity) return false; // 已在场景里：忽略（避免一帧画两次）
    }
    aEntities.push_back(entity);
    return true;
}

bool cSCENE::Remove(cENTITY *entity) {
    for(size_t i = 0; i < aEntities.size(); ++i) {
        if(aEntities[i] != entity) continue;
        aEntities.erase(aEntities.begin() + (long)i);
        // 同步选择集：留在里面的实体指针一旦被外部 delete，下一次拖拽就是 UAF。
        // 这是"选择集放在 cSCENE 里"最主要的理由。
        for(size_t k = 0; k < aSelection.size(); ++k) {
            if(aSelection[k] != entity) continue;
            aSelection.erase(aSelection.begin() + (long)k);
            if(aPrimary == entity) aPrimary = aSelection.empty() ? nullptr : aSelection.back();
            break;
        }
        return true;
    }
    return false;
}

void cSCENE::Clear() {
    aEntities.clear();
    aSelection.clear();
    aPrimary = nullptr;
    aDrawOrder.clear();
    aCulled = 0;
    aRejected = 0;
    aOccluded = 0;
}

uint32_t cSCENE::Count() const { return (uint32_t)aEntities.size(); }

cENTITY *cSCENE::At(uint32_t index) const {
    if(index >= aEntities.size()) return nullptr;
    return aEntities[index];
}

void cSCENE::Update(float dt, float renderAlpha) {
    if(aPhysics == nullptr) {
        // 无共享控制器：逐实体推进。要求每个实体各有一个世界（见头文件）。
        for(size_t i = 0; i < aEntities.size(); ++i) {
            if(aEntities[i] != nullptr) aEntities[i]->Update(dt);
        }
        return;
    }

    // 共享控制器：整个物理世界只推进**一次**，然后逐实体同步 + 刷动画/骨骼。
    // 逐个实体调 cENTITY::Update 会把同一个世界推进 N 次（N = 实体数）——
    // 表现为"N 倍速下落 + 穿插爆炸"，是这里最容易写错的地方。
    aPhysics->Step(dt, renderAlpha);
    for(size_t i = 0; i < aEntities.size(); ++i) {
        cENTITY *entity = aEntities[i];
        if(entity == nullptr) continue;
        if(entity->aId != 0) {
            cMODEL *model = entity->aMesh.Model();
            if(model != nullptr) aPhysics->ApplyTransformInterpolated(entity->aId, *model);
        }
        entity->UpdateAnimation(dt);
    }
}

void cSCENE::SetPhysicsController(cPHYSICS_CONTROLLER *controller) { aPhysics = controller; }

cPHYSICS_CONTROLLER *cSCENE::PhysicsController() const { return aPhysics; }

namespace {

// 两个绘制项的排序：先按透明分组（不透明在前），组内按距离。
// 不透明：近 → 远；透明：远 → 近。
bool drawItemLess(const sDRAW_ITEM &lhs, const sDRAW_ITEM &rhs) {
    if(lhs.aTransparent != rhs.aTransparent) return !lhs.aTransparent; // 不透明先
    if(lhs.aTransparent) return lhs.aDistance > rhs.aDistance; // 透明：远先
    return lhs.aDistance < rhs.aDistance; // 不透明：近先
}

} // namespace

uint32_t cSCENE::PrepareRender(const sLOD_VIEW &view, const sFRUSTUM *frustum) {
    aDrawOrder.clear();
    aCulled = 0;
    aRejected = 0;
    aOccluded = 0;
    const GNg::sVEC3 camera = view.aCamPos;

    const bool useOcclusion = aOcclusionCull && aHiz.IsBuilt() && aDepthW > 0 && aDepthH > 0;

    for(size_t i = 0; i < aEntities.size(); ++i) {
        cENTITY *entity = aEntities[i];
        if(entity == nullptr) continue;
        // 剔除 + LOD 都在控制器里：这里只拿结论，不重复实现
        const bool visible = entity->PrepareRender(view, aCull ? frustum : nullptr);
        const cMESH_CONTROLLER &mesh = entity->aMesh;
        if(mesh.Model() == nullptr) continue; // 没有网格的实体（纯逻辑实体）不参与绘制
        ++aCulled;
        if(!visible) {
            ++aRejected;
            continue;
        }

        // 遮挡剔除：视锥通过后再查 Hi-Z（保守，任一条件不满足就不剔）
        if(useOcclusion) {
            const sAABB &box = mesh.Model()->aWorldAABB;
            if(aHiz.IsOccluded(view.aViewProj, aDepthW, aDepthH, box)) {
                ++aOccluded;
                continue;
            }
        }

        sDRAW_ITEM item;
        item.aEntity = entity;
        const sAABB &box = mesh.Model()->aWorldAABB;
        const GNg::sVEC3 center = box.Center();
        const float dx = center.x - camera.x;
        const float dy = center.y - camera.y;
        const float dz = center.z - camera.z;
        item.aDistance = std::sqrt(dx * dx + dy * dy + dz * dz);
        item.aTransparent = mesh.HasTransparentMaterial();
        aDrawOrder.push_back(item);
    }

    if(aSort) {
        std::stable_sort(aDrawOrder.begin(), aDrawOrder.end(), drawItemLess);
    }
    return (uint32_t)aDrawOrder.size();
}

uint32_t cSCENE::VisibleCount() const { return (uint32_t)aDrawOrder.size(); }

const sDRAW_ITEM &cSCENE::DrawItem(uint32_t index) const {
    static const sDRAW_ITEM kEmpty;
    if(index >= aDrawOrder.size()) return kEmpty;
    return aDrawOrder[index];
}

const std::vector<sDRAW_ITEM> &cSCENE::DrawOrder() const { return aDrawOrder; }

uint32_t cSCENE::Draw(const GNg::sVEC3 &cameraPos) const {
    uint32_t drawn = 0;
    for(size_t i = 0; i < aDrawOrder.size(); ++i) {
        const sDRAW_ITEM &item = aDrawOrder[i];
        if(item.aEntity == nullptr) continue;
        item.aEntity->Draw(cameraPos);
        ++drawn;
    }
    return drawn;
}

uint32_t cSCENE::DrawShadow() const {
    uint32_t drawn = 0;
    for(size_t i = 0; i < aDrawOrder.size(); ++i) {
        const sDRAW_ITEM &item = aDrawOrder[i];
        if(item.aEntity == nullptr) continue;
        item.aEntity->DrawShadow();
        ++drawn;
    }
    return drawn;
}

// ═══════════════════════════════════════════════════════════
//  选择集（A3）
// ═══════════════════════════════════════════════════════════
bool cSCENE::Select(cENTITY *entity) {
    if(entity == nullptr) return false;
    // 必须已在场景里：否则"选中"一个不受场景管理的对象，后续操作没有意义
    bool inScene = false;
    for(size_t i = 0; i < aEntities.size(); ++i) {
        if(aEntities[i] == entity) {
            inScene = true;
            break;
        }
    }
    if(!inScene) return false;
    aSelection.clear();
    aSelection.push_back(entity);
    aPrimary = entity;
    return true;
}

bool cSCENE::Toggle(cENTITY *entity) {
    if(entity == nullptr) return false;
    for(size_t i = 0; i < aSelection.size(); ++i) {
        if(aSelection[i] != entity) continue;
        aSelection.erase(aSelection.begin() + (long)i);
        if(aPrimary == entity) aPrimary = aSelection.empty() ? nullptr : aSelection.back();
        return true;
    }
    return AddToSelection(entity);
}

bool cSCENE::AddToSelection(cENTITY *entity) {
    if(entity == nullptr) return false;
    bool inScene = false;
    for(size_t i = 0; i < aEntities.size(); ++i) {
        if(aEntities[i] == entity) {
            inScene = true;
            break;
        }
    }
    if(!inScene) return false;
    for(size_t i = 0; i < aSelection.size(); ++i) {
        if(aSelection[i] == entity) return false; // 已在集合里
    }
    aSelection.push_back(entity);
    // **不改变 aPrimary**（只在原本没有主选中时才设）。
    // 语义：`AddToSelection` / Ctrl+点击 是"往集合里加一个"，不是"切换当前操作对象"。
    // 若这里改 aPrimary，就会出现"多选之后 Gizmo 跳到了最后一个点中的对象上、
    // 而调用方手里还拿着原来那个"的错位 —— 撤销命令记录的 aTarget 与实际被改的对象
    // 不是同一个（本轮演示视频第一版就撞上了：命令记 A，实际改的却是 C）。
    // 单选走 `Select()`，它本来就会重设 aPrimary。
    if(aPrimary == nullptr) aPrimary = entity;
    return true;
}

bool cSCENE::SelectByIndex(uint32_t index) {
    if(index >= aEntities.size()) return false;
    return Select(aEntities[index]);
}

bool cSCENE::IsSelected(const cENTITY *entity) const {
    if(entity == nullptr) return false;
    for(size_t i = 0; i < aSelection.size(); ++i) {
        if(aSelection[i] == entity) return true;
    }
    return false;
}

uint32_t cSCENE::SelectionCount() const { return (uint32_t)aSelection.size(); }

cENTITY *cSCENE::SelectedAt(uint32_t index) const {
    if(index >= aSelection.size()) return nullptr;
    return aSelection[index];
}

cENTITY *cSCENE::Primary() const { return aPrimary; }

void cSCENE::ClearSelection() {
    aSelection.clear();
    aPrimary = nullptr;
}

const std::vector<cENTITY *> &cSCENE::Selection() const { return aSelection; }

void cSCENE::SetLodPolicy(const sLOD_POLICY &policy) { aPolicy = policy; }

const sLOD_POLICY &cSCENE::LodPolicy() const { return aPolicy; }

void cSCENE::SetCullEnabled(bool enabled) { aCull = enabled; }

bool cSCENE::CullEnabled() const { return aCull; }

void cSCENE::SetSortEnabled(bool enabled) { aSort = enabled; }

bool cSCENE::SortEnabled() const { return aSort; }

void cSCENE::UpdateDepthBuffer(const float *depth, uint32_t width, uint32_t height) {
    if(depth == nullptr || width == 0 || height == 0) return;
    aHiz.Build(depth, width, height);
    aDepthW = width;
    aDepthH = height;
}

void cSCENE::SetOcclusionCulling(bool enabled) { aOcclusionCull = enabled; }

bool cSCENE::OcclusionCullingEnabled() const { return aOcclusionCull; }

uint32_t cSCENE::LastCulledCount() const { return aCulled; }

uint32_t cSCENE::LastRejectedCount() const { return aRejected; }

uint32_t cSCENE::LastOccludedCount() const { return aOccluded; }

} // namespace GN3d
