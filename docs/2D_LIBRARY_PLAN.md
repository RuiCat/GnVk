# 2D 绘图/动画库补全规划

> **状态**：🚧 规划（2026-12-03）— 本文是 2D 绘图面与 2D 动画库的补全路线图。
> 先规划后动代码；每阶段配 `tests/draw2dCheck` 像素断言站点，收尾出可下载 mp4 showcase。
> 与 [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md) 的边界：UI 控件/排版/主题（阶段 C）归那边；
> 本文只管 **GNg 2D 绘制面 + 2D 动画基座**（L2 声明 / L3 实现 / core 动画筐）。

## 0. 实测基线（2026-12-03，容器内审计）

### 已有能力（不重做）

| 能力 | 锚点 | 现状 |
|---|---|---|
| quad 一族 | `GN_2Ddraw.h` / `vkDraw2d.cpp` | 纯色/纹理/UV/旋转/任意四顶点/9-slice/粗线段/边框/多范围排布 |
| 文本 | `GN_Font.h` / `GN_FontFT.h` | 位图字库 + FreeType 实时字形，两条路径落到 sTEXT_SET |
| CPU 内存线段 | `GN_2D.h:173` `Draw2DLinesToMem` | 软件光栅化，支持闭合环/剪裁区 |
| 矩形剪裁 | `GN_2D.cpp` `ScissorRectSetup/Remove/Get` | 嵌套栈求交（GN_ScissorState）+ 批级 scissor（DA-1202-02） |
| alpha 掩码 | `ImageDrawMaskRect` + eBLEND 14/5 | DST_ALPHA_MASK / BLACK_MASK 混合当遮罩 |
| TRS 变换 | `sTRANSF2D`（GN_2Dmath.h） | x/y/sx/sy/r；负缩放=镜像；视口映射 cVIEW2D |
| 四角渐变 | `ImageDraw4P` + `gn2d.vert` inColor | 每顶点颜色 GPU 插值 = 双线性渐变 |
| 对象分层 | `GN_2Dscene.h` cOBJPTR::OrderMove | 场景图父层组链表 + 层序移动；绘制序=提交序 |
| **离屏 RT** | `vkRenderTarget.cpp` `sIMAGE::BeginRender/EndRender` | **已存在**，但 msaa/is3d/isnew 三参全被 `(void)` 忽略（名不副实，见 Q3） |
| 关键帧动画 | `GN_Frame.h` cFRAME_RC/cFRAME | 移动/缩放/旋转/颜色/纹理移动/声音事件轴 + 缓动 + 发射器 cFRAME_LAUNCHER |
| 时间轴基座 | `GN_AmCtrl.h` sAM_CTRL | 播放模式/时间重设策略/TRS 运行段 |
| 混合模式 | `vkDraw2d.cpp:75-90` | 15 种实现 6 种（0/1/2/5/11/14），其余**静默** fallback NORMAL |

### 缺口清单（本规划的对象）

| 编号 | 缺口 | 定性 |
|---|---|---|
| G1 | 图元：点/圆/弧/环/多边形/贝塞尔/圆角矩形无独立 API | 能力缺口（2D 底层只有 quad 展开） |
| G2 | 通用 2D 变换栈（3×3/2×3 矩阵 Push/Pop/复合） | 能力缺口（现只有参数式 TRS） |
| G3 | 径向渐变、多色标渐变、图案平铺填充、flood fill | 能力缺口 |
| G4 | 非矩形剪裁（圆角/任意路径掩码） | 能力缺口（现只矩形 scissor + alpha 掩码混合） |
| G5 | 2D 图层合成（离屏层 + 不透明度 + 混合叠回主帧） | 半成品（RT 已有，层系统没有） |
| G6 | 缓动库薄：LINEAR_TYPE 仅 5 个标志（NONE/CENTRE/START/END/DOUBLE） | 能力缺口（无标准 ease 族） |
| G7 | 2D 路径动画（沿样条运动）、2D 动画状态机 | 能力缺口（3D 有 cANIM_STATE_MACHINE/样条，2D 没有） |
| G8 | 9 种混合模式静默 fallback（SOFT_LIGHT/BLACK_MASK_BRIGHT/SHADOW/PHANTOM/DEEPEN/REVERSE/REVERSE_HALF/BRIGHT_MAX/BRIGHT_MODU） | 引擎特有语义，**需原始公式裁决**（Q1） |
| G9 | `TextDraw` 空壳、`ImageDrawDitherBlur` 丢 blur/dither 参数 | 名不副实 API（UI_FIX_PLAN A4 遗留，Q4） |
| G10 | `BeginRender` 忽略 msaa/is3d/isnew | 名不副实 API（Q3） |

## 1. 验收基建（Phase 0，先做）

- 新建 `tests/draw2dCheck`：复用 uiCheck 的 lavapipe 离屏 + 像素回读 harness，
  但**不驱动 UI 控件**，直接调 GNg 2D API 画标准图案 → 回读断言。
- 先落 **golden 站点**锁住现有行为（纯色 quad/四角渐变/粗线段/嵌套剪裁/6 种已实现混合），
  后续任何批处理/着色器改动必须过 parity——与 gpuCheck golden 化（D4）同口径。
- 接入 `make draw2dCheck` 并入 `make ci`；站点数写进 tests/README 同一提交。

## 2. 阶段划分（每阶段独立提交、可回滚）

### Phase 1 · 图元补全（G1）

- 路线：**CPU 细分 → 既有三角形批**。批已是三角形对（6 顶点/quad），任意三角形走
  「退化 quad」（第 4 顶点重复）即可零批处理改动；圆/弧/环按角度自适应细分，
  多边形凸扇形/凹耳切，贝塞尔 2/3 阶自适应细分，圆角矩形 = 4 角弧 + 边 quad。
- API 形态（新增，不动旧签名）：`Draw2DPoint/Draw2DCircle/Draw2DArc/Draw2DRing/
  Draw2DPolygon/Draw2DBezier/Draw2DRoundRect`，声明进 `GN_2Ddraw.h`（L2），实现进 vkDraw2d 族（L3）。
- 验收：每图元 ≥2 像素站点（形状覆盖 + 边缘抗锯齿口径如实登记：无 MSAA 时硬边）。

### Phase 2 · 变换栈（G2，Q5 裁决后）

- `sMAT2D`（2×3 仿射）+ `TransformPush/Pop/Mult/Translate/Rotate/Scale/Identity`；
  顶点在 CPU 批组装时过当前矩阵（着色器零改动，保 parity）。
- 与 sTRANSF2D/cVIEW2D 的关系：视口映射仍在最外层，变换栈作用于后台坐标；
  cFRAME 动画不变（参数式），栈是绘制侧补充。
- 验收：嵌套 Push/Pop  parity、旋转+缩放复合与手算矩阵逐像素一致。

### Phase 3 · 渐变/填充扩展（G3）

- 径向渐变：优先 **CPU 顶点色近似**（环带细分，零着色器改动）；精度不够再议专用 shader。
- 多色标线性渐变：色标间条带细分复用四角渐变。
- 图案平铺：wrap 采样 + UV 平铺 API（现 TEXMOV 事件是动画侧，补静态平铺绘制）。
- flood fill：CPU 扫描线（Draw2DLinesToMem 同族内存操作），不进 GPU 批。
- 验收：径向中心/边缘色断言、色标中点色断言、平铺接缝断言、flood 边界断言。

### Phase 4 · 剪裁扩展（G4，Q2 裁决后）

- 圆角剪裁：scissor + 四角 alpha 掩码（复用 DST_ALPHA_MASK 路径，零管线改动）。
- 任意路径掩码：alpha 掩码纹理通道（CPU 光栅化路径到掩码图）；
  stencil 路线需改管线创建契约，代价高，**默认不做**除非裁决。
- 验收：圆角外像素=背景、路径掩码内外断言（uiCheck 的 clip 站点同款手法）。

### Phase 5 · 图层合成（G5，依赖 Q3）

- 基于既有 sIMAGE RT：`cLAYER2D`（离屏目标 + 不透明度 + 混合模式 + 可见性 + 层序），
  合成趟把层按序叠回主帧（复用 2D overlay 批，层纹理当普通 image 画）。
- 先处理 BeginRender 名不副实（Q3）：实现 msaa/2D-3D 切换或诚实改名，二选一。
- 验收：两层不同不透明度叠加的像素断言、层序交换断言、离屏层不污染主帧断言。

### Phase 6 · 动画库补全（G6/G7）

- 缓动函数库：标准 ease 族（quad/cubic/quart/quint/sine/expo/circ/back/elastic/bounce
  的 In/Out/InOut），**旧 LINEAR_TYPE 5 标志保持兼容**（映射或并存，新增 eEASE_TYPE）。
- 2D 路径动画：2D 样条（Catmull-Rom/Bezier）采样 + `cFRAME` 位置事件沿路径驱动；
  3D 样条构建器（GN_Gizmo）不复用（维度/依赖方向不同），2D 版进 core 动画族。
- 2D 动画状态机：参照 3D cANIM_STATE_MACHINE 的状态/转换/参数表/事件设计，
  驱动 cFRAME 播放模式切换（idle/run/jump 式 2D 角色动画）。
- 验收：缓动端点/中点值断言（纯 CPU 单测）、路径动画位置断言、状态机转换单测 + 像素站点。

### Phase 7 · 混合模式裁决批（G8/G9/G10，依赖 Q1/Q4）

- 9 种引擎特有混合：拿到原始公式才实现（**猜公式比不实现更糟**，沿用既有裁决）；
  未裁决前先落 A5 的 GN_DEBUG 首次命中告警（消除静默降级）。
- TextDraw/ImageDrawDitherBlur：删或实现（Q4）；BeginRender 参数（Q3）在 Phase 5 前裁决。
- 验收：每实现一种混合配 A/B 像素站点；删除的 API 全仓零调用核验 + ABI 登记。

## 3. 待裁决（默认不做，动代码前必须拍板）

| 编号 | 问题 | 选项 |
|---|---|---|
| Q1 | 9 种混合模式的公式来源 | 用户提供原始公式 / 按公开标准近似并如实命名 / 保持 fallback+告警 |
| Q2 | 任意掩码路线 | alpha 掩码纹理（默认，零管线改动）/ stencil（改管线契约） |
| Q3 | BeginRender 被忽略的 msaa/is3d/isnew | 实现 / 诚实改名（破坏性内部重命名需登记） |
| Q4 | TextDraw / ImageDrawDitherBlur | 删（零调用核验）/ 实现（抖动模糊需公式） |
| Q5 | 变换栈 API 形态 | 全局当前矩阵（glPushMatrix 式，默认）/ 每调用显式传矩阵 |

## 4. 横切约束

- **ABI**：只新增 API，旧签名零变化；新增导出逐批登记 abi/changes.md；
  批处理/顶点布局改动必须先过 Phase 0 golden parity。
- **分层**：新声明进 L2（GN_2Ddraw.h 族），实现进 L3；core 动画族不反向 include graphics
  （B0a 白名单接缝不新增）；头自含（headers.sh --strict 已阻断）。
- **门禁**：每阶段 `make ci` 全绿；draw2dCheck 站点只增不减；lavapipe 离屏验收，
  真机视觉项如实标「需桌面」。
- **收尾产物**：`2d-library-showcase.mp4`（图元/渐变/变换/图层/动画各一段，720p，可下载）。

## 5. 与其他文档的关系

- [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md)：UI 控件层消费方；其阶段 C（主题/输入快照/排版 256 限）不在本文。
- [REMAINING_GAPS](REMAINING_GAPS.md)：G8/G9/G10 与既有 F1/F2 台账同源，实现后销账。
- [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md)：若 Phase 3/4 需要新着色器，按 V1 模块模式落 modules/。
- 建议顺序：Phase 0 → 1 → 2 → 3 → 6 → 4 → 5 → 7（图元/变换/渐变/动画先行，
  剪裁/图层依赖裁决项靠后，混合模式批最后）。
