# Vulkan 后端三层拆分（VK_LAYER_SPLIT）

> **状态**：🚧 进行中 — vk 后端按依赖方向拆三层：V0 base（vk 底层）/ V1 modules（只依赖 vk）/ V2 根目录（交叉依赖）；首批 8 文件已分层 + 门禁上线，其余 57 个上下文绑定文件按路线图渐进参数化。

- 立档：2026-11-30，基于 HEAD `9accc36`（引擎/业务分离 S1–S3 之后）实测。
- 上游：[ENGINE_BUSINESS_SPLIT_PLAN.md](ENGINE_BUSINESS_SPLIT_PLAN.md) 管引擎↔业务边界；本文件管 **vk 后端内部**的依赖分层。
- 口径：move-only 优先、强符号零破坏（新增按 `abi/changes.md` 登记）、每批 `make ci` 全绿。

---

## 1. 三层定义

```
V2 交叉依赖层   _Vulkan/*.cpp（根目录）
                使用 GN_VkContext 全局状态 / 引擎 L2+ 模块 / 做「全局设备 → 参数化核心」的薄绑定
                    │ 可依赖 V1、V0、引擎
V1 只依赖 vk 层 _Vulkan/modules/
                设备参数化的功能模块：只依赖 Vulkan + V0，无 GN_Vk 上下文、无引擎头
                    │ 只可依赖 V0
V0 vk 底层      _Vulkan/base/
                纯 Vulkan 原语/契约：只依赖 Vulkan/系统头，无上下文、无引擎头
```

- **判定标准**（机器校验，`tests/lint/vk_layers.sh`，随 `make lint-strict` 进 ci）：
  - V0/V1 文件不得出现 `GN_Vk.` / `GN_VkContext`；
  - V0 的 `#include "…"` 只许解析到本目录或系统/第三方；V1 另外允许 V0；
  - V2 不检查（它本来就是交叉层）。
- **绑定层模式**：功能核心做成设备参数化（V1），引擎全局 API 留在 V2 的 `*Binding.cpp` 薄绑定里
  （填 `GN_Vk.device/queue/pool` 转发）。公共 API 声明不动（vkApi3d.inc），符号零变化。

## 2. 现状审计（65 个 .cpp，复算：grep `\bGN_Vk\.` 计数 + include 解析）

| 分类 | 数量 | 文件 |
|---|---|---|
| 无上下文、无引擎头（纯 vk） | 2 | vkValidation、vkBindingLayoutGpu（去掉无用 `<GN.h>` 后） |
| 无上下文、但含引擎 L2 契约头 | 5 | vkBindingLayout（eSKIN_* 枚举）、vkPipeline（GN_Pipeline）、vkShader（GN_Shader）、vkShaderProgram（GN_RenderPipeline/GN_Spirv）、vkRenderFrame（GN_3Dmodel） |
| 核心已设备参数化、仅尾部绑定用上下文 | 2 | vkRtDenoise、vkRtTemporal（各 4 处 GN_Vk.，全在引擎 API 尾段） |
| 上下文绑定（交叉层） | 56 | 其余全部（GN_Vk. 引用 3～344 处不等） |

vkOnceCmd（9 处 GN_Vk.，全是 device/queue/pool 三句柄）属「一步可参数化」，首批直接做。

## 3. 首批落地（本批）

| 动作 | 文件 | 层 |
|---|---|---|
| move-only | vkValidation.h/.cpp | → V0 base/ |
| move-only（纯 CPU 镜像契约头；实现 vkBindingLayout.cpp 用 eSKIN_* 留 V2） | vkBindingLayout.h | → V0 base/ |
| 参数化（device/queue/pool 入参，新 *Ex 符号；无参旧符号由绑定层保留，调用方零改动） | vkOnceCmd → base/vkOnceCmd.h/.cpp + 根 vkOnceCmdBinding.cpp | V0 + V2 绑定 |
| 核心/绑定拆分（核心 move-only；引擎 API 尾段移入绑定文件） | vkRtDenoise → modules/ + vkRtDenoiseBinding.cpp | V1 + V2 绑定 |
| 同上 | vkRtTemporal → modules/ + vkRtTemporalBinding.cpp | V1 + V2 绑定 |
| move-only + 去掉无用 `<GN.h>`；eSKIN_UBO/SSBO 改用 V0 镜像枚举 eVK_SKIN_*（vkBindingLayout.cpp static_assert 钉住同源） | vkBindingLayoutGpu.h/.cpp | → V1 modules/ |

- 构建：CMake GLOB 与 include 路径、Makefile.legacy 同步加 base/ modules/。
- ABI：既有符号零变化；新增 `beginOnceCommandEx`/`submitOnceCommandEx`（登记 abi/changes.md）。
- 门禁：`tests/lint/vk_layers.sh` 进 `make lint-strict`。

## 4. 渐进路线图（后续批次，每批独立验收）

- **B1 原语参数化**（V0 扩容）：vkImage/vkImageData/vkImageUpload 式的缓冲/图像助手，
  把 `GN_Vk.device` 等句柄改入参；根层留薄绑定。优先挑引用数少、句柄集中的文件
  （vkDescriptorGuard 10、vkPostProcess 15、vkImage 22 起步）。
- **B2 契约实现归层**：vkPipeline/vkShader/vkShaderProgram/vkRenderFrame 依赖的是引擎 L2 **CPU 契约**
  （GN_Pipeline/GN_Shader/GN_RenderPipeline/GN_3Dmodel）——按口径属交叉，留 V2；
  若未来契约头自身下沉为纯描述（如 vkBindingLayout.h 的数值镜像手法），可再降层。
- **B3 功能模块参数化**（V1 扩容）：vkBloom/vkSsao/vkSsgi/vkClothCompute/vkParticleCompute 等
  compute/后处理模块，参照 rtDenoise 模式拆「设备参数化核心 + 引擎绑定」；
  难点是 UBO/描述符与 GN_VkContext 资源缓存的耦合，需先抽资源句柄包。
- **B4 重耦合区**（维持 V2）：vk3dInit/vk3dPasses/vkFrame2d/vkEnvironment/vkRenderQueue 等
  （GN_Vk. 引用 100+）是帧编排与上下文本体，短期不参数化；强行拆会制造假边界。
- 每批验收：单测/gpuCheck/smoke 零回归、强符号零破坏、vk_layers.sh 全绿、`make ci` 通过。

## 5. 边界与诚实披露

- 首批只移动了**真正可分**的 8 个文件；57 个上下文绑定文件仍在 V2，分层是渐进的，不是一次性重写。
- V1 目前 3 个模块（rtDenoise/rtTemporal/bindingLayoutGpu），规模小是事实；路线图 B1/B3 逐步扩容。
- `vkBindingLayout.h` 是纯 CPU 数值镜像（不含 vulkan.h），放 V0 是因为它是 vk 绑定契约的地基；
  其实现文件用引擎 eSKIN_* 枚举，按口径留 V2——头与实现分层是有意为之。