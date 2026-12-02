# Vulkan 后端三层拆分（VK_LAYER_SPLIT）

> **状态**：✅ 现行 — vk 后端三层架构与门禁口径：V0 base（vk 底层）/ V1 modules（只依赖 vk，15 模块）/ V2 根（交叉）；分层编译（每层 Makefile → .a → whole-archive 链接）+ vk_layers.sh 门禁。B1/B3/B4-b 已收尾（69 个上下文字段迁出），B4-a/B4-c 按审计结论维持 V2（设计决定）。改 vk 模块归属或加新模块前必读。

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
- **分层编译（2026-11-30 追加）**：三层各自编译成静态库再链接——
  `gn_vk_base`（V0）/ `gn_vk_modules`（V1）/ `gn_vk_cross`（V2）三个 CMake STATIC 目标（PIC ON），
  GN_mini 以 `-Wl,--whole-archive` 全量吸收（导出 API 可能只被外部调用，按需抽取会静默丢符号）；
  **三层 .a 必须 PRIVATE 链接**（DA-1130-10：PUBLIC 会传播给 exe，按需抽取造成 GN_Vk 双实例 ODR 违规）；
  每层一个独立 make 入口：`src/graphics/_Vulkan/{base,modules,.}/Makefile`（薄封装到对应 CMake 目标，
  flags/宏/include 唯一来源仍是根 CMakeLists，B8 口径不漂移）。产物 `build-cmake/libgn_vk_*.a`。
  验收：分层前后 `nm -D` 零差异、单测 1023/0。
- ABI：既有符号零变化；新增 `beginOnceCommandEx`/`submitOnceCommandEx`（登记 abi/changes.md）。
- 门禁：`tests/lint/vk_layers.sh` 进 `make lint-strict`。

## 4. 渐进路线图（后续批次，每批独立验收）

- **B1 原语参数化**（V0 扩容）——**首批已落地（2026-11-30）**：
  - `base/vkMemUtil`：内存类型查找 + 缓冲创建（vkMemFindType/vkMemCreateBuffer），
    自 rtDenoise/rtTemporal 两份同名匿名助手抽公共去重；
  - `modules/vkImageUpload`：持久上传缓存参数化（sImageUploader 状态 struct + Init/Begin/End/Destroy），
    根层 vkImageUploadBinding.cpp 持全局实例并保留 initialized 守卫，旧接口与调用方零改动。
  - 后续候选：vkPostProcess（POST UBO 管理，需先裁决 sPOST_UBO 契约头归属）等。
- **B1-2 已落地（2026-11-30）**：`base/vkUboBuf`（持久 host-visible UBO 缓冲：创建/映射/写入/销毁）
  与 `base/vkDescUtil`（缓冲描述符 / 双像对描述符写入助手）两个 V0 原语；
  vkPostProcess 的缓冲生命周期与 composite 绑定、vkAtmosphereBindings 的 LUT 像对写法改用原语。
  **契约头归属裁决**：不复制/不下沉 sPOST_UBO——核心原语按裸字节操作，POST 语义（校验/钳制/srgbEncode）留 V2，
  引擎契约头（postParams.h/giParams.h）维持引擎公共面不动。
- **B2 契约实现归层**：vkPipeline/vkShader/vkShaderProgram/vkRenderFrame 依赖的是引擎 L2 **CPU 契约**
  （GN_Pipeline/GN_Shader/GN_RenderPipeline/GN_3Dmodel）——按口径属交叉，留 V2；
  若未来契约头自身下沉为纯描述（如 vkBindingLayout.h 的数值镜像手法），可再降层。
- **B3 功能模块参数化**（V1 扩容）——**试点已落地（2026-11-30，vkBloom）**：
  - 模式确立：引擎耦合全部反转为入参（设备/物理设备/描述符池/HDR 视图/尺寸/POST 裸 float），
    管线创建走**回调**（`fnBloomPipeCreate`：核心给 vk-纯 `sBloomPipeReq`，绑定层翻译成引擎
    `sPIPELINE_DESC` 并走 `aPipelineCache`——管线缓存计数与创建行为零变化）；
  - 同批 V0 扩容：`vkSpvUtil`（SPIR-V 直读，rt 两份匿名 loadSpv 去重）、`vkDescUtil` 增单像写入；
  - **B3-2 已落地（2026-11-30）**：vkClothCompute → `modules/vkClothSim`、vkParticleCompute →
    `modules/vkParticleSim`（compute 管线走共享回调契约 `base/vkComputePipe.h` 的
    `fnComputePipeCreate`；步长/参数裸值化；绘制侧接线与引擎契约校验留绑定层，
    workgroup 常量 static_assert 钉住同源）；
  - **B3-3 已落地（2026-11-30）**：vkDecal → `modules/vkDecalDraw`、vkPrecipitation →
    `modules/vkPrecipDraw`；两份逐字相同的槽环逻辑抽公共 `modules/vkVertexSlots`
    （帧奇偶×帧内序号 4 槽、2× 扩容、失败保留旧缓冲）；图形管线回调带 renderPass/samples/
    视口，固定深度/混合/顶点布局状态由绑定层按契约填；展开逻辑（引擎 item/particle 类型）留绑定层；
  - **B3-4 已落地（2026-11-30）**：vkCloudCube → `modules/vkCloudCubeDraw` + 根层 vkCloudCubeBinding；
    引擎参数（sMAT44/sVEC3）翻译为裸 float，实例布局 static_assert 钉住与 sCLOUD_CUBE_INSTANCE 同源，
    UBO 生命周期复用 V0 uboBuf 原语；
  - **B3-5 已落地（2026-11-30）**：vkSsao → `modules/vkSsao` + 根层 vkSsaoBinding；
    **21 个 ssao* 资源字段从引擎全局上下文迁入核心 sSsao**（上下文瘦身首例）；
    GI UBO 启用位读取、逆矩阵（引擎数学）、延迟 binding12=blurAO 接线、管线契约留绑定层；
    vk3dPasses/vkDescriptorGuard 改隐藏访问器（ssaoPipelineReady/ssaoCanonicalDescriptorSet）；
  - **B3-6 已落地（2026-11-30）**：vkSsgi → `modules/vkSsgi` + 根层 vkSsgiBinding；
    **34 个 ssgi* 资源/时域状态字段迁出引擎全局上下文**（含 history ping-pong 双缓冲、
    parity/hasPrev/prevViewProj/temporalEnabled）；外部输入打包为 `sSsgiInputs` 资源句柄包
    （G-Buffer 三视图 + GI/Light UBO 缓冲与尺寸）；UBO 字段偏移（params/screen）由绑定层
    offsetof 传入；GI 启用位、逆矩阵、延迟 binding13 接线留绑定层；
    vk3dPasses/vkDescriptorGuard/vkRenderQueue/vkRtGiPass 改隐藏访问器。
  - **B3 功能模块参数化至此收尾**：bloom/clothSim/particleSim/decalDraw/precipDraw/
    cloudCubeDraw/ssao/ssgi 全部落地；剩余 V2 为帧编排/资源缓存/上下文本体（B4 维持区）。
- **B4 重耦合区分析（2026-11-30 审计，62 个 V2 .cpp、3492 处上下文引用）**——B4 不是铁板一块，按耦合性质分三类：

  **B4-a 帧编排 / 设备 hub（维持 V2，不参数化）**：vk3dPasses(342 引用/166 帧状态)、vkFrame2d(208)、
  vk3dForward(102)、vkSwapchain(104)、vkRenderTarget(89)、vkInit(169)、vkDevice(87)、vk3dInit(263)、
  vk3dInitScene(187)、vk3dShutdown(190)、vkRenderQueue(151)、vkLayerPbr(115)。
  它们消费的是 **hub 资源**——被大量文件共享、本质上就是「引擎当前帧/设备状态」：
  device(52 文件)、initialized(36)、aPipelineCache(27)、descriptorPool(25)、swapchainExtent(24)、
  currentFrame/commandBuffers(21)、in3DPass(19)、renderPass3D(16)、msaaSamples(13)、
  deferredLightDescriptorSet(11)、vertexBuffer3D/vtxOfs3D(8)、defaultSampler/defaultImageView(7)。
  把这些参数化 = 给每个函数传一个巨型句柄包，边界是假的、回归面是全引擎，**收益为负，不做**。

  **B4-b 子系统私有资源（可续做上下文瘦身，ssao/ssgi 已验证模式）**：
  | 字段组 | 字段数 | 引用 | 消费文件 | 判定 |
  |---|---|---|---|---|
  | probe*（DDGI 探针图/UBO/采样器） | 7 | 46 | 仅 vkProbe.cpp | ✅ 最干净，零外部字段消费（test hooks/测试均不直读） |
  | nightSky*（夜空 UBO 等） | 4 | 22 | 仅 vkNightSky.cpp | ✅ 同上 |
  | envBake*（环境烘焙图/fb/管线） | 12 | 80 | vkEnvironment + vkNightSky | ⚠️ 2 消费方，需小句柄包 |
  | envPrefiltered*/brdf*（IBL 共享资源） | 9 | 67 | env + gi + layerPbr | ❌ 半 hub，留上下文 |
  | giUBO*（GI 契约 UBO） | 2 | 49 | 7 文件 | ❌ hub，留上下文 |
  做 probe+nightSky 可再迁 11 字段（上下文 215→204），模式与 B3-5/6 完全相同、风险低；
  envBake 视收益再定。**这是 B4 里唯一值得动的部分。**
  - **B4-b 已落地（2026-11-30，收尾批）**：vkNightSky → `modules/vkNightSky`（8 字段：
    nightStar*4 + nightSky*4；星图烘焙 starCatalog/描述符接线留绑定层）；
    vkProbe → `modules/vkProbeTex`（6 字段：probeImages/Memories/Views[9]/Sampler/UBOBuffer/UBOMemory；
    cPROBE_GRID/packProbeTextures/float→half/GI SH9 读取/延迟 14..23 接线留绑定层，
    probeCursor 属算法状态留上下文）。实际迁 14 字段，上下文 215→201；
    两核心 UBO 均复用 V0 uboBuf、上传复用 V0 onceCmd/memUtil。

  **B4-c 零上下文引用的契约实现（维持 V2，按口径属交叉）**：vkPipeline(375 行)、vkShaderProgram(183)、
  vkBindingLayout(155)、vkShader(111)、vkRenderFrame(67)——0 处 GN_Vk. 引用，但 include 引擎 L2
  契约头（GN_Pipeline/GN_Shader/GN_RenderPipeline/GN_3Dmodel），按「只依赖 vk」口径属交叉。
  降层需镜像/纯化契约头（eVK_SKIN 手法），契约复制有漂移成本，**不建议**。

  **结论**：B4-a/B4-c 维持 V2 是设计决定而非遗留；可选的收尾只有 B4-b 的 probe+nightSky
  （11 字段，低风险）。做完或不做，分层架构都已成型——继续拆的边际收益递减。
- 每批验收：单测/gpuCheck/smoke 零回归、强符号零破坏、vk_layers.sh 全绿、`make ci` 通过。

## 5. 边界与诚实披露

- 首批只移动了**真正可分**的 8 个文件；57 个上下文绑定文件仍在 V2，分层是渐进的，不是一次性重写。
- V1 目前 15 个模块（rtDenoise/rtTemporal/bindingLayoutGpu/imageUpload/bloom/clothSim/particleSim/vertexSlots/decalDraw/precipDraw/cloudCubeDraw/ssao/ssgi/nightSky/probeTex），V0 有 validation/onceCmd/memUtil/uboBuf/descUtil/spvUtil/computePipe 契约 + bindingLayout 契约；B1/B3/B4-b 收尾，B4-a（帧编排 hub）/B4-c（契约实现）按设计维持 V2。
- `vkBindingLayout.h` 是纯 CPU 数值镜像（不含 vulkan.h），放 V0 是因为它是 vk 绑定契约的地基；
  其实现文件用引擎 eSKIN_* 枚举，按口径留 V2——头与实现分层是有意为之。