# 引擎层 / 业务层分离规划（ENGINE_BUSINESS_SPLIT_PLAN）

> **状态**：✅ 现行 — 引擎/业务边界口径：S1 目录（examples/）/ S2 公共 API 面（GN_VkApi.h、GN.h 不透传上下文）/ S3 L6 门禁（public_headers.txt）均已落地并验收（2026-11-30）；S4 拆库为可选项未启动。加公共头或改业务依赖前必读。

- 立档：2026-11-30，基于 HEAD `0f4f6ac`（NonToon 描边修复批之后）实测。
- 上游口径：Linux-only（D3）、允许破坏性**内部**重命名、对外强符号零差异（`RELEASE.md` ABI 硬口径）。
- 本规划与 [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md)（功能接入）正交：那边管「实现接没接上」，这边管「谁能依赖谁」。

---

## 0. 目标与不变量

**目标**：把「引擎层」与「业务层」从约定变成三条可校验的边界——

1. **目录边界**：业务代码（示例/未来的游戏）不再与引擎验证混住在 `tests/`；
2. **头文件边界**：业务只 include 公共 API 头，引擎内部头（`_Vulkan/vk*`、`GN_Vk.h`、`*Context.h`、`.inc`）对业务不可见；
3. **门禁边界**：分层 lint 增加业务层（L6），越界即 `make ci` 失败，不靠自觉。

**不变量**（S1–S3 全程）：

- 引擎语义零改动：单测 / gpuCheck / smoke 零回归；
- 强符号零差异（S2 新增 getter 属**新增**，按 `abi/changes.md` 登记，不算破坏）；
- 可执行文件名不变 → smoke 脚本与视频导出工作流零改动；
- 目录迁移一律 `git mv`，保留历史。

---

## 1. 现状盘点（实测，复算命令附后）

### 1.1 单库、无公共 API 面

- `CMakeLists.txt:72-83`：`file(GLOB GN_ENGINE_SRC src/…)` 把 core/graphics/audio/input/ui/network/file/platform/media/mmd **全部**编进 `libGN_mini.so`，没有引擎/业务的构建分界。
- `src/core/GN.h`（244 行聚合器）第 181 行 `#include "_Vulkan/GN_Vk.h"`——公共聚合头把**整个 Vulkan 上下文**（`GN_VkContext` 全部字段）透传给所有使用方。这是当前最大的边界漏洞。
- 引擎级 Vulkan API（`GN_VkDrawShadowCascades` / `GN_VkGetPost` / `GN_VkLayerDrawPBRPass` 等）的**声明**住在内部头里：`_Vulkan/vkApi2d.inc`、`vkApi3d.inc`（经 `GN_Vk.h` 转发）、`vkLayerPbr.h`。业务要用引擎 API 就被迫 include 内部头。

### 1.2 业务与引擎验证混住 `tests/`

| 类别 | 目录 | 体量 |
|---|---|---|
| 业务示例（22 个） | animBlend / characterDemo / characterPush / clothDemo / deskLamp / editorGizmo / fireLighting / gizmoInput / glassBulb / glassCup / ikDemo / imoScene / lightLab / mmdViewer / multiShadowDemo / physicsBoxes / physicsVideo / ragdollDemo / rootMotion / shadowProbe / skyShowcase / undoDemo | 合计 14717 行 |
| 引擎验证 | unit（26115 行）/ gpu（9342 行）/ cornellBox（6252 行，parity 参考基准）/ headless / fuzz / fixtures / lint / smoke / tools / crosscompile | — |
| 示例共享基建 | tests/common（170 行，仅被 6 个示例引用，unit/gpu 零引用） | 应随示例走 |

- CMake 只有一个 `GN_BUILD_TESTS` 开关（`CMakeLists.txt:27`）同时管单测与示例。
- **双重身份**：physicsBoxes / characterDemo / ikDemo / rootMotion / animBlend / ragdollDemo / characterPush / clothDemo / shadowProbe / imoScene 等同时是 smoke 验收站点（`tests/smoke/run.sh:155-165`）。验收身份属于**门禁脚本**，不属于目录归属——迁移后 smoke 照跑（二进制名不变）。

### 1.3 业务直捅引擎内部（6 处 include + 1 处字段直读）

| 位置 | 内部头 | 实际需要什么 |
|---|---|---|
| `tests/imoScene/imoSceneShadow.cpp:12` | `GN_Vk.h` | `GN_VkShadowCascadeCount` / `GN_VkDrawShadowCascades`（声明在 `vkApi3d.inc:108,135`） |
| `tests/imoScene/imoSceneMain.cpp:22` | `vkLayerPbr.h` | `GN_VkLayerDrawPBRPass`（引擎级入口，声明在内部头） |
| `tests/imoScene/imoSceneBlobShadow.cpp:8` | `vkLayerPbr.h` | 同上 |
| `tests/mmdViewer/mmdViewerOverlay.cpp:9` | `GN_Vk.h` | `GN_VkGetPost` / `GN_VkDrawDebugLines`（`vkApi3d.inc:150`） |
| `tests/mmdViewer/mmdViewerDecal.cpp` | `vkLayerPbr.h` | `GN_VkLayerDrawPBRPass` |
| `tests/cornellBox/cornellGpuRt.cpp` | （内部头） | **引擎验证，豁免**——tests/ 侧允许用内部头做白盒验收 |
| `tests/imoScene/imoSceneMain.cpp:459-460` | 字段直读 | `GN_Vk.swapchainExtent.width/height`——唯一一处上下文字段直读，需补公共 getter |

- `atmosphereParams.h` / `skyClock.h` / `weather.h` / `GN_ShadowCascade.h` 等 CPU 模块头虽被示例大量 include，但它们本就是引擎公开功能（不含 vk 内部），划入公共面即可，不算越界。
- 分层 lint（`tests/lint/layers.sh`）只判 `src/` 的 L0–L5，对 `tests/` 零约束。

### 1.4 引擎内的编辑器倾向模块（归属需裁决）

| 模块 | 体量 | 现状 |
|---|---|---|
| `GN_Gizmo.h/.cpp` | 1328 行 | 纯 CPU 几何，引擎编辑器工具件 |
| `GN_EditCommand.h/.cpp` | 249 行 | 变换快照 + undo/redo，同上 |
| `src/plugin/Player/GN_EdPlugin.h` | 77 行 | 编辑器插件接口，被 `ui/GN_UiPopDlgIO.cpp` 引用（layers.sh 已知豁免） |

### 1.5 已经做对的部分（不需要再抽）

- 业务规则已模块化：换装可见性 `cVISIBILITY_SET`、网格工具 `GN_MeshTools`、选段/转向 `GN_Locomotion` 等均为通用实现，demo 名只出现在注释里（`grep -rl 'imoScene' src` 命中的 7 个文件全部是注释引用）。
- src 内经 `GN.h` 传递依赖 `GN_Vk.` 上下文的只有 **1 个文件**（`src/core/GN_Init.cpp`）——S2 收口 `GN.h` 的迁移成本很低。

复算：`grep -rn '#include "\(GN_Vk\.h\|vk[A-Za-z]*\.h\)"' tests --include='*.cpp' | grep -v 'tests/unit\|tests/gpu\|tests/headless\|tests/fuzz'`；行数 `find tests/<dir> -name '*.cpp' -o -name '*.h' | xargs wc -l`。

---

## 2. 目标架构

```
L6 业务层    examples/（22 个示例 + common）＋ 未来的游戏工程
                │ 只允许 include 公共 API 头（清单见 S0）
────────────────┼──────────────────────────────────────────
L5 框架      ui / input / audio / network / media / mmd
L4 仿真      graphics 的物理/动画/骨骼/空间/实体
L3 后端      graphics/_Vulkan（内部头，业务不可见）
L2 资源      graphics 的数学 + 资源
L1 基础设施  core / file
L0 平台      platform
```

- **公共 API 面** = 现有 CPU 模块头（GN_3D* / GN_Physics / GN_Entity / …）＋ 新增的引擎级渲染 API 头（S2）＋ `GN.h` 聚合器（收口后）。
- **内部面** = `_Vulkan/vk*.h`、`GN_Vk.h`、`*Context.h`、全部 `.inc`。引擎验证（tests/）保留白盒访问权。
- 库形态默认仍为单库 `libGN_mini.so`（拆库是 S4 可选项，见 Q2）。

---

## 3. 裁决点（默认按推荐执行，推翻需在开工前提出）

| # | 问题 | 推荐 | 备选与代价 |
|---|---|---|---|
| Q1 | 业务目录名 | `examples/`（与 tests 语义彻底分开） | `apps/`：语义偏「成品应用」，当前内容全是示例，名不副实 |
| Q2 | 编辑器工具件（Gizmo/EditCommand/EdPlugin）归属 | 留在引擎库，文档标记「editor 子集」 | 拆 `libGN_editor`：动 ABI 与链接关系，收益要等有真实编辑器工程才成立 → 列为 S4 可选 |
| Q3 | mmd / media / network 归属 | 引擎（格式解析/播放/传输是基础设施，无业务假设） | 拆可选组件：CMake option 化即可，不必出库 |
| Q4 | 验收型示例的双重身份 | 目录归 examples，smoke 门禁继续调用（二进制名不变，脚本零改动） | 搬回 tests：把「验收」和「业务」再次混住，违背本规划目标 |

---

## 4. 分步执行

### S0 盘点与公共头清单（仅文档，已完成大半）

- §1 盘点即 S0 产物；开工前补一张**公共头清单**：扫 `examples/` 全部 `#include`，去重后逐一标注「公共 / 内部 / 需补 API」。
- 验收：清单覆盖示例全部 include，无「待定」项。

### S1 目录与构建分离（零符号变化）✅ 已落地（提交 0fa130b）

1. `git mv` 22 个示例目录 + `tests/common` → `examples/`（common 仅示例引用，随迁）。
2. CMake：`GN_BUILD_TESTS` 只管引擎验证；新增 `GN_BUILD_EXAMPLES`（默认 ON）管示例；示例源路径与 `INCS tests/common` 改指 `examples/common`。
3. `tests/` 保留：unit / gpu / headless / fuzz / fixtures / lint / smoke / tools / crosscompile / cornellBox（parity 参考基准，属引擎验证）。
4. Makefile 薄封装目标名不变（cmake 目标名不变）；smoke 脚本零改动。
- 验收：`make ci` 全绿；`nm -D libGN_mini.so` 与迁移前零差异；单测 / gpuCheck / smoke 计数不变。

### S2 公共 API 面收口 ✅ 已落地（新增 GN_VkGetSwapchainSize 已登记 abi/changes.md；GN_Init.cpp 也改 getter，core 不再依赖内部上下文）

1. 新增公共头 `src/graphics/GN_VkApi.h`：把 `vkApi2d.inc` / `vkApi3d.inc` / `vkLayerPbr.h` 里的**引擎级函数声明**移入（内部头反过来 include 它，符号与语义零变化）。
2. 新增 `GN_VkGetSwapchainSize(uint32_t*, uint32_t*)`（或同义 getter），替换 `imoSceneMain.cpp:459` 的字段直读。
3. `GN.h:181` 改 include `GN_VkApi.h`（不再透传 `GN_VkContext`）；src 内唯一传递依赖方 `GN_Init.cpp` 补显式内部 include。
4. 迁移示例的 6 处内部 include → 公共头；cornellGpuRt 属引擎验证，豁免。
5. `GN_Vk.h` / `vkInternal.h` / `*Context.h` 头注释标注「引擎内部，业务勿 include」。
- 验收：`examples/` 内部头 include 数 = 0；单测 / gpuCheck 零回归；强符号零差异，新增符号按 `abi/changes.md` 登记。

### S3 门禁（把边界钉进 ci）✅ 已落地（public_headers.txt 42 头；layers.sh L6 检查随 lint-strict 进 ci）

1. `tests/lint/layers.sh` 增加 L6（`examples/*`），规则：L6 → 只许公共清单内的头；`tests/`（引擎验证）不参与 L6 判定。
2. 公共清单落成机器可读文件（如 `tests/lint/public_headers.txt`），lint 按清单判；清单变更需在 diff 里可见。
3. 收敛后 `layers.sh --strict` 对 L6 生效并进 `make ci`（src 侧白名单机制照旧）。
- 验收：故意在示例里 include `vkInternal.h` → ci 失败；正常运行全绿。

### S4（可选，Q2 裁决后才做）库拆分

- 若未来有真实编辑器/游戏工程：拆 `libGN_editor`（Gizmo/EditCommand/EdPlugin）或 CMake option 化 mmd/media/network。
- 动 ABI：按 `RELEASE.md` 流程升基线并登记，不与 S1–S3 混批。

### S5 收尾 ✅ 已落地（README 目录树 / tests/README / API_REFERENCE / REMAINING_GAPS / 源码注释路径同步）

- `GETTING_STARTED.md` / `API_REFERENCE.md` / `tests/README.md` / 源码注释里的 `tests/<demo>` 路径全部同步到 `examples/`；
- `REMAINING_GAPS.md` 登记本规划状态；CHANGELOG 记实测数字；`make ci` + `make doc-check` 全绿后提交推送。

---

## 5. 风险与对策

| 风险 | 对策 |
|---|---|
| `GN.h` 收口后外部使用方（宿主作者自己的工程）编译破坏 | 属**预期内**的公共面收紧：`GN_VkContext` 本就不该对外；在 CHANGELOG 显著标注迁移路径（改用 getter / 显式 include 内部头） |
| 示例迁移打断视频导出工作流 | 二进制名与 Makefile 目标名不变，只动源路径；迁移后跑一轮 smoke 实证 |
| 公共清单漏头导致 lint 误报 | S0 清单先行、S3 先报告后 strict，白名单外越级清零才翻转 |
| cornellBox 误迁 | 明确归引擎验证（parity oracle），S1 清单里排除 |