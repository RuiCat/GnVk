# tests/ — 引擎验证资产

> S1（ENGINE_BUSINESS_SPLIT_PLAN，2026-11-30）：22 个业务示例与 `common/` 已迁到
> `examples/`（构建开关 `GN_BUILD_EXAMPLES`）；本目录只留引擎验证
> （unit / gpu / headless / fuzz / fixtures / lint / smoke / tools / crosscompile / cornellBox）。
> 示例同时是 smoke 验收站点：验收身份归门禁脚本（`tests/smoke/`），目录归业务层。

## 单元测试（无需 GPU / 窗口）

- 位置：`tests/unit/`，最小框架见 `testFramework.h`，入口 `testMain.cpp`。
- 运行：`make unit`（编译并执行）；`make asan`（ASan/UBSan 构建并执行，独立构建目录与库名）；
  `make check`（构建 + 单测 + 16 个示例编译）。
- 覆盖：容器（`sLIST` / `sARRAY_VEC` / `cTREE2` / `cMEM_POOL1`）、字符串、2D/3D 数学、颜色与像素格式、程序化图像生成。
- 当前：67 个用例，0 失败。

### 新增用例

1. 在 `tests/unit/` 新建 `testXxx.cpp`，包含 `testFramework.h`；
2. 用 `TEST_CASE(小驼峰名) { CHECK(...); }` 声明，注册自动完成；
3. 用例不得依赖 GPU、窗口、网络或外部文件；必须可重复、无随机；
4. 断言优先用 `CHECK_EQ` / `CHECK_NEAR` / `CHECK_STREQ`，失败会打印文件行号。

## GPU 管线验收（P1b，需要 Vulkan 设备）

- 位置：`tests/gpu/`，入口 `make gpuCheck`（构建 `build/gpuCheck` 并运行）。
- 覆盖：管线缓存计数（实测 35 条，断言 ≥11）、2D 四混合像素数学、
  3D 前向/PBR/阴影/G-Buffer+延迟/合成/天空盒，以及 `GN_VkShutdown` 的缓存释放；
  另含**光照接入**（`gpuCheckLight.cpp`：改光源类型/强度/距离/环境光 → 像素跟着变，7 条断言）。
- 真实 GPU 桌面验收：在能看到 `/dev/dri` 的桌面终端执行 `make gpuCheck`；
  退出码 `0` = 全通过，`1` = 有 FAIL，`2` = 无 Vulkan 设备（SKIP，不算通过）。
- DSH 沙箱内没有 `/dev/dri`；可用 flatpak runtime 自带的 lavapipe 做**软件预验**：
  `VK_ICD_FILENAMES=.local/probes/lvp_icd.json make gpuCheck`。
  软件预验只证明验收程序本身可运行，**不能替代真实 GPU 桌面验收**。
- 细节、期望值与已知引擎问题见 `tests/gpu/README.md`。

## Headless 无窗口渲染（已实现，无需窗口系统）

- 引擎入口：`GN_StartRunHeadless(w, h, frames, frame_proc)`（`src/core/GN_Init.h`）。
  不创建 GLFW 窗口、不建 `VkSurface`/`VkSwapchain`，渲染到引擎自建的离屏图；
  在 `frame_proc` 里用 `GN_GrabFrame` 取 RGBA8 像素（`GN_GrabFrameFree` 释放）。
- **通用开关**：`GN_HEADLESS_FRAMES=N`。设了它，所有用 `GN_MAIN`/`GN_EXIT` 的程序都会跳过
  `glfwInit` 并在无窗口下跑 N 帧后退出；现有示例只需在 `GN_StartRun(...)` 前加一行
  `if(GN_TryRunHeadlessFromEnv(w, h)) return;`。
- 验收：`make headlessCheck`（`tests/headless/`）。画四个色块→回读→断言象限颜色、
  清屏 alpha 与非全黑。退出码 `0` 通过、`1` 有失败、`2` 无 Vulkan 设备（SKIP）。
- UI 组件验收：`make uiCheck`（`tests/uiCheck/`）。无窗口离屏驱动 cSLIDER/cSELECT_CALL/
  cSCROLL_LIST/cUI_GROUP + 文本，注入合成鼠标状态，断言逻辑迁移 + 交互回调 + 像素回读（15 站点）。
- 2D 绘制面 golden：`make draw2dCheck`（`tests/draw2dCheck/`）。不驱动 UI，直接画标准图案
  （纯色/纹理/渐变/线段/边框/旋转/嵌套剪裁/6 混合/文本）→ 像素断言（395 站点，sRGB 编码口径；含图元 21 + 变换 12 + 渐变填充 11 + 动画 3 + 剪裁 10 + 图层 8 + 混合文本 3 + DitherBlur 2 + 可分离混合 6 + golden 全帧哈希 1 + 画布骨架 8 站点 + 状态栈纯色 34 站点 + 路径填充/描边 98 站点 + 渐变图案样式 30 站点 + 剪裁/合成 37 站点 + 图像/文本 27 站点 + 离屏层 26 站点）。画布骨架 8 站点（canvas-c0-c7 C0：屏幕 2 + 离屏 3 + 守卫 2 + RAII 1）在独立帧 0/1 运行并独立 grab，golden 基线帧（帧 2）逐字节不变。状态栈纯色 34 站点（canvas-c0-c7 C1：行为 6 + 像素 28）在帧 0 与新独立帧 3 运行（帧数 3→4），帧 1/2 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。路径填充/描边 98 站点（canvas-c0-c7 C2：行为 6 + 填充像素 30 + 描边像素 62，含 cap×join 全 9 组合×6 探针 + 孔洞/nonzero/evenodd/岛断言 + 屏幕像素宽断言）在帧 0 与新独立帧 4/5 运行（帧数 4→6），帧 1/2/3 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。渐变图案样式 30 站点（canvas-c0-c7 C3：行为 7 + 像素 23，含色标中点/径向中心与边缘/多色标环带/平铺接缝（周期 8 同色跨接缝）/no-repeat 单幅拉伸/变换下平铺/任意方向 45°/样式路径填充（线性/径向/图案）/样式描边边带/globalAlpha 折入）在帧 0 与新独立帧 6 运行（帧数 6→7），帧 1/2/3/4/5 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。C4a 库扩展 19 站点（canvas-c0-c7 C4a：行为 9 + 像素 10，含反馈混合接画布矩阵 xf、反馈混合在 ClipPath 激活时走 stencil 测试变体、screen(9)/darken(6,8) 在 clip 与 RT 上下文不退 NORMAL、ClipPath2DPushEx 多轮廓 evenodd/孔洞与 nonzero 规范孔/同向嵌套=填充）在帧 0 与新独立帧 7 运行（帧数 7→8），帧 1..6 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。C4b 剪裁/合成 37 站点（canvas-c0-c7 C4b：行为 22 + 像素 15，含 ClipRect 封装全局 scissor 栈嵌套求交/空集与退化拒绝、与 UI 交错不误弹、ClipPath nonzero/evenodd 孔洞、RT 往返清 stencil 后按存几何重推、跨 RT scissor 栈还原、blend×context 组合（clip×blend / RT×blend / xf×feedback / feedback+clip）、globalAlpha/blend 钳制、alphaDirection/alphaColorKey 栈外归属）在帧 0 与新独立帧 8 运行（帧数 8→9），帧 1..7 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。C5 图像/文本 27 站点（canvas-c0-c7 C5：行为 13 + 像素 14，含源像素矩形→UV/矩阵传值/globalAlpha 折入/blend 透传、9 宫格单位阵直通与非 9 图回退与尺寸守卫、FillText 与直接 OutText 同参同像素（parity diff=0）、描边文字 8 向 1px 叠画近似、字体/对齐状态栈 Save/Restore、文本锚点过矩阵）在帧 0 与新独立帧 9 运行（帧数 9→10），帧 1..8 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。C6 离屏↔cLAYER2D 26 站点（canvas-c0-c7 C6：行为 11 + 像素 15，含离屏画布=层绘制面（CanvasBeginLayer 走层 Begin，同一套 RT 机制两消费方）、两层合成/层序交换/隐藏层/不污染主帧、会话内累积与重开 Begin 全量重绘（C28 选择：cLAYER2D 恒 CLEAR）/静态层跨帧残留先断言再归一化、MSAA 辅助图同帧多尺寸闩锁（C27）与 msaa=3 钳制、跨 RT Save/Restore stencil 重推 + scissor 回填（C19 复用 c4b 账本））在帧 0 与新独立帧 10 运行（帧数 10→11），帧 1..9 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。 C7 场景画布扩展钩子 15 站点（canvas-c0-c7 C7：行为 8 + 像素 7，含核心类型 sizeof 24/24（C13：不改 cOBJ2D/iOBJ2D_EXT 布局）、扩展 clone/bind、未活跃画布守卫、驱动返回 UpdatePlay 值、二次驱动独立、群组递归顺序=绑定顺序且错误类型/未绑定 no-op、钩子像素真实进帧 / 未驱动与未绑定零像素 / 层序覆盖 / 画布矩阵与 globalAlpha 在钩子内生效）在帧 0 与新独立帧 11 运行（帧数 11→12），帧 1..10 渲染路径零改动，golden 基线帧（帧 2）逐字节不变。
- 画布 showcase：`examples/canvasShowcase/`（canvas-c0-c7 C7）—— 720p headless 6 段
  （路径/渐变/剪裁/合成/离屏层/动画）共 360 帧 @30fps（12s）；画面由保留式场景 + C7 钩子
  `cOBJ2D_CANVAS_DRAW` 经画布绘制，动画段由库 P6（cPATH_ANIM2D/SampleSpline2D/EaseValue）
  驱动。复算：`./build-cmake/canvasShowcase --out .local/video/canvasShowcase-frames`，然后
  `ffmpeg -y -framerate 30 -i .local/video/canvasShowcase-frames/frame_%05d.png -c:v libx264 -preset slow -crf 20 -pix_fmt yuv420p -movflags +faststart .local/video/canvas-showcase.mp4`。
- 示例冒烟：`make smoke`（`tests/smoke/runSamples.sh`）—— headlessCheck / uiCheck / cornellBox /
  mmdViewer / imoScene / gpuCheck 各跑 8 帧（`SMOKE_FRAMES=N` 可调）。缺模型资源的示例
  只画背景，判据是「跑完不崩」。
- 一条命令：`make ci` = `check`（构建 + 单测 + 物理/角色场景）+ `smoke` + `doc-check` + `spv-check` + `lint-strict` + `warnings`。
- `make gpuCheck` 也支持无窗口：`GN_HEADLESS=1` 或 `GN_HEADLESS_FRAMES>0` 时跑同一批 172 项检查。
- `tests/cornellBox` 支持 `CORNELL_HEADLESS=1`（或 `GN_HEADLESS_FRAMES`）：34 帧后把引擎画面写到
  `.local/cornellbox/headless-engine.png`（与 `CORNELL_CAPTURE_ENGINE=1` 的交换链截图逐像素一致）。
- 需要 Vulkan 设备；无 `/dev/dri` 的容器可配 lavapipe（见 `tests/gpu/README.md` 的
  `VK_ICD_FILENAMES`）。
- **平台范围**：纯 Vulkan 1.1（不启用 `VK_KHR_swapchain`），Linux / Windows / macOS
  共用同一份实现；GLFW 负责给出各平台 surface 扩展，引擎侧无分支。
  实测仅 Linux；Windows 已过 `make crosscheck` 的编译检查，macOS（MoltenVK）未实测。

### `cull.debugLine`（已修，2026-11-24）

- 曾长期失败（窗口与无窗口模式都一样）：测试把线段放在世界 `z = +0.5`，相机在原点看向 `-z`，
  `Mat44OrthoVK` 的 `z_ndc = -z_world`，`z_ndc = -0.5` 落在 near 平面外被裁剪，
  中心像素只剩前向 pass 的 clear 色（0.05,0.05,0.1）。改成 `z = -0.5` 后全过（当时 101/101，现 109/109）。

## 实测统计（自动生成）

<!-- AUTO-STATS:BEGIN -->
<!-- 本段由 tests/tools/gen_stats.sh 生成，不要手改；改数字请跑 make stats -->

| 项 | 数值 |
|----|------|
| 单元测试用例 | **1050**（101 个文件）|
| gpuCheck 文件 | 24 |
| gpuCheck 实跑 | `pass=172 fail=0 skip=0` |
| 单测实跑 | `1050 cases, 0 failed, 0 assertions failed` |
| src 源文件 | 240 个 .cpp |
| src 总行数 | 109276 |
| 编译产物着色器 | 63 个 .spv |

<!-- AUTO-STATS:END -->
