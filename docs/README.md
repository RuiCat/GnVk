# 文档索引

`docs/` 按「是否还要照着做」分成两层：

- **顶层 `docs/*.md`（14 份）**：✅ 现行口径 + 🚧 进行中的规划——改代码前要看、或仍在推进的。
- **归档 `docs/archive/`（36 份）**：已完成工作记录、被取代的历史设计、定日审计快照——
  只作背景资料追溯，**不要照着做**。按类型分三个子目录：
  - `archive/plans/`（18）：📋/✅ 已完成的工作记录与落地账本（设计依据仍可参考）。
  - `archive/history/`（10）：📦 已被取代的旧设计/旧账本。
  - `archive/snapshots/`（8）：📊 某一天的量化审计，数字固定于当日。

只看文件名分不清有效性，按「最新修改时间」判断更危险（每次批量改动都会 touch 全部文档）。
所以这张表是唯一入口：**每份文档开头有一行 `> **状态**：`，标记与本表一致**
（由 `tests/tools/check_docs_index.py` 双向校验，见文末）。

---

## 从哪读起

| 你想做什么 | 读这些 |
|---|---|
| 第一次上手、跑起来 | [GETTING_STARTED.md](GETTING_STARTED.md) → [API_REFERENCE.md](API_REFERENCE.md) §10 |
| 写 3D 游戏逻辑（实体/场景/角色/物理） | [API_REFERENCE.md](API_REFERENCE.md) §10 → [ENTITY_CONTROLLERS_PLAN.md](ENTITY_CONTROLLERS_PLAN.md) |
| 改渲染/光照/阴影 | [L4_L3_CONTRACT.md](L4_L3_CONTRACT.md)（冻结契约）→ [AXIS_CONVENTIONS.md](AXIS_CONVENTIONS.md)（坐标） |
| 不知道现在还剩什么没做 | [REMAINING_GAPS.md](REMAINING_GAPS.md) → [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md) |
| 想知道某个改动为什么这么写 | [CHANGELOG.md](CHANGELOG.md)（按时间倒序，带实测数字） |
| 想知道哪些已实现但没接入引擎 | [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md) §1 审计总表 |
| 想知道某个旧方案为什么被推翻 | 归档「历史」组（`archive/history/`），每份开头都写了被谁取代 |

---

## 状态图例

| 标记 | 含义 | 可以照着做吗 | 位置 |
|---|---|---|---|
| ✅ 现行 | 仍是权威口径，改代码前要看 | 可以 | 顶层 |
| 🚧 进行中 | 尚未收口，正文含未完成项 | 看已完成部分 | 顶层 |
| 📋 已完成 | 某轮工作的完整记录，正文即背景资料 | 参考，不必遵守 | archive/plans/ |
| 📦 历史 | 已被取代，或只描述当时的快照 | **不要照着做** | archive/history/ |
| 📊 快照 | 某一天的量化审计结果，数字固定于当日 | 数字可复算，结论可能已变 | archive/snapshots/ |

> 注：少数已完成账本用 ✅ 标记（如双轨清理/B7/B9/B10），语义是「该轮工作已完成」，
> 仍归 `archive/plans/`，不是现行口径。

---

## 一、入门与参考（✅ 现行）

| 文档 | 状态 | 一句话 |
|---|---|---|
| [GETTING_STARTED.md](GETTING_STARTED.md) | ✅ 现行 | 编译、依赖、最小应用骨架；含无 GPU（lavapipe）跑法 |
| [API_REFERENCE.md](API_REFERENCE.md) | ✅ 现行 | API 手册：2D/UI/音频/网络（§1–§9）+ **3D 实体层导航（§10）** |
| [COMMENT_STYLE.md](COMMENT_STYLE.md) | ✅ 现行 | 注释与文档写法：头文件三段式、契约写声明处、数字要有出处、TODO 不进代码 |
| [AXIS_CONVENTIONS.md](AXIS_CONVENTIONS.md) | ✅ 现行 | 四套空间的约定与转换收口点；改任何几何/投影前先看 |
| [CHANGELOG.md](CHANGELOG.md) | ✅ 现行 | 按日期倒序的变更记录，每轮带实测数字与边界披露 |

## 二、架构与契约（✅ 现行）

| 文档 | 状态 | 一句话 |
|---|---|---|
| [ARCHITECTURE_UNIFICATION.md](ARCHITECTURE_UNIFICATION.md) | ✅ 现行 | 架构统一 A1–A7 的问题清单与落地结果（分层 lint、错误入口、数学层、GPU 释放、上下文拆分） |
| [L4_L3_CONTRACT.md](L4_L3_CONTRACT.md) | ✅ 现行 | L4 大气散射 + L3 阴影的**冻结契约**（UBO 布局/绑定槽/公式/验收） |
| [DEFECT_ANALYSIS.md](DEFECT_ANALYSIS.md) | ✅ 现行 | 缺陷台账：每条带「文件:行」锚点与复算命令 |
| [ENTITY_CONTROLLERS_PLAN.md](ENTITY_CONTROLLERS_PLAN.md) | ✅ 现行 | 实体层设计：四控制器 + 固定步长时钟 + 场景层，P0–P6 的设计依据 |

## 三、进度与待办 / 进行中规划（✅ / 🚧）

| 文档 | 状态 | 一句话 |
|---|---|---|
| [REMAINING_GAPS.md](REMAINING_GAPS.md) | ✅ 现行 | **当前缺口清单**（唯一待办账本）：A/B/C/D 四组，标「已完成 / 已交付未启用 / 需资产 / 需桌面」 |
| [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md) | 🚧 规划 | 未接入实现的整合规划：审计总表 + Phase 0–2 分步执行计划；取代 NEXT_PHASE_PLAN 的排序职能 |
| [GI_RT_TYNDALL_PLAN.md](GI_RT_TYNDALL_PLAN.md) | 🚧 规划 | 光追 GI + 丁达尔；**无对应着色器，未实现** |
| [ENGINE_BUSINESS_SPLIT_PLAN.md](ENGINE_BUSINESS_SPLIT_PLAN.md) | ✅ 现行 | 引擎/业务边界口径：examples/ 目录 + GN_VkApi.h 公共面 + L6 门禁（public_headers.txt）；S4 拆库可选未启动 |
| [VK_LAYER_SPLIT.md](VK_LAYER_SPLIT.md) | ✅ 现行 | vk 三层架构与门禁：V0 base / V1 modules（15 模块）/ V2 根；分层编译（每层 Makefile→.a→whole-archive）+ vk_layers.sh；69 上下文字段迁出，B4-a/c 维持 V2 |
| [2D_CANVAS_PLAN.md](2D_CANVAS_PLAN.md) | 🚧 规划 | 2D 画布 cCANVAS2D：即时模式绘制面（路径/填充描边/状态栈/剪裁合成/文本图像/离屏层），L2 后端无关，消费 2D_LIBRARY_PLAN 能力；C0–C7 + Q-C1–C3 待裁决 |
| [2D_LIBRARY_PLAN.md](2D_LIBRARY_PLAN.md) | 🚧 规划 | 2D 绘图/动画库补全：G1–G10 缺口（图元/变换栈/渐变填充/非矩形剪裁/图层合成/缓动与路径动画/混合模式裁决）+ draw2dCheck 验收基建；Q1–Q5 待裁决 |
| [UI_REFACTOR_PLAN.md](UI_REFACTOR_PLAN.md) | ✅ 现行 | UI 修复与分层口径：阶段 A 缺陷修复（DA-1202 批）+ 阶段 B 四层目录/注册表分离/三层 .a 分层编译（B1–B5 全落地）+ ui_layers.sh 门禁；B0a（上游头自含）与阶段 C（主题/输入快照/排版动态化）待裁决 |

---

## 四、归档：已完成工作记录（`archive/plans/`，📋 / ✅）

| 文档 | 状态 | 一句话 |
|---|---|---|
| [REFACTOR_PLAN.md](archive/plans/REFACTOR_PLAN.md) | 📋 已完成 | 工程化重构 B1–B10（C 彻底粒度裁决 + 冻结任务图 §13）；后续演进见 VK_LAYER_SPLIT / ENGINE_BUSINESS_SPLIT_PLAN |
| [UI_FIX_PLAN.md](archive/plans/UI_FIX_PLAN.md) | 📋 已完成 | UI 组件修复收口：UI-A 栈溢出已修（DA-1130-09）、UI-B 核实非缺陷（DA-M3）、3 项 by-design 不修 |
| [CAMERA_PLAN.md](archive/plans/CAMERA_PLAN.md) | 📋 已完成 | C0–C5：`cCAMERA` 移动原语 + 自由/轨道/跟随 + 自动取景 |
| [AXIS_UNIFICATION_PLAN.md](archive/plans/AXIS_UNIFICATION_PLAN.md) | 📋 已完成 | 统一坐标系迁移（U0–U5）；残余项是真机视觉复验 |
| [GI_PLAN.md](archive/plans/GI_PLAN.md) | 📋 已完成 | G0–G5：G-Buffer 补齐、IBL、SSAO、SSGI、探针 |
| [LIGHTING_PLAN.md](archive/plans/LIGHTING_PLAN.md) | 📋 已完成 | L0–L8 路线图（阴影/大气/云/后处理）；未做项见 REMAINING_GAPS |
| [SKY_WEATHER_PLAN.md](archive/plans/SKY_WEATHER_PLAN.md) | 📋 已完成 | S1/S2a 天空与天气；L5 体积云**已被取代**（见 L5_CLOUD_CONTRACT） |
| [PROBE_BAKE_PLAN.md](archive/plans/PROBE_BAKE_PLAN.md) | 📋 已完成 | 探针烘焙 Stage 2；§10 列的 DDGI 异步更新等未做 |
| [CORNELLBOX_PLAN.md](archive/plans/CORNELLBOX_PLAN.md) | 📋 已完成 | 独立 Cornell Box（`tests/cornellBox`），自由相机 + 光追预览 |
| [MULTILAYER_RENDER_PIPELINE_PLAN.md](archive/plans/MULTILAYER_RENDER_PIPELINE_PLAN.md) | 📋 已完成 | 多层渲染设计 + GPU 全路径落地（`vkRenderQueue` 层队列：前向/阴影/G-Buffer/混排 + `vkShaderProgramGpu` 热重载 + `vkSkinCanonical` 蒙皮 set2）；双轨清理已完成 |
| [MIXED_DEFERRED_FORWARD_DESIGN.md](archive/plans/MIXED_DEFERRED_FORWARD_DESIGN.md) | 📋 已完成 | P6 延迟/前向混排接入设计：Q3 深度格式裁决 + mixedRenderPass（LOAD hdr+gDepth）+ `GN_VkFlushMixedLayer` |
| [DUAL_TRACK_CLEANUP_PLAN.md](archive/plans/DUAL_TRACK_CLEANUP_PLAN.md) | ✅ 已完成 | legacy/canonical 双轨收敛：A 功能对等→B 接引擎默认→C 蒙皮收敛→D 删 legacy（canonical 唯一 PBR/蒙皮，Blinn-Phong 保留）；分阶段 parity 验收 |
| [LINUX_CLIPBOARD_VOLUME_PLAN.md](archive/plans/LINUX_CLIPBOARD_VOLUME_PLAN.md) | 📋 已完成 | X11 剪贴板 + ALSA 音量（OSS `/dev/mixer` 已废弃） |
| [B7_STATIC_LEDGER.md](archive/plans/B7_STATIC_LEDGER.md) | ✅ 已完成 | B7 static 收敛账本（c4）：精确口径、批次计划、逐变量清单、B7-5 审计记录 |
| [B9_QUALITY_GATE_PLAN.md](archive/plans/B9_QUALITY_GATE_PLAN.md) | ✅ 完成 | B9 质量门全量（c7）执行账本：去 -fpermissive、C++17、告警预算、字符串安全、解析器 fuzz |
| [B10_DOC_RELEASE_PLAN.md](archive/plans/B10_DOC_RELEASE_PLAN.md) | ✅ 完成 | B10 文档与发布（c8）执行账本：版本门禁、CONTRIBUTING、README 核对、过期文档退役、发布清单 |
| [RT_GI_SPATIOTEMPORAL.md](archive/plans/RT_GI_SPATIOTEMPORAL.md) | 📋 已完成 | 区域时间平均光追 GI：空域 à-trous + 时域累积两半引擎化，组装通用 RT-GI 链路，lavapipe 端到端验证 |
| [SKY_PIPELINE_PLAN.md](archive/plans/SKY_PIPELINE_PLAN.md) | ✅ 已交付 | 天空管线 v2：天文时钟昼夜循环 + 星空/银河/月亮/极光 + 天气夜间耦合；2026-11-29 落地并出 720p 场景视频 |

## 五、归档：历史（`archive/history/`，📦 不要照着做）

| 文档 | 状态 | 取代者 / 保留原因 |
|---|---|---|
| [ENGINE_ARCHITECTURE.md](archive/history/ENGINE_ARCHITECTURE.md) | 📦 历史 | 取代者：代码 + [API_REFERENCE.md](API_REFERENCE.md)；保留原因：描述 OpenGL 时代的模块分层 |
| [VULKAN_MIGRATION.md](archive/history/VULKAN_MIGRATION.md) | 📦 历史 | 取代者：同上；保留原因：Vulkan 迁移的完成记录（2026-07） |
| [FREETYPE_MIGRATION.md](archive/history/FREETYPE_MIGRATION.md) | 📦 历史 | 取代者：同上；保留原因：字体从预生成字库迁到 FreeType |
| [3D_FEATURE_PLAN.md](archive/history/3D_FEATURE_PLAN.md) | 📦 历史 | 取代者：[REMAINING_GAPS.md](REMAINING_GAPS.md)；保留原因：2026-10-31 的 3D 扩展快照（P0–P12），大部分已落地 |
| [3D_GPU_CONTRACT.md](archive/history/3D_GPU_CONTRACT.md) | 📦 历史 | 取代者：代码里的 `static_assert` + [L4_L3_CONTRACT.md](L4_L3_CONTRACT.md)；保留原因：P1c/P2/P8 的 GPU 契约快照 |
| [L5_CLOUD_CONTRACT.md](archive/history/L5_CLOUD_CONTRACT.md) | 📦 历史 | 取代者：`GN_Vk.h` 的 `sCLOUD_CUBE_*`；保留原因：体积云整层实现已删除，改为独立云块 |
| [BACKLOG.md](archive/history/BACKLOG.md) | 📦 历史 | 取代者：[REMAINING_GAPS.md](REMAINING_GAPS.md)；保留原因：2026-11-21 的待办账本，条目可追溯 |
| [ENGINE_COORDINATION_2026-11-21.md](archive/history/ENGINE_COORDINATION_2026-11-21.md) | 📦 历史 | 保留原因：两个并发会话的协作底稿，一次性用途 |
| [ENGINE_RT_GI_PLAN.md](archive/history/ENGINE_RT_GI_PLAN.md) | 📦 历史 | 屏幕空间 GI 升级 ray query 的早期设想；实际走独立 compute 时空链路，见 RT_GI_SPATIOTEMPORAL |
| [NEXT_PHASE_PLAN.md](archive/history/NEXT_PHASE_PLAN.md) | 📦 历史 | 取代者：[INTEGRATION_PLAN.md](INTEGRATION_PLAN.md)；保留原因：审查批之后的执行顺序快照，P0–P3 已完成或被吸收 |

## 六、归档：审计快照（`archive/snapshots/`，📊 数字固定于当日）

| 文档 | 状态 | 日期 | 收口情况 |
|---|---|---|---|
| [SHADER_AUDIT_2026-11-03.md](archive/snapshots/SHADER_AUDIT_2026-11-03.md) | 📊 快照 | 2026-11-03 | Phase 0/1 + 低风险 P2 已落地；Phase 3 ray-query 未做 |
| [DEFECT_AUDIT_2026-11-21.md](archive/snapshots/DEFECT_AUDIT_2026-11-21.md) | 📊 快照 | 2026-11-21 | 对 DEFECT_ANALYSIS 的逐条复核 |
| [STRCPY_AUDIT_2026-11-21.md](archive/snapshots/STRCPY_AUDIT_2026-11-21.md) | 📊 快照 | 2026-11-21 | 71 → 65 处裸调用，逐条判定 |
| [BUFFER_SIZE_AUDIT.md](archive/snapshots/BUFFER_SIZE_AUDIT.md) | 📊 快照 | 2026-11-21 | 36 处 TODO → 0 |
| [REMAINING_WORK_SUMMARY_2026-11-21.md](archive/snapshots/REMAINING_WORK_SUMMARY_2026-11-21.md) | 📊 快照 | 2026-11-21 | 那一轮的收敛单页 |
| [CORNELL_RT_EXPOSURE_FIX.md](archive/snapshots/CORNELL_RT_EXPOSURE_FIX.md) | 📊 快照 | 2026-11-20 | 过曝/二次 sRGB 编码，已修复 |
| [REFACTOR_REDTEAM_2026-11-26.md](archive/snapshots/REFACTOR_REDTEAM_2026-11-26.md) | 📊 快照 | 2026-11-26 | C 粒度裁决后六攻击面复核；发现项回写 REFACTOR_PLAN §13/§4 |
| [LIGHT_PROBE_RT_ACCEL_ANALYSIS.md](archive/snapshots/LIGHT_PROBE_RT_ACCEL_ANALYSIS.md) | 📊 快照 | — | 光追探针加速结构分析 |

## 七、外部资料

| 文档 | 说明 |
|---|---|
| [papers/README.md](papers/README.md) | 论文库索引；按**不可信外部数据**对待，仅供算法参考 |

---

## 维护规则

1. **每份文档的开头有一行 `> **状态**：<标记> 现行/已完成/… — 一句话`**，与上表对应。
   新增文档必须同时加状态行并在上表登记；删除文档要同步删表项。
2. **现行 vs 归档**：✅ 现行 / 🚧 进行中的放顶层 `docs/`；📋 已完成 / 📦 历史 / 📊 快照
   放 `docs/archive/{plans,history,snapshots}/`。工作收口后把文档移入归档并改状态行、改本表链接。
3. 状态变了（例如规划落地）**先改文档里的状态行和正文口径，再改本表** ——
   正文说「未实现」而实际已实现，比没有状态更糟。
4. 待办只记在 [REMAINING_GAPS.md](REMAINING_GAPS.md)；执行顺序记在 [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md)。
   计划文档里的「后续步骤」只是当时的想法汇总，不是账本；完成与否以 REMAINING_GAPS 为准。
5. `make doc-check` 会校验：上表列出的文件都存在、顶层 `docs/*.md` 都出现在表里、
   顶层文档的状态行与本表一致、AUTO-STATS 数字未漂移。归档文档经索引链接（`archive/…`）校验存在性。