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

## 3. 裁决记录（2026-12-03 用户拍板）

| 编号 | 问题 | **裁决** |
|---|---|---|
| Q-C1 | API 命名风格 | **GN 风格**：PathMoveTo/PathLineTo/PathArc/PathBezier/PathFill/PathStroke、CanvasSave/CanvasRestore 式（对象方法也带 GN 语义前缀，不用 HTML5 裸名）；§1 设计中的 HTML5 名是实现时映射参照 |
| Q-C2 | 描边 cap/join | **全量**：butt/square/round × miter/bevel/round 九组合，C2 一次做全 |
| Q-C3 | cSCENE2D 画布钩子 | **保留**：做 OnDrawCanvas 钩子（C7 纳入范围，保留式对象可用画布画自定义内容） |

## 4. 横切约束

- **ABI**：只新增（cCANVAS2D/cPATH2D/sCANVAS_STYLE 新导出），旧签名零变化；逐批登记 abi/changes.md。
- **分层**：画布在 L2、零 GN_Vk、头自含（headers.sh --strict）；不新增 layers 白名单接缝。
- **parity**：画布上线前后，裸 API 的 golden 站点逐位不变（画布是 additive 消费方）。
- **门禁**：每阶段 make ci 全绿；draw2dCheck 站点写进 tests/README 同一提交。

## 5. 全量替换旧 2D API 的复杂性分析（2026-12-03，实测）

> 问题：画布建成后，能否用 cCANVAS2D **全量替换**旧 2D API？结论先行：
> **物理删除式替换（方案 C）复杂度最高且与既有裁决冲突，不建议；公开面收敛式替换（方案 B）是合理上限。**

### 5.1 实测基数

| 项 | 数值 | 取证 |
|---|---|---|
| 旧 2D 绘制 API 调用点 | **≈254 处**（src 181 / examples 36 / tests 37） | 逐 API grep（排除声明/定义/注释） |
| src 内消费者分布 | ui 12 文件（最大头，PopDlgRun 24 / PageSlider 17 / Palette 14…）、core 5（动画筐字/光环/Def 宏）、graphics 4（字体/帧）、input 1、media 1 | 按模块统计 |
| 2D API 族导出符号 | **37 个**（ImageDraw 族/Draw2DLine/OutText/ImageLoad 族/RenderFinish…） | `nm -D` |
| 高频调用 | ImageDraw src 122 处；OutText examples 24 处（文本每字形一 quad，逐帧热路径） | grep |
| 零调用 API | TextDraw（空壳）、ImageDrawFull | grep（Q4 已裁决实现 TextDraw） |

### 5.2 复杂性来源（按深度排序）

1. **语义冲突（最深）**：旧 API 是无状态自由函数，画布是有状态对象。全量替换意味着每个调用点
   都要有画布实例——要么引入**全局默认画布**（重新引入全局状态，与 Q5 传值裁决、B7 static
   收敛方向直接冲突），要么**实例穿透**（19 类 UI 控件 + 字体引擎 + 动画筐的绘制签名全部加参，
   内部 ABI 连锁变更）。
2. **画布本身建在旧 API 上**：画布是 additive 消费方，像素落地仍走 vkDraw2d 批处理。
   「删旧 API」等于让画布直接吸收全部特殊语义（texID 图集映射、9-slice、mask、抖动、
   渐变 quad、批级 scissor 封批）——**重写 vkDraw2d**，golden parity 基准全量重建。
3. **约 1/3 的「旧 2D API」根本不是绘制**：ImageLoad/ImageSaveToFile/ImageToData（资源管理，
   11 处调用）、Draw2DLinesToMem（CPU 内存光栅化，不走 GPU）、RenderFinish（帧编排）、
   SetAlphaColorKey/Draw2DAlphaDirection（全局状态）、scissor（cVIEW2D 方法）——画布化无从谈起，
   这些必须保留或另立归宿。
4. **热路径性能**：文本渲染每字形一 quad、UI 逐帧重绘；画布的路径细分/状态栈开销在字形热路径
   不可接受——字体引擎内部必须保留直接 quad 路径，「全量」在引擎内部做不到。
5. **ABI 与外部消费者**：37 个导出符号是公开面，仓外消费者未知（用户其他工程）；删除 = 破坏性
   ABI 变更，需登记 + 接口版本升级（现 2.2.0）。.gui 存档不含绘制调用（存类名/eUI_TYPE），不受影响。
6. **验收基准重建**：tests 37 处调用 + uiCheck 15 站点 + gpuCheck 2D 站点 + golden 全以旧 API
   为 oracle；替换后参考基准本身变了，等于重做验收体系（D4 去 oracle 化的工作量重演）。

### 5.3 三方案对比

| 方案 | 内容 | 改动量 | ABI | 风险 |
|---|---|---|---|---|
| A 共存（默认） | 画布新增，旧 API 不动，新代码可选画布 | 0 调用点迁移 | 只新增 | 无 |
| B 公开面收敛 | examples（36）+ UI（~90）迁画布；引擎内部（字体/动画筐/批处理）保留旧 API 作实现基座；旧绘制 API 降为内部口径（符号保留，文档/公共头清单不再推荐） | ≈130 点 + UI 控件状态穿透 + uiCheck 改造 | 新增 + 内部签名变更登记 | 中：UI 逐类视觉验收（部分需真机） |
| C 物理删除 | 254 点全迁 + vkDraw2d 重写进画布 + 37 符号删除 + golden 重建 | 数倍于 B | **破坏**（37 符号移除 + 版本升级） | 高：热路径性能、全局状态冲突、验收基准重建 |

### 5.4 方案 B 的上下文依赖分析（2026-12-03，实测）

**B 的迁移只改「绘制调用形态」，不改「上下文读取」**——这是复杂度的关键边界。实测依赖如下：

#### a) 依赖图（迁移后）

```
examples (L6) ──> cCANVAS2D (L2，须进 public_headers.txt)
UI 控件 (L5) ──> cCANVAS2D (L2)            向下，合法
cSCENE2D (L2) ──OnDrawCanvas──> cCANVAS2D  同层（Q-C3 已裁决保留）
cCANVAS2D (L2) ──> 旧 2D API 声明 (L2) ──链接──> vkDraw2d (L3)
core 动画筐/字体 (L1) ──> 旧 API (L2)      既有白名单接缝，B 不动它
```

画布零 GN_Vk 直引；后端上下文（批/管线/scissor/RT）全部封装在旧 API 实现内，画布不新增后端耦合。

#### b) 画布实例穿透：既有载体 sUI_LEVEL 父链（实测）

- UI 每帧上下文已经在穿透：`cUI_SCENE::UpdatePlay`（GN_UI.cpp:691）栈上建 `sUI_LEVEL uilv0`
  → `UpdateRun(updatetime, sUI_LEVEL *parent)` 逐层下传；19 类控件**全部已接收 parent 链**。
- `sUI_LEVEL` 是 POD（`memset` 置零是契约，GN_UI.cpp:702 注释明示）——**加一个
  `cCANVAS2D *canvas` 指针字段与 POD 契约兼容**（置零=nullptr=走旧路径），控件经
  `parent->canvas` 取画布，**19 类控件绘制签名零改动**。
- 代价：sUI_LEVEL 构造点不止场景入口——GN_UI.cpp:78（布局模板代码）、GN_UiListGui.cpp:176
  等至少 3 处，每处都要复制 canvas 字段；**sUI_LEVEL 是公共类型，布局变更需 ABI 登记**
  （外部消费者需重编译）。备选：canvas 挂 cUI_GROUP 成员经 `parent->node` 到达——
  同样动一个公共类型布局，二选一实施时定。
- nullptr 兼容：canvas 字段为空时控件走旧 API 原路径——**B 可逐控件增量迁移**，
  不需要一次全迁，每步 uiCheck parity 可验。

#### c) UI 读的全局上下文（B 不替换，保持原样）

| 上下文 | 读取量（src/ui 实测） | B 中的归宿 |
|---|---|---|
| ViewCur（mouseMX/MY 33、orthoW/H 13、HitRange 7、ScissorRectSetup/Remove 8…） | 66 处 | 输入/视口/剪裁上下文，**不进画布**（输入直读已裁决 by-design） |
| GN::Mouse | 60 处 | 同上，by-design |
| GN::RunRec（aFont 默认字体 + 诊断） | 25 处 | 画布文本状态的**默认值来源**仍是 RunRec.aFont，画布只按值传 |
| DrawRange（默认绘制范围全局） | 23 处 | 排版全局，不动 |
| GT_AppDefault*（默认颜色/字体式样） | 7 处 | 全局默认值，不动（B0a 已移出伞头守卫） |

#### d) 旧 API 自身的上下文（画布必须保持语义）

实测 vkDraw2d 读：GN_Vk.initialized/vbuf/vcnt/vmax（批）、pipelineLayout/pipeline/
lastBlendMode（管线缓存）、alphaDirection、s2DRes（批级 scissor）、descriptorPool/device。
隐含前提：**调用必须在活跃 2D pass 内**（inRenderPass/activeRT）。画布 Begin 校验此前提；
离屏画布切换 activeRT，End 必须还原（BeginRender 既有语义）。

#### e) 剪裁状态归属（实施前需定的唯一新裁决点）

scissor 栈当前是全局（GN_ScissorState + cVIEW2D 方法），UI 有 8 处直接调
ScissorRectSetup/Remove。画布 ClipRect **默认封装同一全局栈**（语义不变、与 UI 直接调用可互操作），
不做画布私有剪裁栈——否则两套剪裁状态互相打架。stencil 路径剪裁（库 P4）同理走全局附件状态。

#### f) 对 §5.3 工作量估计的修正

B 的 ≈130 点迁移实为「绘制调用形态替换」，上下文读取零改动；真正新增工作是
**穿透机制（1 字段 + ≥3 构造点复制 + 场景入口注入）+ 逐控件 uiCheck parity**。
公共类型布局变更 1 处（sUI_LEVEL 或 cUI_GROUP）需 ABI 登记；19 类控件签名零改动。
风险从「中」下调为「中低」：增量迁移 + nullptr 兼容路径使每步可回滚。

### 5.5 结论与建议

- **C 与既有裁决冲突**（Q5 传值/无全局状态、B7 static 收敛、ABI 零差异口径），且字体热路径
  决定了引擎内部永远需要直接 quad 层——「全量替换」在物理上不成立。
- **建议上限是 B**：替换的实质是**公开面收敛**（业务/UI 消费方走画布，旧 API 退居引擎内部
  实现基座），不是物理删除。B 可分阶段：先 examples 迁移（无 ABI 风险）验证画布表达力，
  再裁决 UI 迁移（需控件状态穿透设计 + 真机视觉验收）。
- 无论 A/B，**资源管理/帧编排/CPU 内存绘制三类 API 永不进画布**，保留原归宿。
- 是否启动 B、何时启动，待用户裁决（不阻塞 C0–C7 画布建设）。

## 6. 与其他文档的关系

- [2D_LIBRARY_PLAN](2D_LIBRARY_PLAN.md)：能力供给方（P0–P7）；本文是其消费侧集成，
  依赖关系见 §2 表；两文阶段可交错推进（C0/C1 只需库 P0/P2）。旧 API 替换复杂性见 §5。
- [UI_REFACTOR_PLAN](UI_REFACTOR_PLAN.md)：UI 控件未来可选用画布画自定义内容，但本轮不动 UI。
- [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md)：画布不新增后端模块；stencil/混合管线变体归库 P4/P7。
