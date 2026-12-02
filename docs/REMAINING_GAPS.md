# 剩余缺口清单（2026-11-25 盘点）

> **状态**：✅ 现行 — **当前唯一待办账本**：缺口按「可做 / 已交付未启用 / 需资产 / 需桌面」标记。
>
> 2026-11-29 起，未接入实现的分步执行计划见 [INTEGRATION_PLAN.md](INTEGRATION_PLAN.md)（Phase 0–2）。本文是账本，INTEGRATION_PLAN 是执行桥。

这份清单把 P0–P6 规划之外、以及各轮视频制作时**明确留档未做**的项汇总起来，
按"能否在没有外部资产的容器里落地 + 是否可自动验收"排序。

> 2026-11-26 补充：C5–C7、B8 为缺陷审查批分析新增；D4 修正。**执行顺序见 `INTEGRATION_PLAN.md`**（NEXT_PHASE_PLAN 已冻结为历史）。

标记：
- **[可做]** 纯 CPU 或现有 GPU 能力即可完成，能写单测/gpuCheck；
- **[需资产]** 需要真实 MMD/GLB/贴图才能验证；
- **[需桌面]** 需要真 GPU 桌面、逐像素基线或 RenderDoc；
- **[大改]** 涉及新的渲染管线或数据结构，工作量 ≥ 1 天。

---

## A. 编辑器与交互（本轮重点）

| # | 缺口 | 现状 | 影响 | 标记 |
|---|---|---|---|---|
| A1 | ~~Gizmo 未接真实输入~~ | ✅ 2026-11-25 完成：`gizmoRayFromScreen` + `cGIZMO_INTERACTION`（Begin/Drag/End/Hover） | — | 已完成 |
| A2 | ~~无吸附~~ | ✅ 2026-11-25 完成：`sGIZMO_SNAP` + `snapTranslate/snapRotate/snapScale` | — | 已完成 |
| A3 | ~~无多选 / 对象列表~~ | ✅ 2026-11-25 完成：`cSCENE` 增加选择集（Select/Toggle/AddToSelection/Primary），并在 Remove/Clear 时同步清理 | — | 已完成 |
| A4 | ~~无撤销/重做~~ | ✅ 2026-11-25 完成：`cUNDO_STACK`（快照式变换命令 + undo/redo + 容量裁剪） | — | 已完成 |

## B. 渲染

| # | 缺口 | 现状 | 影响 | 标记 |
|---|---|---|---|---|
| B1 | ~~IBL 强度不可连续调节~~ | ✅ 2026-11-25 完成：`GN_VkSetGIIntensity(scale, specularRatio)`，复用 `indirect[0]/[1]` | — | 已完成 |
| B2 | ~~点光/聚光无阴影~~ | ✅ 2026-11-25 完成：cube shadow map（单光源 6 面）+ `samplerCube` binding 12 + `GN_VkCubeShadow{Begin,FaceBegin,FaceEnd,End}` | — | 已完成 |
| B3 | ~~CPU 剔除是瓶颈~~ | ✅ 2026-11-25 **实测后判定不需要 GPU 剔除**：瓶颈是 `computeWorldAABB` 每帧全量顶点变换，加缓存复用后端到端快 8x（1 万实体 7.1→0.88 ms，占预算 42.5%→5.3%） | 5 万实体仍需 10 ms，但瓶颈已转到排序 + LOD 选级 | [已量化·不做] |
| B4 | ~~无遮挡剔除~~ | ✅ 2026-11-25 交付 `cHIZ`；2026-11-29 接入 `cSCENE`（`UpdateDepthBuffer`/`SetOcclusionCulling`/`LastOccludedCount`，INTEGRATION_PLAN P0.3） | 默认关闭（当前场景 overdraw 仅 1.06x，密集场景才值得）；性能收益需真实 GPU 实测 | [已接入·默认关] |
| B6 | ~~cube shadow 的 PCSS 软化~~ | ✅ 2026-11-25 完成：阻塞物搜索 + 半影估计 + PCF；光源物理半径走 `coneAngles.z` | — | 已完成 |
| B7 | ~~多光源 cube shadow 选灯~~ | ✅ 2026-11-25 完成：**层号按注册顺序固定分配**（`assignCubeShadowLayers`，与相机无关）+ 评分选灯 `pickCubeShadowLights`（排名只用于选谁，不当层号）。曾经的「轮转」做法已删除——它会让影子随视角闪进闪出 | — | 已完成 |
| B5 | `sMATERIAL::aEmissive` 已打通 ✅ | 2026-11-25 完成 | — | 已完成 |
| B8 | ~~多层渲染管线 GPU 全路径（P4–P6）~~ | ✅ 2026-11-29 落地：`vkRenderQueue`（`GN_VkFlushLayer`/`FlushShadowLayer`/`FlushGBufferLayer`/`FlushMixedLayer`）+ `vkBindingLayoutGpu` + `vkShaderProgramGpu`（热重载）+ `vkSkinCanonical`（蒙皮 set2，与 legacy 逐位一致）；gpuCheck `layer.*`/`shader.*`/`path.deferred.mixed`/`skin.canonical.*`（INTEGRATION_PLAN P1.1–P1.3 ✅） | 双轨清理 ✅ 已完成（A 功能对等 / B 接引擎 / C 蒙皮收敛 / D 删 legacy，见 `DUAL_TRACK_CLEANUP_PLAN.md`）：canonical 成唯一 PBR/蒙皮路径，legacy `GN_VkDraw3DPBR`/`GN_VkDraw3DSkinned`/`Ssbo` + `gn3d_pbr`/`gn3d_skinned` 着色器删除（-5781 行）；Blinn-Phong `GN_VkDraw3D` 保留。gpuCheck 159/0、单测 1011/0 | [已完成] |
| B9 | ~~天空管线 v2（昼夜/星空/月/极光/天气夜耦合）~~ | ✅ 2026-11-29 完成：`skyClock`/`starCatalog`(BSC5 V≤5.0)/`skyEnvironment` 快照 + `vkNightSky` 星图 cubemap + `skyNight.glsl`；IBL 重烘挂 PreFrame；`make skyShowcaseVideo` 出 720p×810 帧 mp4 | gpuCheck 天空站点 ✅ 已加（`gpuCheckSky.cpp`：sky.day/night/aurora/auroraDelta；auroraDelta 极光开=121681 绿像素/关=0，隔离极光贡献防压暗回归）；站点末尾恢复默认曝光/夜空/雾避免污染后续 | 已完成 |

| B10 | ~~canonical PBR 每帧索引 arena 溢出静默丢 draw（DA-1130-01）~~ | ✅ 2026-11-30 修复：arena 动态增长（`growArena` 建 ≥2× 新缓冲 + 拷贝已上传区段 + 旧缓冲入退休表帧首释放），溢出不再静默丢几何；扩容失败一次性告警。clothDemo rc 4→0（绿布 2448/橙布 3786 恢复）；gpuCheck `path.engineCanonical.arenaOverflow`（460 离屏立方体 16596 索引超旧上限，末位中心红立方体仍画出） | — | 已完成 |
| B11 | ~~2D 批表 255 上限丢几何 + 顶点缓冲扩容 UAF（DA-1130-05/06）~~ | ✅ 2026-11-30 修复：批表改动态 vector + 逐批重绑管线（混合模式逐批正确），五处 flush 收口 `FlushVertexBatch`；顶点缓冲扩容入退休表帧首释放 + 失败返回 false。gpuCheck `2d.batchMany.normal/bright`、`2d.vbufGrow`（164→167/0） | — | 已完成 |
| B12 | 2D 混合模式补全（DA-1130-07） | ✅ 2026-11-30 补 DST_ALPHA_MASK(14)/BLACK_MASK(5) 两管线 + 修混合逐批正确性（BatchSwitchPipeline + lastBlendMode 帧首重置）；gpuCheck `2d.blend.*` | 余 9 种 Photoshop 类（柔光/反差/强光等）原始公式不可考，需规格或着色器数学，暂 fallback NORMAL | [部分完成] |
| B13 | 2D 方向性 alpha 渐变（DA-1130-08） | ✅ 2026-11-30 修 Draw2DAlphaDirection（纯色绘制方向 alpha 渐变，UI 透明条/淡入）；gpuCheck `2d.alphaGradient.*`。纠正：公共 ImageDrawDitherBlur 早已实现并被 UI 使用（原报告误判空壳） | vkDraw2d 内 ImageDrawDitherBlur(int)/TextDraw 为无调用者死 stub（保留，ABI） | [已完成] |
| B14 | ~~UI 排版 256 行/列栈缓冲溢出（DA-1130-09）~~ | ✅ 2026-11-30 修复：行计数改饱和类型 sROW_COUNTER（++/赋值饱和 255，杜绝 uint8 回绕致 jnums2[jnum-1] 下溢）；≤255 行逐位不变。testLayout 4 例 + make asan 无越界，单测 1023/0 | 中期动态化解除 256 限制可选（UI_FIX_PLAN） | [已完成] |
| B15 | UI 文件浏览器图标（DA-M3） | 核实纠正（2026-11-30）：texture[] 是 OpenGL 遗留字段、Vulkan 零引用，绘制走 texnum+texID 图集；GN_UiFBrowser.cpp:593 跳过合并本就正确，非代码缺陷 | 仅缺 fileicon 资产做视觉验收（并入 Phase 2） | [非缺陷·需资产] |

## C. 场景 / 物理 / 角色

| # | 缺口 | 现状 | 影响 | 标记 |
|---|---|---|---|---|
| C1 | ~~相机跟随未接线~~ | ✅ 2026-11-25 完成：`cENTITY::BuildCameraTarget`（角色 > 网格 > 拒绝） | — | 已完成 |
| C2 | ~~角色不推动态刚体~~ | ✅ 2026-11-25 完成：`cCHARACTER::SetPhysicsWorld` + 位置分离 + 速度传递；`cPHYSICS_WORLD::QueryBodiesAABB` | — | 已完成 |
| C3a | ~~root motion~~ | ✅ 2026-11-25 完成：`cROOT_MOTION_EXTRACTOR` + `cCHARACTER::ApplyRootMotion` + 循环回绕补偿 | — | 已完成 |
| C3b-IK | ~~两骨 IK~~ | ✅ 2026-11-25 完成：`solveTwoBoneIK`（余弦定理 + 极向量）+ `cIK_SOLVER`（骨架取链）+ `GNg::QuatMul` 提升到数学库 | — | 已完成 |
| C3b-布娃娃 | ~~布娃娃~~ | ✅ 2026-11-25 完成：`cRAGDOLL`（骨架→球体链 + distance 关节 + 不互撞组）+ `SyncPose`；13 例单测 + 演示 | 无可视骨架连线/关节角限制，见下 | [已交付·有边界] |
| C4 | ~~台阶抬升是"抬-移-落"~~ | ✅ 2026-11-25 完成：`sweepCapsuleAgainstTriangles`（保守推进 + 二分）+ `cCHARACTER::stepUpSwept`（可开关，默认开）；2026-11-26 精度修复（精确距离 + 半径有界探针，DA-1126-07/08） | — | 已完成 |
| C5 | ~~布料自碰撞 / 连续碰撞 / 动态碰撞体~~ | ✅ 2026-11-29 自碰撞（`solveSelfCollision` 空间哈希 + 非相邻互推，P1.6）+ GPU 桥接 `GN_VkClothDrawCpu`（P1.9）；✅ 2026-11-30 CCD（`aContinuousCollision` 默认关：球解析线段求交 + 胶囊/网自适应采样扫掠）+ 动态碰撞体反推（`addDynamicSphereCollider` 球心跟随刚体 + 接触反推冲量 `-质量·修正/h` 双向耦合，默认静态不变） | — | 已完成 |
| C6 | ~~布娃娃关节角限制~~ | ✅ 2026-11-29 锥限关节 `eJOINT_CONE_LIMIT`（角速度锥投影 + Baumgarte 误差校正），布娃娃胶囊模式可启用（`aUseConeLimits`，默认关）（INTEGRATION_PLAN P1.7）；✅ 2026-11-30 twist 绕轴限制补齐（`aTwistLimit` swing-twist 分解 ± 限角，默认 π 不限既有行为不变；4 单测正/负钳回/限内自由/默认不限） | — | 已完成 |
| C7 | ~~物理三角网尖刺/边-边接触~~ | ✅ 2026-11-29 完成：`spikeVertexContact`（三角顶点扎盒）+ `segmentSegmentDistanceSq`（12 棱边-边最近距离）（INTEGRATION_PLAN P1.8） | — | 已完成 |

## D. 资产与验证

| # | 缺口 | 标记 |
|---|---|---|
| D1 | 真实 MMD/GLB 模型下的画面确认（仓库 `.gitignore` 掉了所有资产） | [需资产] |
| D2 | 逐像素基线截图（桌面 GPU） | [需桌面] |
| D3 | ~~混合树 / 动画层遮罩~~ | ✅ 2026-11-25 完成：`cANIM_BLEND_1D`（1D 混合空间 + 相位同步）+ `cANIM_LAYER_STACK`（关节遮罩覆盖）+ `cANIM_CONTROLLER` 接线 | 已完成 |
| D4 | ~~代码提交（容器内无 GitHub 凭据）~~ ✅ 2026-11-26：deploy key 建好，容器内可直接 push（`e2ce1c2`、`620bd0e` 已推） | 已完成 |

---

## 第一阶段完成情况（2026-11-25）

| 项 | 交付 | 验收 |
|---|---|---|
| A1 Gizmo 输入 | `GN_Gizmo.h`：`gizmoRayFromScreen`、`sGIZMO_DRAG_STATE`、`cGIZMO_INTERACTION{Begin,Drag,End,Hover}` | `testGizmo.cpp` 新增 11 例（射线 4 + 拖拽 5 + hover/miss 2） |
| A2 吸附 | `sGIZMO_SNAP`、`snapToStep/snapTranslate/snapRotate/snapScale` | 新增 5 例（关闭/round/全分量/总角度/乘性步进） |
| B1 IBL 强度 | `GN_VkSetGIIntensity(scale, specularRatio)` | 编译 + 用于演示视频 |
| C1 相机跟随 | `cENTITY::BuildCameraTarget(out, heightOffset)` | `testEntity.cpp` 新增 4 例（优先级 + 端到端跟随） |

数字：`make unit` 625 → **643**（+18）；`gpuCheck` 120/0；`smoke` 7/7；`ci` 全绿。
演示视频：`examples/gizmoInput`（`make gizmoInput`），10 s，走**完整鼠标链路**。

## 第二阶段完成情况（2026-11-25）

| 项 | 交付 | 验收 |
|---|---|---|
| A3 选择集 | `cSCENE`：`Select/Toggle/AddToSelection/SelectByIndex/IsSelected/Primary/ClearSelection` | `testEditCommand.cpp` 5 例 |
| A4 撤销栈 | `cUNDO_STACK` / `sTRANSFORM_STATE` / `sEDIT_COMMAND`（`GN_EditCommand.*`） | 12 例 |

数字：`make unit` 643 → **660**（+17）；`gpuCheck` 120/0；`smoke` 7/7；`ci` 全绿。
演示视频：`examples/undoDemo`（`make undoDemo`），12 s。

### 为什么这一轮没做 B2（点光/聚光阴影）

评估过，结论是**这一轮不该动**：

- 现有 `shadowImage` 是 4 层 array（CSM 用满），加 cube shadow 要新建 6 面 image +
  6 个 framebuffer + 独立 render pass；
- 采样要新增 `samplerCube`，意味着 **PBR 的 descriptor layout 从 12 个 binding 变 13 个** ——
  这会改动所有 PBR 管线的描述符契约（`gpuCheck` 里有 binding 数量与槽位断言）；
- 着色器里 `shadowType ∈ [1.5, 2.5)` 的分支目前是空的，要写完整的 cube 面选择 + 双面剔除。

这是一整天的独立工作，且中间状态（binding 加了但采样没写完）会让现有 116~120 条
GPU 站点全部有风险。所以先把"纯 CPU、可完整单测"的两项做掉，B2 留给单独一轮。

### 下一阶段候选（2026-11-25 第二阶段当时的状态，已过期）

这一节是当时的判断，保留下来是为了对照后来的结果 —— **不要再照着它排期**：

1. ~~B2 点光/聚光阴影~~ → 已完成（cube shadow array，24 层）。
2. ~~C2 角色推动态刚体~~ → 已完成。
3. ~~GPU 侧剔除~~ → 实测后判定**不需要**：瓶颈不在剔除算法，而在每帧重算世界 AABB（B3）。
4. **D1 真实资产验证** → 仍未做，需要外部模型（当前唯一阻塞项之一）。

现行状态见本文顶部的 A/B/C/D 表；新增缺口请直接加进对应表。
