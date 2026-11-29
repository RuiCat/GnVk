# 双轨清理规划（legacy / canonical 收敛）

> **状态**：✅ 已完成 — 2026-11-30。双轨清理 A/B/C/D 全部落地：canonical 成引擎唯一 PBR/蒙皮路径，legacy `GN_VkDraw3DPBR`/`GN_VkDraw3DSkinned`/`Ssbo` + `gn3d_pbr`/`gn3d_skinned` 着色器删除（-5781 行），Blinn-Phong `GN_VkDraw3D` 保留。gpuCheck 159/0、单测 1011/0。本文保留各阶段裁决与踩坑留档（D4 绕序对齐、D5 重烘悬垂绑定/极光曝光回归修复见 CHANGELOG 2026-11-30）。

> 设计依据：`MULTILAYER_RENDER_PIPELINE_PLAN.md`（canonical 契约）、`MIXED_DEFERRED_FORWARD_DESIGN.md`（混排）。缺口账本 `REMAINING_GAPS.md` B8「双轨清理待做」。本文是 B8 的执行规划。

---

## 0. 现状：双轨不是「两套都在用」，而是「canonical 还没接引擎」

必须先说清这个事实，否则清理会被误判成「删掉重复代码」：

| 轨 | 前向 | 蒙皮 | 绑定布局 | 调用方 |
|---|---|---|---|---|
| **legacy（引擎默认）** | `GN_VkDraw3D` / `GN_VkDraw3DPBR`（`vk3dForward.cpp`） | `GN_VkDrawSkinnedAuto`（`vkSkinnedDispatch`）→ UBO `GN_VkDraw3DSkinned` / SSBO `GN_VkDraw3DSkinnedSsbo` | 各模块自建（`vkSkinSsbo` set0 binding0+1 等） | `GN_3Dmodel.cpp`、`imoScene`、大量 gpuCheck |
| **canonical（仅测试）** | `vkRenderQueue` `GN_VkFlushLayer`/`FlushMixedLayer` + `vkLayerDraw` | `GN_VkDraw3DSkinnedCanonical`（set2 骨 SSBO） | `vkBindingLayoutGpu`（统一表） | **只有 gpuCheck**（`gpuCheckBinding`/`gpuCheckShader`/`gpuCheckSkinCanonical`） |

**关键结论**：
1. canonical 执行器**没有接入引擎默认帧编排**——`GN_3Dmodel::Draw` 仍直接调 `GN_VkDraw3DPBR`，不进 `sRENDER_QUEUE`。
2. canonical 着色器**功能不全**：`gn3d_layer.frag` 无光照、不采样纹理；而引擎默认 `GN_VkDraw3DPBR` 支持 albedo/normal 纹理 + PBR + alphaCutoff + blend。
3. canonical 契约**已预留纹理槽**：`sMATERIAL_INSTANCE.aTextures[7]`（set1 binding1..7），但 shader 与执行器尚未写/采样这些槽。

所以「双轨清理」= **先把 canonical 补到功能对等并接引擎默认 → 验证逐像素一致 → 再删 legacy**，不是直接删除。

---

## 1. 目标与非目标

**目标**
- G1：引擎默认 3D 绘制走 canonical 层队列（`GN_3Dmodel::Draw` → `submitRenderItem` → `GN_VkFlushLayer`）。
- G2：canonical 前向支持纹理 PBR（albedo/normal + roughness/metallic/ao + alphaCutoff + blend），与 legacy `GN_VkDraw3DPBR` 功能对等。
- G3：蒙皮分流 `GN_VkDrawSkinnedAuto` 收敛到 canonical（set2），UBO/SSBO 两路径统一。
- G4：移除 legacy 前向/蒙皮绘制入口、自建描述符布局、重复着色器；单一绑定表来源。
- G5：全程可回退（feature flag），收敛后 gpuCheck/单测/示例无回归。

**非目标（本轮不做）**
- 不改 canonical 契约本身（set0/1/2 布局已定）。
- 不动延迟 G-Buffer / 阴影 / 混排的 legacy 机制（它们与 canonical 执行器已协作，非双轨）。
- 不做性能优化（批处理/间接绘制）；先求功能对等与正确性。

---

## 2. 收敛前提（canonical 功能补齐）

清理前 canonical 必须补到与引擎默认对等，否则迁移即回归：

| 前提 | 现状 | 需补 |
|---|---|---|
| P1 纹理 PBR 着色器 | `gn3d_layer.frag` 无光照无纹理 | 新增 `gn3d_pbr_canonical.frag`：set1 binding1 albedo、binding2 normal 采样 + Blinn-Phong/PBR + alphaCutoff |
| P2 执行器纹理绑定 | `vkRenderQueue` 只写 set1 binding0 UBO | 写 set1 binding1..7（`aTextures`）描述符；材质集需含纹理槽 |
| P3 引擎接入点 | `GN_3Dmodel::Draw` 直调 legacy | 改为填 `sRENDER_ITEM` 入队；帧编排末尾 `GN_VkFlushLayer` |
| P4 蒙皮 canonical 纹理 | `gn3d_skinned_canonical.vert` 仅位置/法线 | 蒙皮 canonical frag 复用 P1 纹理 PBR |
| P5 feature flag | 无 | `GN_Vk.useCanonicalPath`（默认 legacy），切换两套绘制 |

---

## 3. 分阶段

### Phase A — canonical 功能对等（不接引擎，纯补齐 + gpuCheck）

> **⚠️  scope 修正（2026-11-29 执行时发现）**：legacy `gn3d_pbr.frag` 是**全功能** PBR（Cook-Torrance + 多光 + 法线贴图 + PCSS/CSM 阴影 + cube 阴影 + skybox/split-sum IBL + 雾 + 大气透视 + 自发光），全量逐像素 parity 远大于原估计。Phase A 拆为 A1（直光纹理 PBR 基座）+ A2（全量 parity）。

**A1 — 直光纹理 PBR 基座 ✅ 2026-11-29 落地**
- `gn3d_pbr_canonical.vert/frag`：VkVertex3D（stride 44）+ set0 SceneUBO（viewProj/cameraPos/ambient）+ LightUBO（binding2）+ set1 MaterialUBO（binding0）+ albedo（binding1）/normal（binding2）纹理；直光 Cook-Torrance（复用 `brdfLighting.glsl`）+ 法线贴图 + alphaCutoff + 自发光；ambient 用分析环境光近似（v1 无 IBL/阴影/雾）。
- `vkLayerPbr.cpp` `GN_VkLayerDrawPBR`：自包含 set0/set1 描述符 + 纹理绑定 + 管线缓存。
- gpuCheck `layer.pbr.textured`（红/绿 albedo 纹理调制受光）/`layer.pbr.normalMap`（法线贴图改变受光 diff>0.05）/`layer.pbr.invalid`。gpuCheck 151→154。
- **验收**：纹理 PBR 功能正确（纹理调制 + 法线贴图 + 参数校验）。

**A2 — 全量 legacy parity（进行中）**
- ✅ **skybox IBL ambient（2026-11-29）**：canonical frag 补 set0 binding5 skybox cubemap（用引擎 `skyboxView`）+ `iblReflection` + legacy GI=0 ambient 逐式（diffuseIBL/specularIBL/Fresnel/kD）。gpuCheck `layer.pbr.ibl`：metallic 0 vs 1 改变 IBL 分配（diff=1.59）。
- ✅ **线性 HDR parity（2026-11-29）**：读 `hdrImage`（绕过 composite 色调映射）对比 legacy `GN_VkDraw3DPBR` vs canonical，直光+skybox IBL 路径 **diff=0.0068**（legacyHDR 1.083/1.139/1.220 vs canonHDR 1.080/1.136/1.219）。gpuCheck `layer.pbr.parityHdr`。
  - **关键坑**：法线贴图须线性 (0.5,0.5,1.0)；`GN_VkCreateTextureRGBA8` 是 sRGB，平面法线要用 **188**（0.5 线性→sRGB≈0.735→188），用 128 会解码为 0.216 线性 ⇒ 法线偏斜、parity 失败。
  - **composite 饱和**：swapchain 直接对比因色调映射在 HDR>1 处饱和（legacy (1,1,1)）放大微差，故 parity 须读线性 hdrImage。
- ✅ **split-sum IBL（GI>0，2026-11-29）**：canonical frag 补 set0 binding7 GIUBO（引擎 `giUBOBuffer`）+ binding8 预滤波 cubemap + binding9 BRDF LUT + `evalSH9`；GI>0 分支逐式对齐 legacy（diffuseIBL=kD·albedo·evalSH9·(1/π)·indirect.x·ao；specularIBL=prefiltered·(F0·ab.x+ab.y)·indirect.y）。`ensurePbrReady` 必要时 `GN_VkRebakeEnvironment`。gpuCheck `layer.pbr.parityGi`：GI>0 线性 HDR **diff=0.0005**（legacy 0.648/0.756/0.924 vs canon 0.648/0.756/0.925）。
- ✅ **CSM 方向光阴影（2026-11-29）**：canonical frag 补 set0 binding4 shadowSampler（2D 数组，引擎 `shadowView`）+ LightUBO 全字段（shadowLightVP[4]/shadowParams/cascadeSplits/shadowTexelWorld/cubeShadowRange[8]）+ `selectCascade`/`shadowCompare`/PCSS `ShadowCalculation`（poissonDisk[16]，12 blocker+8 PCF，逐式对齐 legacy）；CalcPBRLight shadowType==1 分支选级+法线偏移+PCSS。gpuCheck `layer.pbr.parityShadow`：遮挡器 z=0.3/接收器 z=0.7，线性 HDR **diff=0.0078**（阴影生效，值低于无阴影）。
- ✅ **天气雾（2026-11-29）**：canonical frag 补 set0 binding6 FogUBO（引擎 `atmosphereFogBuffer()`）+ `fogAmountAt`（逐式对齐 legacy）+ 雾混合输出（rgb 与 alpha 同混）。gpuCheck `layer.pbr.parityFog`：density=2、AP 关，线性 HDR **diff=0.0029**。
- ✅ **cube 阴影 + 空气透视 AP（2026-11-29，A2 收尾）**：canonical frag 补 set0 binding12 cubeShadowSampler（cube 数组，引擎 `cubeShadowView`）+ binding10 transmittanceLut + binding11 skyViewLut（`GN_VkGetAtmosphereLutViews`）；`cubeDepthToNdc`/`cubeShadowFactor`（8 blocker+8 PCF 锥采样）+ AP 常数 + `sampleSunTransmittance`/`applyAerialPerspective`（8 步 ray march，Rayleigh/Mie/臭氧）逐式对齐 legacy；CalcPBRLight shadowType==2 cube 分支（按灯槽 cubeShadowRange）+ 输出 AP 分支。gpuCheck `layer.pbr.parityCubeShadow`（diff=0.0068）/`layer.pbr.parityAp`（diff=0.0068）。
- **A2 全功能 parity 达成**：直光纹理 PBR + skybox IBL（GI=0）+ split-sum IBL（GI>0）+ CSM 方向光阴影 + cube 点光阴影 + 天气雾 + AP 空气透视，全部与 legacy 线性 HDR parity（diff≤0.008）。canonical PBR 已功能对等 legacy `gn3d_pbr.frag`。
- **下一步 Phase B**：把 canonical 接引擎默认（`GN_3Dmodel::Draw` 入队 + 帧编排 flush + feature flag），双轨整帧 parity。

### Phase B — 引擎默认接入 canonical（feature flag，双轨并存可切换）✅ 已完成（2026-11-29）

> **完成摘要**：B1-B7 全部落地，gpuCheck `path.engineCanonical.parity`（3 OPAQUE mesh）与 `path.engineCanonical.blend`（OPAQUE+BLEND opacity0.5）整帧线性 HDR **maxDiff=0.0000**（逐像素一致）。flag 默认 false=legacy 逐位不变。实现：`GN_Vk.useCanonicalPbr` flag + `sMESH::DrawPBRLevel` 叶分支组装 `sMATERIAL_UBO`（aPbr.w=opacity）→ `GN_VkLayerDrawPBRPass`（复用 pass 的 uniformBuffer3D/lightBuffer3D，免缓存字段）；vkLayerPbr 环形材质槽 kMaterialSlots=8 + blend 管线变体（eBLEND_ALPHA/depthWrite=false）+ sIMAGE 纹理适配（空纹理退 defaultImageView）。**遗留**：环形槽数须≥单帧 draw 数，引擎大规模场景需帧同步分配（Phase D 前评估）；B8 示例真机视觉验收留 Phase 2。

> **接入点裁决（2026-11-29 调研）**：引擎 PBR 默认路径是 `sMESH::DrawPBRLevel` → `GN_VkDraw3DPBR`（叶绘制），上层 `cMODEL::DrawPBR/DrawPBRSorted` → `cullDrawModelsPBR`/`GN_Entity` 在 `GN_VkBegin3DPassPBR…End3DPass` 内逐 mesh 直绘。**不走 `sRENDER_QUEUE`**（层队列执行器是 demonstration 路径）。故 Phase B 在**叶绘制处加 flag 分支**最省：`DrawPBRLevel` 按 flag 选 `GN_VkDraw3DPBR`（legacy）或 `GN_VkLayerDrawPBR`（canonical），上层编排不动。

**关键工作（canonical 引擎化补齐）**
- B1 **feature flag**：`GN_Vk.useCanonicalPbr`（默认 false=legacy）；`sMESH::DrawPBRLevel` 末尾按 flag 分支。flag=0 逐位不变。
- B2 **材质 UBO 组装**：叶处把 `dr/dg/db/rough/metal/ao/alphaCutoff/emissive/opacity` 填 `sMATERIAL_UBO`（albedo.rgb=diffuse、albedo.a=alphaCutoff、pbr=rough/metal/ao、emissive）。
- B3 **纹理适配**：引擎用 `sIMAGE`（vkImageView/vkSampler），canonical `GN_VkLayerDrawPBR` 收 `sTEXTURE_GPU`（aView/aSampler）。加适配（改收 view+sampler 参数，或 `sIMAGE`→临时 `sTEXTURE_GPU` 包装）；无纹理时用引擎默认白图/平面法线。
- B4 **多 draw 环形槽**：引擎一帧绘多 mesh，canonical 当前单材质集（每 draw 覆写纹理描述符）会冲突。扩 `kMaterialSlots` 环形材质集（UBO+纹理各槽），与 `vkRenderQueue` 同原则。
- B5 **blend + opacity**：legacy BLEND 走混合管线（`pipelinePBRBlend`）+ opacity；canonical 当前仅 `eBLEND_NONE`。加 canonical blend 变体（srcAlpha/oneMinusSrcAlpha）+ opacity 入 albedo.a，BLEND mesh 走之。
- B6 **pass 兼容**：canonical 管线用 `renderPass3D`（MSAA→resolve hdrImage），与 `GN_VkBegin3DPassPBR` 同 pass；确认在 PBR pass 内录制兼容（`in3DPass` 守卫）。

**验收**
- B7 gpuCheck `path.engineCanonical.parity`：同一多 mesh 场景（含 OPAQUE/MASK/BLEND + 纹理 + 法线），flag=0/1 整帧线性 HDR maxDiff≤0.1（读 hdrImage 绕 composite）；flag=0 与接入前逐位一致。
- B8 示例（imoScene）flag=1 可渲染、无 validation 错误；视觉验收留 Phase 2 真机。
- **门槛**：B4/B5 是多 mesh 引擎化的硬前提；单 mesh parity（A2 已验）不等于引擎多 draw 正确。

### Phase C — 蒙皮分流收敛 ✅ 已完成（2026-11-29）
- C1：`GN_Vk.useCanonicalSkin` flag（默认 false）；`GN_VkDrawSkinnedAuto` canonical 分支统一走 `GN_VkDraw3DSkinnedCanonical`（SSBO，无 128 上限，仍受 4096 容量约束），`lastSkinnedPath=eSKIN_PATH_SSBO`。
- C2：gpuCheck `skin.autoCanonical`：关节数 1/128/200/4096 分流正确（legacy ≤128→UBO 否则 SSBO；canonical 恒 SSBO）+ 整帧 swapchain parity **worst=0**。`skin.ssbo.*`/`skin.canonical.*` 无回归。
- **踩坑**：2 关节立方体在 N=1 时 joint1 越界，UBO 清零未用槽 vs SSBO 读未初始化致病态分歧（d178）→ 测试改单关节 quad（joint0 权重 1，任意 N 有效）。
- **遗留**：UBO 路径（`GN_VkDraw3DSkinned`）flag=0 仍保留；Phase D 默认翻转后可废。

### Phase D — 移除 legacy（canonical 成为唯一默认后）

> **D 阶段分析（2026-11-29 调研，关键：D 不是「一次删除」而是「多步迁移」，删除是最后一步）**
>
> 规划 D2/D3 假设可干净删除，实测有四个硬约束：
> 1. **Blinn-Phong 无 canonical 对应**：`GN_VkDraw3D` + `gn3d.vert/frag` 是独立轻量路径，`sMESH::Draw`（非 PBR）+ decal/fog 测试在用。canonical 只有 PBR/蒙皮，**没有 Blinn-Phong**。删它须先建 canonical Blinn-Phong，或把这些调用方迁到 PBR，或**保留 Blinn-Phong**（建议保留——它是另一条合法路径，不属于「PBR 双轨」）。
> 2. **legacy 是 parity 参考基准（oracle）**：约 10 个 gpuCheck parity 站点（layer.pbr.parityHdr/Gi/Shadow/Fog/Ap/CubeShadow、skin.canonical.parity、path.engineCanonical.*）拿 legacy 当对照。删 legacy = 删 oracle，这些测试须改写（canonical vs CPU 参考 / golden 图）。
> 3. **legacy PBR 管线是共享基础设施**：`pipelinePBR`/`descriptorSetPBR`/`findOrCreatePBRSet` 被 vkGi/vkEnvironment/vkAtmosphereBindings/vk3dPasses 等多模块写入 GI/大气/环境绑定。删除会牵连 GI/大气接线（canonical 读同一批底层资源 giUBOBuffer/envPrefilteredView，但 legacy set 的写入点须一并清理）。
> 4. **直接 legacy 调用方**：imoScene blob shadow、decal、fog、precipitation、batch、light 测试直绘 `GN_VkDraw3DPBR`/`GN_VkDraw3D`，须先迁移。
>
> **环形槽硬前提**：`kMaterialSlots=8`，真实场景（imoScene 房间+角色）单帧 draw 可能 >8 → 回收覆写尚未执行的 draw 数据（validation 错误/画面错乱）。**默认翻转前必须帧同步加固**（按帧分配、帧完成才回收，或动态扩容）。
>
> **建议分步（删除是 D5 不是 D1）**
> - D0：环形槽帧同步加固 + >8 draw 多 mesh parity 站点。✅（2026-11-29）材质槽改 `std::vector` 动态扩容（`growMaterialSlot`）+ `GN_VkLayerPbrFrameReset` 帧首归零（BeginFrame 已等单 inFlightFence，跨帧复用安全）；gpuCheck `path.engineCanonical.manyMesh` 12 mesh(>8) maxDiff=0.0000。
> - D1：裁决 Blinn-Phong 去留（建议保留 `GN_VkDraw3D`，仅收敛 PBR/蒙皮双轨）。✅（2026-11-29）**裁决：保留** Blinn-Phong `GN_VkDraw3D` + `gn3d.vert/frag`——它是独立轻量非 PBR 路径（sMESH::Draw/decal/fog 在用），不属于 PBR 双轨收敛范围。D5 只删 PBR/蒙皮 legacy。
> - D2：默认 flag 翻转 canonical（保留 legacy 一个版本周期作回退）。✅（2026-11-29）`useCanonicalPbr`/`useCanonicalSkin` 默认 true；flag 与 legacy 代码保留作回退。
> - D3：迁移直接 legacy 调用方（blob shadow/decal/fog/precip）到 canonical 或引擎路径。✅（2026-11-29）**生产 demos 已迁**：imoSceneBlobShadow（blob shadow blend）/imoSceneMain（drawGround）/mmdViewerDecal（ground）改 `GN_VkLayerDrawPBRPass`（GN_VkBegin3DPass 也写 uniformMemory3D/lightMemory3D，适用）；mmdViewer Blinn-Phong decal 保留（D1）。imoScene/mmdViewer 编译通过。**gpuCheck 内直绘 legacy 的测试站点留 D4 处理**（parity oracle + legacy 主体测试）。
> - D4：parity 测试去 legacy oracle 化（CPU/golden 参考）。🚧 进行中。**绕序阻塞已定位并修复（2026-11-29）**：最小复现证明 canonical CCW+cull 正确（quadBA/cubeBA 均渲染），原「平面 quad 被剔」实为 `gpuCheckLayerPbr::drawAndRead` 用 AB 绕序（{0,1,2,0,2,3}）而 parity 站点用 BA（{0,2,1,0,3,2}）的**测试 helper 绕序不一致**，非管线 bug。已统一 drawAndRead 为 BA + canonical 管线对齐 legacy（opaque CCW+剔背面、blend 双面）。gpuCheck 165/0/0（cull/batch/3d.pbr/parity/engineCanonical 全绿）。**待办**：legacy 主体测试迁 canonical + parity 去 oracle + flag 测试改 canonical-only。
> - D5：删 legacy PBR/蒙皮入口 + 重复着色器 + 共享 set 写入点清理。✅（2026-11-29）已删：GN_VkDraw3DPBR/GN_VkDraw3DSkinned/GN_VkDraw3DSkinnedSsbo 入口 + vkSkinDraw/vkSkinSsbo 整文件 + findOrCreatePBRSet/syncPBRTextureSet/refreshPBRTextureSets PBR 纹理环集 + create3DPbrPipeline/init3DPbr + pipelinePBR/pipelinePBRBlend/descriptorLayoutPBR/pipelineLayoutPBR/descriptorSetPBR 字段与创建/销毁 + useCanonicalPbr/useCanonicalSkin flag + gn3d_pbr.vert/frag + gn3d_skinned.vert/frag + gn3d_skinned_ssbo.vert（保留 canonical 复用的 gn3d_skinned_ssbo.frag）+ 嵌入 spv 头。GI/大气/环境 descriptorSetPBR 写入解除（保留 3D/deferred）。testShaderContract 去 gn3d_pbr.frag 引用。gpuCheck 159/0/0、单测 1011/0、spv-check 3 头、doc-check、imoScene/mmdViewer 编译均通过。**Blinn-Phong GN_VkDraw3D + gn3d.vert/frag 保留（D1 裁决）**。

- D1：默认 flag 翻转为 canonical；保留 flag 一个版本周期作回退。
- D2：删 `GN_VkDraw3DPBR`/`GN_VkDraw3DSkinned`/`GN_VkDraw3DSkinnedSsbo` 入口 + `vk3dForward`(PBR 段)/`vkSkinDraw`/`vkSkinSsbo` 实现 + 自建布局（**Blinn-Phong `GN_VkDraw3D` 视 D1 裁决保留**）。
- D3：删重复着色器 `gn3d_pbr.vert/frag`、`gn3d_skinned.vert/frag`、`gn3d_skinned_ssbo.vert/frag`（保留 canonical + Blinn-Phong `gn3d.vert/frag`）。
- D4：`GN_VkDrawSkinnedAuto` 去 legacy 分支；`vkSkinnedDispatch` 仅 canonical。
- **验收**：gpuCheck/单测/示例全绿；`make spv-check`/`doc-check` 通过；无 legacy PBR/蒙皮符号残留。

---

## 4. 风险与回退

| 风险 | 缓解 |
|---|---|
| 纹理 PBR 光照模型与 legacy 不一致 → parity 失败 | A3 先逐像素对齐光照公式（复用 legacy `gn3d_pbr.frag` 的 BRDF），再迁移 |
| 帧编排接入破坏现有 pass 顺序（阴影/G-Buffer/混排） | B 阶段 flag 隔离；canonical 前向趟只在 legacy 前向趟的位置执行 |
| 蒙皮 UBO 路径废除影响 ≤128 关节场景 | C 阶段 canonical SSBO 对小调色板同样正确（已验 joint200），UBO 废前 parity |
| 删 legacy 后某示例/测试仍引用 | D 阶段先全量 grep 调用方迁移，再删；保留 flag 回退一个周期 |
| lavapipe 与真机 MSAA/纹理滤波差异 | parity 用 maxDiff≤2 容差；视觉验收留 Phase 2 真机 |

**回退总原则**：每个 Phase 独立提交、独立验收；flag 保证任何阶段可切回 legacy；D 阶段删除前 canonical 已默认且全绿。

---

## 5. 验收汇总

- Phase A：gpuCheck `layer.texturedPbr` parity。
- Phase B：gpuCheck `path.engineCanonical.parity`（引擎场景双轨整帧一致）。
- Phase C：gpuCheck `skin.autoCanonical`（分流 + parity）。
- Phase D：gpuCheck/单测/示例全绿 + 无 legacy 残留 + spv-check/doc-check。
- 全程：单测基线 1011、gpuCheck 基线 151 不回归。

---

## 6. 工作量与优先级

- Phase A（纹理 PBR 补齐）是**最大砖**：着色器 + 执行器纹理绑定 + parity，约与蒙皮 canonical 迁移相当。
- Phase B/C 中等（接入点 + 分流）。
- Phase D 小（删除 + 清理），但须最后做。
- 建议顺序 A→B→C→D；A 完成即可独立验收，不阻塞其他工作。
- **容器可验**：A/B/C 的 parity 均可 lavapipe 自动验；D 的视觉验收部分需真机（并入 Phase 2）。