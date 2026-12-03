# 2D 画布（cCANVAS2D）实现规划

> **状态**：🚧 规划（2026-12-03）— 在 [2D_LIBRARY_PLAN](2D_LIBRARY_PLAN.md) 补全的底层能力之上，
> 做一个**统一画布绘制面**：路径/填充/描边/状态栈/剪裁/合成/文本/图像，Canvas2D 式对象 API。
> 本文是消费侧集成层规划；底层图元/变换/渐变/stencil/混合的能力补全归库规划，不在这里重做。

## 0. 定位与边界

- **画布 = 即时模式绘制面对象**（`cCANVAS2D`）：调用方每帧显式驱动绘制，对象持有绘制状态。
- 与既有两套 API **共存不替代**：
  - 裸 `GNg::ImageDraw/Draw2DLine/...`：底层面，画布内部也走它；
  - `cSCENE2D/cOBJ2D`：保留式场景图（对象持久 + UpdatePlay），适合 UI/游戏对象树；
  - 画布：适合程序化绘制、特效、图表、编辑器视图、离屏合成——「给我一张面，我画什么你画什么」。
- **分层归属**：`src/graphics/GN_Canvas.{h,cpp}`（**L2**）。路径细分/状态管理是纯 CPU、
  后端无关；只调 GNg 2D 公共面（L2 声明），**零 GN_Vk 直引**（与 UI 同纪律，layers.sh 钉住）。
  实际像素落地仍由 L3 批处理完成——画布不新增后端路径。
- **坐标系**：左上原点、y 向下、后台坐标（引擎既有口径）；视口映射仍由 cVIEW2D 负责。

## 1. 核心设计

### 1.1 目标（画布画到哪）

| 目标 | 机制 | 依赖 |
|---|---|---|
| 屏幕（当前 2D pass） | `Begin()` 校验在 `GN_VkBegin2DPass` 内，直接进批 | 无 |
| 离屏图像 | `Begin(sIMAGE*)` → `BeginRender`（msaa/isnew 参数已裁决实现）→ 画 → `End()` | 库 P5（Q3 实现） |

- Begin/End 成对，RAII 守卫可选（参照 sFRAME_3D_SCOPE 教训：漏 End 静默黑屏/污染主帧）。
- 离屏画布即 `cLAYER2D`（库 P5）的绘制面——图层合成与画布是同一套 RT 机制的两个消费方。

### 1.2 状态模型（与 Q5「传值」不冲突）

- **引擎 API 保持无全局状态**（Q5 裁决）；画布对象**内部**持有状态栈：
  `Save()/Restore()` 压/弹 { 变换矩阵 sMAT2D、globalAlpha、blend 模式、剪裁区、
  填充/描边样式、字体、线宽/cap/join }。
- 每次绘制调用把当前状态**按值传**给底层 API（矩阵走 `const sMAT2D *xf` 参数，
  alpha/blend 走既有参数）——状态栈是画布对象的封装，不是引擎全局栈。
- 状态栈深度上限登记（参照剪裁栈 GN_SCISSOR_LV_NUM 口径，GN_DEBUG 越界告警）。

### 1.3 路径（cPATH2D）

- 保留式路径对象：`MoveTo/LineTo/ArcTo/Arc/BezierCurveTo/QuadraticCurveTo/
  Rect/RoundRect/Ellipse/ClosePath`；`Clear()` 复用。
- `Fill(path, rule)` / `Stroke(path)`：细分复用库 P1 图元（圆/弧/贝塞尔/圆角矩形），
  填充规则 **nonzero / evenodd**（耳切/扇形细分时按规则处理孔洞）。
- 描边：线宽 + cap（butt/square/round）+ join（miter/bevel/round）；
  粗线段展开复用 Draw2DLine 的垂直 quad 手法，join 处按类型补几何。
- 路径可变换：`Transform(path, sMAT2D)` 纯函数（Q5 传值口径）。

### 1.4 样式（填充/描边共用）

| 样式 | 机制 | 依赖 |
|---|---|---|
| 纯色 | 既有 quad 顶点色 | 无 |
| 线性渐变（多色标） | 色标条带细分 → 四角渐变（库 P3） | 库 P3 |
| 径向渐变 | 环带细分顶点色近似（库 P3） | 库 P3 |
| 图案 pattern | 图像 + repeat/no-repeat + 变换矩阵 | 库 P3 平铺 |

- 样式是值对象（`sCANVAS_STYLE`：类型 + 色标数组 / 图像指针 + 参数），可复用可比较。

### 1.5 剪裁与合成

- `ClipRect(x,y,w,h)`：走既有嵌套 scissor 栈（求交）。
- `ClipPath(path, rule)`：走 **stencil**（库 P4，Q2 裁决）；与矩形剪裁求交；
  嵌套经 Save/Restore 管理 stencil 位平面。
- `globalAlpha` + `SetBlend(eBLEND_MODE)`：15 种（库 P7 标准公式实现后全量可用；
  未实现模式过渡期如实告警，不静默）。
- `DrawImage(img, srcRect, dstRect)` / `DrawImage9Square(...)`：复用既有 API。

### 1.6 文本

- `FillText(text, x, y, style)` / `StrokeText(...)`：走 cTEXT_ART/FreeType 既有路径；
  字体/字号/对齐进状态栈；描边文字 = 字库 quad 多偏移叠画（如实登记近似口径）或
  FreeType 轮廓提取（后者依赖库 P1 路径填充，列为可选增强）。

### 1.7 动画/场景集成（可选段）

- 画布是即时面：动画由 cFRAME/缓动库（库 P6）每帧驱动状态 → 重绘，画布不自带时间轴。
- `cSCENE2D` 对象可提供 `OnDrawCanvas(cCANVAS2D&)` 钩子（保留式对象用画布画自定义内容），
  是否做列为待裁决（Q-C3）。

## 2. 阶段划分（每阶段独立提交、draw2dCheck 站点只增不减）

| 阶段 | 内容 | 硬依赖 | 验收 |
|---|---|---|---|
| C0 | 骨架：cCANVAS2D 对象/Begin/End/Clear/目标切换 + RAII 守卫 + golden 站点 | 库 P0 | 屏幕/离屏各 1 站点；漏 End 守卫断言 |
| C1 | 状态栈 Save/Restore + 纯色矩形/直线绘制（矩阵传值） | 库 P2 | 嵌套状态 parity、Restore 后逐位还原 |
| C2 | cPATH2D + Fill/Stroke（nonzero/evenodd、cap/join） | 库 P1 | 每路径类型 ≥2 站点；孔洞/evenodd 断言 |
| C3 | 渐变/图案样式 | 库 P3 | 色标中点/径向中心边缘/平铺接缝断言 |
| C4 | ClipRect/ClipPath + globalAlpha/blend | 库 P4/P7 | 剪裁内外、嵌套、alpha 叠加断言 |
| C5 | DrawImage/文本 | 无（既有 API） | 图文混排站点、FillText 与 OutText parity |
| C6 | 离屏画布 ↔ cLAYER2D 集成 | 库 P5 | 两层合成/层序/不污染主帧 |
| C7 | （可选，Q-C3）场景图钩子 + 动画联动 showcase | 库 P6 | canvas-showcase.mp4 |

收尾产物：`canvas-showcase.mp4`（路径/渐变/剪裁/合成/离屏层/动画各一段，720p 可下载）。

## 3. 待裁决

| 编号 | 问题 | 选项 |
|---|---|---|
| Q-C1 | API 命名风格 | HTML5 Canvas 式（moveTo/fill/stroke，默认）/ 引擎 GN 式（PathMoveTo/PathFill） |
| Q-C2 | 描边 cap/join 完整度 | 全量（butt/square/round × miter/bevel/round，默认）/ 先 butt+miter 最小集 |
| Q-C3 | cSCENE2D 画布钩子 | 做（C7）/ 不做（画布纯独立面） |

## 4. 横切约束

- **ABI**：只新增（cCANVAS2D/cPATH2D/sCANVAS_STYLE 新导出），旧签名零变化；逐批登记 abi/changes.md。
- **分层**：画布在 L2、零 GN_Vk、头自含（headers.sh --strict）；不新增 layers 白名单接缝。
- **parity**：画布上线前后，裸 API 的 golden 站点逐位不变（画布是 additive 消费方）。
- **门禁**：每阶段 make ci 全绿；draw2dCheck 站点写进 tests/README 同一提交。

## 5. 与其他文档的关系

- [2D_LIBRARY_PLAN](2D_LIBRARY_PLAN.md)：能力供给方（P0–P7）；本文是其消费侧集成，
  依赖关系见 §2 表；两文阶段可交错推进（C0/C1 只需库 P0/P2）。
- [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md)：UI 控件未来可选用画布画自定义内容，但本轮不动 UI。
- [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md)：画布不新增后端模块；stencil/混合管线变体归库 P4/P7。
