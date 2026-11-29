// gpuCheckBinding.cpp — P2b：canonical 绑定表 → VkDescriptorSetLayout 的 GPU 验收。
//
// 覆盖两条：
//   1) binding.table：纯 CPU 绑定表自检（数量/连续性/类型/阴影例外）通过；
//   2) binding.layouts：在真实设备上创建 set0/set1/set2(UBO/SSBO)/阴影 五个布局，
//      全部非空；销毁后重复销毁安全。增量基础设施，不触碰现有绘制路径。
#include <GN.h>
#include "gpuTestHooks.h"
#include "GN_Vk.h"
#include "vkBindingLayout.h"
#include "vkBindingLayoutGpu.h"

#include "gpuCheckBinding.h"
#include "gpuCheckReport.h"

#include <cstdio>
#include <cstring>

namespace GpuCheck {
namespace {

void reportTable() {
    char reason[160] = {0};
    const bool ok = GN3d::ValidateCanonicalBindingTable(reason, sizeof(reason));
    char detail[192];
    std::snprintf(detail, sizeof(detail), "validate=%d %s", (int)ok, ok ? "table consistent" : reason);
    if(ok) ReportPass("binding.table", detail);
    else ReportFail("binding.table", detail);
}

void reportLayouts() {
    GN3d::sVK_BINDING_LAYOUTS layouts;
    std::memset(&layouts, 0, sizeof(layouts));
    const bool created = GN3d::CreateCanonicalBindingLayouts(Dev(), layouts);
    const bool allNonNull = layouts.aScene && layouts.aMaterial && layouts.aSkinUbo &&
                            layouts.aSkinSsbo && layouts.aShadow;
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "create=%d scene=%d material=%d skinUbo=%d skinSsbo=%d shadow=%d", (int)created,
                  (int)(layouts.aScene != VK_NULL_HANDLE), (int)(layouts.aMaterial != VK_NULL_HANDLE),
                  (int)(layouts.aSkinUbo != VK_NULL_HANDLE),
                  (int)(layouts.aSkinSsbo != VK_NULL_HANDLE),
                  (int)(layouts.aShadow != VK_NULL_HANDLE));
    if(created && allNonNull) ReportPass("binding.layouts", detail);
    else ReportFail("binding.layouts", detail);

    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts);
    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts); // 重复销毁安全
}

void reportPipelineLayouts() {
    GN3d::sVK_BINDING_LAYOUTS layouts;
    std::memset(&layouts, 0, sizeof(layouts));
    if(!GN3d::CreateCanonicalBindingLayouts(Dev(), layouts)) {
        ReportFail("binding.pipelineLayouts", "descriptor layouts create failed");
        return;
    }
    GN3d::sVK_BINDING_PIPELINE_LAYOUTS pipeLayouts;
    std::memset(&pipeLayouts, 0, sizeof(pipeLayouts));
    const bool created = GN3d::CreateCanonicalPipelineLayouts(Dev(), layouts, pipeLayouts);
    const bool allNonNull = pipeLayouts.aStatic && pipeLayouts.aSkinnedUbo &&
                            pipeLayouts.aSkinnedSsbo && pipeLayouts.aShadow;
    char detail[224];
    std::snprintf(detail, sizeof(detail),
                  "create=%d static=%d skinnedUbo=%d skinnedSsbo=%d shadow=%d", (int)created,
                  (int)(pipeLayouts.aStatic != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aSkinnedUbo != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aSkinnedSsbo != VK_NULL_HANDLE),
                  (int)(pipeLayouts.aShadow != VK_NULL_HANDLE));
    if(created && allNonNull) ReportPass("binding.pipelineLayouts", detail);
    else ReportFail("binding.pipelineLayouts", detail);

    GN3d::DestroyCanonicalPipelineLayouts(Dev(), pipeLayouts);
    GN3d::DestroyCanonicalPipelineLayouts(Dev(), pipeLayouts); // 重复销毁安全
    GN3d::DestroyCanonicalBindingLayouts(Dev(), layouts);
}

} // namespace

void RunBindingChecks() {
    if(!EngineReady()) {
        ReportSkip("binding.setup", "GN_Vk not initialized");
        return;
    }
    reportTable();
    reportLayouts();
    reportPipelineLayouts();
}

} // namespace GpuCheck