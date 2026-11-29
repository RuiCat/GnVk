// gpuCheckBinding.h — P2b canonical 绑定表 GPU 布局验收。
#pragma once
#ifndef _GN_GPU_CHECK_BINDING_H_
#define _GN_GPU_CHECK_BINDING_H_

namespace GpuCheck {
void RunBindingChecks();
// P4 阴影 cascade 趟单独早期跑（阴影图回读对测试间累积状态敏感，须紧跟 3D 检查）。
void RunShadowCascadeCheck();
}

#endif // _GN_GPU_CHECK_BINDING_H_