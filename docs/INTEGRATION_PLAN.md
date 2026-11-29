# 未接入实现整合规划

> **状态**：🚧 规划（大部分已执行）— 2026-11-29 审计。把引擎中已实现但未接入主渲染路径的模块、以及明确标记未实现的功能，统一整理为可执行的分阶段计划。取代 `NEXT_PHASE_PLAN.md` 的排序职能（该文件冻结为历史）。
> **执行进度**：Phase 0 全 ✅；Phase 1 全 ✅（P1.1/P1.2/P1.3 多层管线 GPU 全路径 + 蒙皮 canonical + P1.4 DDGI 探针动态化 + P1.5–P1.10 物理/布料/软体/glTF 透明）；多层管线双轨清理 ✅（canonical 唯一 PBR/蒙皮，见 DUAL_TRACK_CLEANUP_PLAN）；剩 Phase 2（需真机/资产）。

本文只排**顺序、接入点与验收**，不复制设计依据。设计依据在对应 PLAN 文档；
缺口条目在 `REMAINING_GAPS.md`；本文是两者的**执行桥**。

> 审计基线：提交 `f8a1efb`（单测 955/0、gpuCheck 129/0、smoke 13/0）。

---

## 0. 审计范围与方法

对 `src/` 全量扫描以下信号：
- 代码内 `TODO/FIXME/未实现/未接入/stub` 标记；
- 模块有完整实现与引擎 API 但调用方只有 `tests/`；
- 头文件/文件头声明的边界（"刻意取舍"也计入，但标注性质）；
- 规划文档里标 `planned` 但代码无对应的项。

排除：已在 `REMAINING_GAPS.md` 标 ✅ 已完成的项；已被取代的 `📦 历史` 文档里的设想。

---

## 1. 审计结果总表

每项给出：模块 → 调用方现状 → 缺失的接入点 → 可操作性分类。

> 本表为审计基线（`f8a1efb`）快照；行内 ✅ 标注已落地项，**执行进度以 §2 Phase 表为准**。

### A. 已实现但未接入引擎主渲染路径

| # | 模块 | 实现位置 | 当前调用方 | 缺失接入点 | 操作性 |
|---|---|---|---|---|---|
| A1 | RT-GI 全链路（trace + à-trous 时空去噪） | `vkRtGi.cpp` / `vkRtDenoise.cpp` / `vkRtTemporal.cpp` / `vkRayQuery.cpp` | `tests/cornellBox/`、`tests/gpu/gpuCheck3D.cpp` | 主渲染路径不调用 `GN_VkRtGi*`；`GN_VkRtGiOutput()` 结果无人消费；demo 不构建场景 AS | 容器可验（lavapipe 端到端已通） |
| A2 | Hi-Z 遮挡剔除 `cHIZ` | `GN_HiZ.h/.cpp` | `tests/unit/testHiZ.cpp` | `cSCENE::PrepareRender` 不查询遮挡；绘制路径不调 `IsOccluded` | 容器可验（纯 CPU） |
| A3 | 多层渲染管线 GPU 侧 P4–P6 | CPU 契约 `GN_RenderPipeline` / `GN_RenderQueue` 完整 | ✅ `vkRenderQueue` 层队列执行器（前向/阴影/G-Buffer/混排）+ `vkShaderProgramGpu` 热重载 | 已落地（P1.1–P1.3 ✅）；蒙皮 canonical + 双轨清理 ✅（canonical 唯一） | ✅ 已接入 |
| A4 | DDGI 探针动态更新 | Cornell 测试 `gn_cornell_probe_update.comp` + `GN_3DprobeUpdate.*` | `tests/cornellBox/` | 引擎 `vkProbe.cpp` 只填一次静态 SH9；主渲染循环不触发动态更新 | 需设计 |
| A5 | SSGI 时域累积 | `vkSsgi.cpp` 内 `recordSsgiPasses` 已调时域 pass | 引擎代码内，但 **默认关闭** | `GN_Vk.ssgiTemporalEnabled=false`；demo 不启用；无公开 API 给场景层开关 | 容器可验 |

### B. 明确标记未实现 / 降级处理

| # | 功能 | 标记位置 | 现状 | 操作性 |
|---|---|---|---|---|
| B1 | CUBICSPLINE 动画插值 | `GN_3Danim.h:10,30` | 只支持 STEP/LINEAR；glTF CUBICSPLINE 通道跳过 | 容器可验（纯 CPU） |
| B2 | Morph Target / Blend Shape | `GN_3Dasset.cpp:290` | glTF morph 权重通道 `continue` 跳过 | 容器可验（纯 CPU） |
| B3 | glTF BLEND 透明排序 | `GN_3Dasset.h:91` | BLEND 降级为 MASK；无透明排序/双 pass | 需设计 |
| B4 | 布料自碰撞 / 连续碰撞 / 动态碰撞体 | `GN_3Dcloth.cpp` 文件头 | 离散碰撞、静态碰撞体、无自碰撞 | 需设计 |
| B5 | 布娃娃关节角限制 | `GN_Ragdoll.h:29` | distance 关节无角限制 | 需设计 |
| B6 | 物理三角网尖刺/边-边接触 | `GN_PhysicsMesh.cpp` 文件头 | 只处理盒角穿透三角形正面 | 需设计 |
| B7 | 2D 内存线段绘制 | `GN_2D.h:166` | `该功能还未实现` | 容器可验（纯 CPU） |
| B8 | PMX SoftBody 物理 | `pmxSoftBody.cpp` | 解析已补全，未接入布料/物理模拟 | 需设计 |
| B9 | 布料 GPU 上传与绘制 | `GN_3Dcloth.cpp` 文件头 | CPU 模拟完整，GPU 绘制路径未接入（留 P8/P9） | 需设计 |

### C. 接入但有边界问题

| # | 功能 | 问题 | 操作性 |
|---|---|---|---|
| C1 | GPU 调试线绘制 | 真机 `cull.debugLine` 0 像素；校验层显示描述符集在引用中被 update/destroy | 需真机 + RenderDoc |
| C2 | UI 文件图标纹理合并 | Vulkan 适配显式跳过（`GN_UiFBrowser.cpp:586`），`assets/fileicon/` 不存在 | 需资产 |

---

## 2. 分阶段执行计划

### Phase 0：容器内可推进（lavapipe / 纯 CPU 可验）

> 排序原则：先做"已有完整实现只需接线"的，再做"需要补实现但纯 CPU"的。

| 步 | 项 | 对应审计 # | 接入点 / 实现内容 | 验收 | 设计依据 | 量级 |
|---|---|---|---|---|---|---|
| P0.1 ✅ | RT-GI 接入主渲染路径 | A1 | 在 `GN_VkSSGIPass` 或新增 `GN_VkRtGiPass` 里调 `GN_VkRtGiRender`；demo 场景调 `GN_VkRayQueryBeginScene/AddMesh/EndScene` 构建 AS；`GN_VkRtGiOutput()` 接到延迟合成 binding | lavapipe 端到端：demo 场景 nonBlack > 0；gpuCheck 无回归；`GN_VkRayQuerySupported()=false` 时走 SSGI 回退 | `RT_GI_SPATIOTEMPORAL.md`、`ENGINE_RT_GI_PLAN.md` §2.2 | 中 |
| P0.2 ✅ | SSGI 时域默认开关与场景 API | A5 | 引擎侧已接入（recordSsgiPasses）；demo 走前向不用延迟，属架构决策。新增 `GN_VkSetSsgiTemporal(bool)` 已有但 demo 不调；给 `cSCENE` 或 `cENTITY` 加 GI 质量档位 API | demo 开启后时域生效（gpuCheck 站点）；关闭时无回归 | `RT_GI_SPATIOTEMPORAL.md` §P3 | 小 |
| P0.3 ✅ | Hi-Z 接入场景剔除 | A2 | `cSCENE::PrepareRender` 在视锥剔除后加 Hi-Z 遮蔽测试；加 `SetOcclusionCulling(bool)` 开关与 overdraw 阈值 | 单测：密集场景剔除率 > 空旷场景；gpuCheck 无回归 | `REMAINING_GAPS.md` B4 | 小 |
| P0.4 ✅ | CUBICSPLINE 动画插值 | B1 | `sANIM_CLIP::sample` 加 CUBICSPLINE 分支（Hermite 三次插值）；`eANIM_CUBIC` 枚举；glTF 导入不再跳过 | 单测：CUBICSPLINE 曲线采样值与解析解一致；现有 LINEAR/STEP 无回归 | glTF 2.0 规范 §4.3 | 小 |
| P0.5 ✅ | Morph Target 导入与采样 | B2 | `sMESH` 加 morph target 数据（目标顶点偏移 + 权重）；`cANIM_CONTROLLER` 加 morph 权重通道；glTF 导入解析 `weights` | 单测：导入后 morph count/weights 正确；采样插值后顶点偏移方向正确 | glTF 2.0 规范 §3.7 | 中 |
| P0.6 ✅ | 2D 内存线段绘制 | B7 | 按 `GN_2D.h:166` 注释实现：线段光栅化到 2D 数组内存 | 单测：水平/垂直/斜线/线宽/裁剪框 | `GN_2D.h` 函数签名 | 小 |

### Phase 1：需先出设计再动手

> 这些项不是"接一根线"，而是需要新的算法/数据结构/管线变更。
>
> **进度（2026-11-29）**：P1.5–P1.10 已落地（物理/布料/软体组 + glTF 透明）。
> 剩 P1.1/P1.2/P1.3（多层管线 GPU 组）与 P1.4（DDGI 探针动态化）。
> 门禁：单测 955→1010（+55）、gpuCheck 129→145（+rt.giPass、cloth.drawCpu、binding.*3、layer.*7、shader.*3、path.deferred.mixed），均 0 失败。
> 多层管线组 P1.1/P1.2/P1.3 全✅：P2b canonical 布局、P3 多着色器（R1）、P4 逐物体多 pass（R3：阴影/G-Buffer/前向/描边/透明）、P5 热重载（R5）、P6 延迟前向混排（`GN_VkFlushMixedLayer`）。剩蒙皮 canonical 迁移（P6 另一半，独立）。
> 已知边界：lavapipe 阴影深度绝对值回读偏 0（几何存在性可验，精确深度需真机）。执行器已支持完整 VkVertex3D（`aVertexStride` 0/12=vec3、44=VkVertex3D，前向统一 stride 44）；描边宽度参数化（材质 `aCustom[0].x`→push `override0.x`，默认 1.4）；混排前向趟 MSAA（preload 采样延迟背景入 MSAA + resolve 到 hdrImage，gpuCheck `path.deferred.mixed.msaa` 边缘中间色验收）。

| 步 | 项 | 对应审计 # | 设计要点 | 验收 | 设计依据 | 量级 |
|---|---|---|---|---|---|---|
| P1.1 ✅ | 多层管线 P4：逐物体多 pass | A3 | `vkRenderQueue` GPU 层队列执行器：`GN_VkFlushLayer`（前向不透明/描边/透明）+ `GN_VkFlushShadowLayer`（4 级 cascade，binding12）+ `GN_VkFlushGBufferLayer`（3 MRT）；层掩码三层回退 + 逐层程序覆盖 + opaque/overlay/blend 深度变体 | gpuCheck `layer.multiPass/shadow.cascades/gbuffer.mrt/outline/blend`；现有站点无回归 | `MULTILAYER_RENDER_PIPELINE_PLAN.md` §5 | ≥1 天 |
| P1.2 ✅ | 多层管线 P5：外部 SPIR-V 热重载 | A3 | `vkShaderProgramGpu`：磁盘加载→校验→自有存储→建管线→原子注册；`ReloadShaderProgramGpu` 原地换 aDesc/aRuntime（地址稳定），旧管线按帧回收；外部程序与内置共用 `sLAYER_RUNTIME` 经 `GN_VkFlushLayer` 绘制 | gpuCheck `shader.external.load/invalid`、`shader.reload`（地址不变+内容切换） | `MULTILAYER_RENDER_PIPELINE_PLAN.md` §5 | 中 |
| P1.3 ✅ | 多层管线 P6：延迟/前向混排 | A3 | Q3 已解（前向/G-Buffer 深度同用 depthFormat）；`GN_VkFlushMixedLayer` + mixedRenderPass（LOAD hdr 颜色 + LOAD gDepth 深度，单采样），前向物体深度测试 against G-Buffer 深度。设计见 `MIXED_DEFERRED_FORWARD_DESIGN.md` | gpuCheck `path.deferred.mixed`：更近前向覆盖延迟（红主导）、更远被遮（绿主导） | `MULTILAYER_RENDER_PIPELINE_PLAN.md` §5 | ≥1 天 |
| P1.4 ✅ | DDGI 探针动态化 | A4 | Cornell DDGI 异步更新（Stage 2d）已实现：`cornellGpuRt` 预算调度 + update compute + temporal hysteresis + 切光重传重置；`cornellGpuRtProbe` 加探针异步验收段，`make cornellProbeCheck` 门禁 | 探针异步：ageMax>0、预算分批 vs 全量 DC diff=0（<1e-3）、重传 age 归零 384/384 | `PROBE_BAKE_PLAN.md` §10.3 | 中 |
| P1.5 ✅ | glTF BLEND 透明排序 | B3 | 按 AABB 中心到相机距离排序 BLEND 材质；双 pass（先不透明再透明）或 OIT | 单测：排序顺序正确；gpuCheck：透明物体不穿模 | `GN_3Dmodel.h:136`（已有 `DrawPBRSorted`） | 中 |
| P1.6 ✅ | 布料自碰撞 | B4 | 空间哈希网格 + 点对点互推 | 单测：叠布不互穿；确定性 | `REMAINING_GAPS.md` C5 | ≥1 天 |
| P1.7 ✅ | 布娃娃关节角限制 | B5 | 带角限制的球窝关节求解器替代 distance 关节 | 单测：膝盖不反向弯 | `REMAINING_GAPS.md` C6 | ≥1 天 |
| P1.8 ✅ | 物理三角网尖刺/边-边 | B6 | 三角形顶点在盒内的检测 + 边-边最近距离 | 单测：尖刺场景不漏 | `REMAINING_GAPS.md` C7 | ≥1 天 |
| P1.9 ✅ | 布料 GPU 上传与绘制 | B9 | `vkClothDraw.cpp` 接入布料顶点缓冲；compute 结果上传 + 绘制管线 | gpuCheck：布料可见且形变正确 | `GN_3Dcloth.cpp` P8/P9 | 中 |
| P1.10 ✅ | PMX SoftBody 物理 | B8 | 通用任意三角网 XPBD 软体 `GN_3DsoftBody` + PMX 适配 `mmd/pmxSoftBodySim`（v1 近似，不复刻 Bullet cluster/空气动力学） | 单测：约束计数/固定点/下落确定性/PMX pin·mass 生效 | `pmxSoftBody.cpp` | 中 |

### Phase 2：需资产或真机

| 步 | 项 | 对应审计 # | 阻塞 | 解锁条件 |
|---|---|---|---|---|
| P2.1 | GPU 调试线 0 像素修复 | C1 | 需 RenderDoc 或校验层定位描述符集 invalid 时机 | 真机 GPU + RenderDoc |
| P2.2 | UI 图标纹理合并 | C2 | 缺 `assets/fileicon/` | 提供图标资产 + GPU |
| P2.3 | DDGI 探针视觉验收 | A4 | lavapipe 可验数值，视觉需真机 | 真机 GPU |
| P2.4 | RT-GI 视觉验收 | A1 | lavapipe 可验 nonBlack，逐像素需真机 | 真机 GPU + 逐像素基线 |
| P2.5 | BLEND 透明排序视觉验收 | B3 | 半透明效果需真机对比 | 真机 GPU |

---

## 3. 与现有文档的关系

| 现有文档 | 关系 |
|---|---|
| `REMAINING_GAPS.md` | 缺口账本。本文完成后，`REMAINING_GAPS.md` 的 A/B/C/D 表里对应条目加 `→ INTEGRATION_PLAN Px` 交叉引用 |
| `NEXT_PHASE_PLAN.md` | 冻结为历史。本文取代其排序职能；该文件的 P0–P3 已完成或被本文吸收 |
| `RT_GI_SPATIOTEMPORAL.md` | RT-GI 实现记录。本文 P0.1 引用其 §架构与验收数据 |
| `MULTILAYER_RENDER_PIPELINE_PLAN.md` | 多层管线设计。本文 P1.1–P1.3 引用其 §5 |
| `PROBE_BAKE_PLAN.md` | 探针设计。本文 P1.4 引用其 §10.3 |
| `ENGINE_RT_GI_PLAN.md` | 📦 历史设想。本文 P0.1 参考其 §2.2 冻结契约但实际架构走 compute 链路 |

---

## 4. 验收门禁

每个步骤完成后跑以下门禁（与仓库现有 `make ci` 一致）：

```bash
make check          # 单测 + smoke
make doc-check      # 文档索引/状态行/统计数字
make spv-check      # SPIR-V 着色器校验
make lint-strict    # 分层 lint
make warnings       # 编译告警预算
```

涉及 GPU 的步骤加跑：
```bash
make gpuCheck       # lavapipe GPU 站点（当前 129 站）
```

---

## 5. 维护规则

1. 完成一步：先改 `REMAINING_GAPS.md` 对应条目标 ✅，再在本文标 ✅ 与日期；
2. 本文不新增缺口条目——新缺口进 `REMAINING_GAPS.md`，新审计项进本文 §1 总表；
3. `make doc-check` 校验本文状态行与索引一致；
4. Phase 间无硬依赖，但建议按 Phase 0 → 1 → 2 顺序推进（容器可验的优先）。
