---

## 12. P6 延迟/前向混排接入设计（2026-11-29，容器可验落地）

> **状态**：📋 已完成 — `vkRenderQueue` 增 `GN_VkFlushMixedLayer`，gpuCheck `path.deferred.mixed`。

### 12.1 Q3 深度格式裁决（已解）

实测 `renderPass3D` 的 MSAA 深度附件与 `gBufferRenderPass` 的深度附件**都用
`GN_Vk.depthFormat`**（默认 `VK_FORMAT_D32_SFLOAT`，按设备能力回退 D24S8/D16）。
两者格式天然一致，**无需改深度格式**（原 Q3 担心的"改 D24S8 动所有 target"不成立）。
混排的关键不是格式，而是让前向趟**深度测试 against G-Buffer 深度**（`gDepthImage`），
而非前向自己的 `depthImage`。

### 12.2 现状两路独立

- 延迟：`Begin3DPassDeferred`（G-Buffer，写 `gDepthImage`）→ `DeferredLighting`
  （全屏，写 `hdrImage`，loadOp CLEAR，finalLayout SHADER_READ_ONLY）。
- 前向：`renderPass3D`（MSAA color + 自己的 `depthImage` + resolve 到 `hdrImage`，
  **loadOp CLEAR**）——会清掉延迟结果。故现状两路互斥，不能同帧叠加。

### 12.3 混排方案（增量，不改现有两路）

新增 `mixedRenderPass` + 每帧 framebuffer（`hdrView` + `gDepthView`）：

| 附件 | 图像 | 格式/采样 | loadOp | storeOp | initialLayout | finalLayout |
|---|---|---|---|---|---|---|
| color | `hdrImage` | RGBA16F / 1× | **LOAD** | STORE | SHADER_READ_ONLY（延迟后） | SHADER_READ_ONLY |
| depth | `gDepthImage` | depthFormat / 1× | **LOAD** | STORE | DEPTH_STENCIL_READ_ONLY（G-Buffer 后） | DEPTH_STENCIL_READ_ONLY |

- LOAD 保留延迟光照颜色 + G-Buffer 深度；前向物体以 `LESS` 深度测试叠在其上：
  **更近的前向物体覆盖延迟物体，更远的被延迟深度遮挡**。
- subpass dependency：EXTERNAL→0，srcStage FRAGMENT_SHADER（延迟/ G-Buffer 写入），
  dstStage COLOR_ATTACHMENT_OUTPUT | EARLY_FRAGMENT_TESTS，srcAccess SHADER_READ，
  dstAccess COLOR_ATTACHMENT_WRITE | DEPTH_STENCIL_ATTACHMENT_WRITE/READ。
- 单采样（hdr/gDepth 均 1×），前向管线用 canonical set0+set1 布局、`aSamples=1`、
  对 `mixedRenderPass` 建 opaque/overlay/blend 三变体。

### 12.4 执行 API

`GN_VkFlushMixedLayer(queue, layer, viewProj)`：**前置**＝G-Buffer + DeferredLighting
已完成（hdr 有延迟色、gDepth 有延迟深度）。begin mixedRenderPass → 收集层项 →
canonical 路径绘制（深度测试 against gDepth）→ end。flush 不消费队列。

### 12.5 验收（gpuCheck `path.deferred.mixed`）

延迟绿四边形（z=0.5，深度 0.75）经 `FlushGBufferLayer`（含 DeferredLighting）；
前向红四边形经 `FlushMixedLayer`：
- **更近**（z=0，深度 0.5）→ 覆盖中心，hdr 中心红（r>g）；
- **更远**（z=0.8，深度 0.9）→ 被延迟深度遮挡，hdr 中心仍绿（g>r）。
回读 `hdrImage`（RGBA16F，SHADER_READ_ONLY）中心像素判定。

### 12.6 边界（登记后续）

- ✅ 混排前向趟 MSAA（2026-11-29）：preload 全屏三角形采样 hdr 色 + gDepth 深度写入复用主 MSAA 目标（1x→4x 不能 blit，故采样重建），混排 pass MSAA LOAD + resolve 到 hdrImage；gpuCheck `path.deferred.mixed.msaa` 边缘中间色（≈50% 覆盖）验收。
- 蒙皮 canonical 迁移（`gn.skinned.pbr` + set2）仍独立待做。
- 精确深度值/视觉验收需真机（lavapipe 可验深度关系与颜色主导）。