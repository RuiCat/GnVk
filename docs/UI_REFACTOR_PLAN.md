# UI 修复与分层分离规划

> **状态**：✅ 现行（2026-12-03）— **阶段 A 与阶段 B（B1–B5）全部落地**，本文转为 UI 分层口径文档。
> 阶段 A：A1/A2/A3/A6 + A7 核实为真缺陷并修掉（DA-1202 批）；A4/A5/A8 的裁决与遗留见各行。
> 阶段 B：B0 经实测重新定性——「头自含」做不到（上游 7 个头依赖伞头 `GN.h` 的 typedef/宏），
> 改为「层内依赖方向」口径（`ui_layers.sh` 门禁，首跑即抓到一处真实 U1→U2 反向依赖）；
> B1/B1b（注册表分离 + `GN_UI.h` → `uiTypes.h`(U0) + `uiGroup.h`(U1)）、B2（四层目录）、
> B3（三层 `.a` 分层编译，2026-12-03）、B4（门禁）、B5（文档收尾）均已落地，符号名零变化。
> B0a（上游头自含）已于 2026-12-03 落地（UI 头 12/12 自含，见 §4.3 B0a 行）。
> **待裁决**：阶段 C 三项（主题/输入快照/排版动态化），默认不做。**

## 0. 结论摘要

1. **先修再分**：阶段 A 每一项都顺手补一个 `tests/uiCheck` 站点。当前 19 类控件只有 5 类有像素断言、
   共 12 站点；不加护栏就做 move-only 迁移，出问题时无法区分「本来就这样」和「搬坏了」。
2. **分层只做 move-only**：只挪文件、补 include、拆注册表；**符号名零变化、ABI 基线 4217 符号不变**。
   （与 [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md) 不同：vk 那轮允许破坏性重命名，UI 这轮不允许——
   `.gui` 存档里带类名与 `eUI_TYPE` 数值，改名会破存档。）
3. **真正的前置条件是头文件自含**，不是目录结构。实测：单独编译 `#include "GN_UI.h"` 报 4 类错误
   （`GNg` 未声明、`GN_API` 不是类型…），现在全靠 `GN.h` 先行包含。这条不修，按层编 `.a` 必然失败。
4. **明确不做**：输入直读重构（已裁决 by-design，见 [UI_FIX_PLAN](archive/plans/UI_FIX_PLAN.md) §2）、
   保留式→即时式重写、`.gui` 格式变更。

## 1. 实测基线（2026-12-02，容器内）

| 项 | 值 | 取证 |
|---|---|---|
| UI 源文件 / 行数 | 32 个 / 16388 行 | `wc -l src/ui/*` |
| 头文件 / .cpp / `.inc` 片段 | 10 / 14 / 8 | `ls src/ui` |
| 零绘制文件 | 9 个（`GN_Layout.cpp` 1094、`GN_UiPopDlgSetup.cpp` 780、`GN_UiDataIO.cpp` 752、`GN_UiPopDlgIO.cpp` 545、`uiDataIO.inc` 524、`GN_UiPopDlgMenu.cpp` 489、`GN_UiListGui.cpp` 369、`uiSelectList.inc` 254、`GN_UiBase.cpp` 38） | 逐文件 `grep -c ImageDraw` |
| 直引 `GN_Vk` | **0 处**（2 处命中均为注释里的「仿 GN_Vk」） | `grep -rn GN_Vk src/ui/` |
| 直读 `GN::Mouse` / `ViewCur->mouseMX` | 58 处 / 13 文件 | `grep -rn "GN::Mouse" src/ui \| wc -l` |
| 头自含性 | **10 个头全部不自含** | `g++ -fsyntax-only` 单头测试 |
| 控件类型 | 19（`eUI_TYPE`），5 类有像素断言 | `GN_UI.h:13` / `tests/uiCheck` |
| 门禁基线 | 单测 1023/0、uiCheck 12/0、gpuCheck 172/0、smoke 14/0 | 容器内实跑 |
| 分层门禁现状 | `ui` 整体记 L5，`layers.sh` 只查对外不查内部 | `tests/lint/layers.sh:40` |

**UI 对外依赖是干净的**：零 `GN_Vk` 直引，只走 `GNg::ImageDraw/LineFrame2dDraw/OutText` 与 `ViewCur`。
这让 U0/U1 做到「零后端依赖」是现实目标，不是画饼。

## 2. 问题清单（先按性质分类，不混着修）

| 编号 | 问题 | 锚点 | 定性 |
|---|---|---|---|
| F1 | 15 种混合模式只实现 6 种（0/1/2/5/11/14），其余 9 种**静默**回退 NORMAL | `_Vulkan/vkDraw2d.cpp:29-44`、`vkInit.cpp:346-372` | 能力缺口 + 静默降级 |
| F2 | `TextDraw()` 是空函数；`ImageDrawDitherBlur()` 忽略 `blur`/`dither` 直接转 `ImageDraw` | `_Vulkan/vkDraw2d.cpp:259`、`:223-227` | 名不副实（API 说谎） |
| F3 | 首笔可见字形落到 `defaultDS` 白纹理 → 渲染成实心块，必须屏外 warmup 一次 | `_Vulkan/vkDraw2d.cpp:23`（DS 回退）、`GN_FontFT.cpp:100-109`（图集懒创建） | 真缺陷（初始化顺序） |
| F4 | `sARRANGE_FMT() {}` 十个成员全未初始化 | `GN_Layout.h:54` | 真缺陷候选（UB），需实测定性 |
| F5 | `cSCROLL_LIST` 位置双来源：`InitStyleToData(_x,_y)` / `SetPos()` 定原点，`UpdateRun(dt, parent)` 只取父组颜色 | `uiScrollList.inc:71-74`、`GN_Def.h:444-450` | 契约陷阱（示例踩中：列表全画在原点） |
| F6 | `aShowInFrame=true` 设了 scissor，离线帧里超框内容仍可见 | `uiScrollList.inc:192/217`、`GN_2D.cpp:80` | **待核实**（可能只是批延迟，勿先当 bug 修） |
| F7 | 排版上限 256 行 / 256 列 | `GN_Layout.cpp:33-38`（`sROW_COUNTER` 饱和） | 能力边界（已登记，已防栈破坏） |
| F8 | `tests/uiCheck/README.md` 写「10 项」，实际 12 站点（缺两条 scissor 回归） | `tests/uiCheck/README.md:15` | 文档漂移 |
| F9 | headless 下 `zTextOffset` 恒 0，滚动动画不推进（DA-1130-14） | `uiScrollList.inc:246-252`、`examples/uiShowcase/main.cpp` 注释 | 未定位 |

> 命中「零绘制 ≠ 无控件依赖」：`GN_UiPopDlgSetup.cpp`（780 行）不画东西，但它调 `cPALETTE` / `cTEXT_INPUT`，
> 所以它属 U2 而非 U0。分层只能按**依赖**分，不能按 `ImageDraw` 计数分。

## 3. 阶段 A — 修复（先做，按风险从低到高）

每项都要求：改完立即 `make uiCheck` / `make check`，新增站点写进 `tests/uiCheck/README.md` 同一提交。

### A1 · F8 文档漂移（最低风险，10 分钟）✅ 已做

- 改：`tests/uiCheck/README.md` 站点表补 `ui.scissor.beforeText` / `ui.scissor.afterText`，标题「10 项」→ 12；
  同时把「已知约定」里「字体先行」一条标注为「F3 修复后可取消」。
- 验收：`make doc-check` 通过（README 内数字不在自动校验范围，人工核对）。

### A2 · F4 未初始化成员（先定性，再改）✅ 已做（并揪出 DA-1202-01 除零崩溃）

- 核实：`grep -rn "sARRANGE_FMT [a-z]" src/ | grep -v ArrangeFmt` 找持有成员但只赋值部分字段的位置；
  用 `make asan`（含 UBSan）跑 `testLayout` 复现。
- 改：`sARRANGE_FMT() {}` → 与 `ArrangeFmt(false)` 等价的成员初始化列表（`rect_fill=false`、其余 0）。
  **不允许顺手改语义**：`ArrangeFmt(false)` 是既有默认，构造函数对齐它即逐位等价。
- 验收：`tests/unit/testLayout.cpp` 加 1 例（默认构造后断言 10 个字段）；`make gpuCheck` 数值不变。

### A3 · F3 首笔字形白块 → 落在「静默退回白纹理」机制上 ✅ 已做（DA-1202-04）

- 根因：`ImageDraw` 在 `img && !img->vkImageView` 时直接 return；图集刚创建、描述符集未建时走
  `GN_Vk.defaultDS`（纯白 1×1），字形 UV 采样到白 → 实心块。
- 改：`GN_FontFT` 图集创建后立即建描述符集（或 `ImageDraw` 里对「有 `vkImage` 无 `vkDescriptorSet`」
  的情况做一次惰性创建），使首笔即可正确采样；`examples/uiShowcase` 的 warmup 保留但标「历史兼容」。
- 验收：uiCheck 新增 `ui.text.firstGlyph`（刻意让文本是第一笔绘制，断言区域**不是**纯白块）；
  `make uiShowcaseVideo` 顶部大字号标题可读（顺带压掉 CHANGELOG 登记的「大字号实心块」遗留）。

### A4 · F2 空壳 / 名不副实 API（需裁决形态）

- 事实：`TextDraw()` 空实现（注释自称「stub」）；`ImageDrawDitherBlur()` 丢弃 `blur`/`dither`。
- 建议（默认）：`TextDraw` 全仓零调用 → 删除；`ImageDrawDitherBlur` 若零调用也删除，否则改名为
  `ImageDrawDitherBlurIgnored`（诚实命名）或实现抖动模糊。
- 需用户拍板：**删** or **实现**。实现要原始公式，与 F1 的 9 种混合模式同一类工作量。

### A5 · F1 混合模式静默回退（只加告警，不实现数学）

- 改：`GN_DEBUG` 下首次命中未实现模式时 `GN_Log` 一次（带模式号），并登记「已实现 6/15」到
  `DEFECT_ANALYSIS.md`；不改变任何渲染行为。
- 理由：9 种 Photoshop 混合需要原始公式（正片叠底/柔光/强光等的逐通道数学），猜公式比不实现更糟。
- 验收：`make warnings` 无新增；uiCheck 加 1 例（模式 9 下不崩、不刷屏）。

### A6 · F5 位置双来源（契约文档化 + debug 断言）✅ 已做

- 改：`cSCROLL_LIST::UpdateRun` 里若从未 `SetPos`/`InitStyleToData` 定位过（原点仍 0,0）而传入
  `parent` 非空，`GN_DEBUG` 下 `GN_Log` 提示；注释补一段「绘制原点只来自 SetPos/InitStyleToData」。
- 可选（需裁决）：未显式定位时以 `parent->x/y` 为原点——这会改变现有调用方行为，默认不做。
- 验收：`examples/uiShowcase` 改用自己的 `SetPos(660,150)`（示例修正），画面与预期一致。

### A7 · F6 裁剪是否真失效 ✅ 已核实为真缺陷并修复（DA-1202-02 批级 scissor）

- 做法：uiCheck 加 `ui.scrolllist.clip` —— 列表外框 200×100、子项跨框，回读框外像素必须为背景色。
- **结论（2026-12-02）**：FAIL，是**真缺陷**，根因不是 DA-1130-13，而是「顶点批攒到帧末、共用最后一次 scissor」
  → 记 DA-1202-02，改为批级 scissor（`batchScissor`）+ `GN_VkSetScissor` 变化处封批。顺带揪出批表错位（DA-1202-03）。
  站点 `ui.scrolllist.clip` 现在守住这条。

### A8 · F9 滚动动画不推进（独立一轮，可能牵出输入采样问题）

- 现状：`SetOffsetRatio` 已补 `zReArrange`（DA-1130-14 部分修复），但 headless 下 `zTextOffset` 仍恒 0。
- 做法：在 `uiScrollList.inc:246` 与 `SetOffsetRatio` 出口加临时打印，确认是「值没写进去」还是
  「写了但下一帧被重置」（`RePos`/`InitStyleToData` 清 0）；定性后再决定是否引入输入采样快照（见 C2）。
- 验收：uiCheck 加 `ui.scrolllist.offset`（设 0.5 后读回比率 > 0）。

## 4. 阶段 B — 分层分离

### 4.1 目标结构

```
src/ui/
  base/        U0   uiTypes.h（eUI_TYPE / iUI_OBJECT / cSHARE_DATA / sUI_LEVEL）
                    uiLayout.{h,cpp}（靠边 + 排版算法）            ~1100 行
  widgets/     U1   uiGroup.{h,cpp}（cUI_GROUP / cUI_PTR / cUI_SCENE）
                    uiBase.{h,cpp} + 8 个 .inc（滚动/选择/滑杆/色谱/摇杆）  ~3300 行
  composite/   U2   fbrowser/ listtree/ textin/ popdlg/ listgui/ + uiRegistry.cpp  ~9500 行
  editor/      U2+  uiPopDlgIO.{h,cpp}（唯一的编辑器插件耦合点）      ~545 行
```

### 4.2 依赖规则（进 `tests/lint/ui_layers.sh`）

| 层 | 允许 | 禁止 |
|---|---|---|
| U0 `base/` | 几何类型（`sRECT2`/`sDRAW_AREA_`/`sIMAGE` 声明）、C 库 | `ImageDraw` / `OutText` / `LineFrame2dDraw` / `ViewCur` / `GN_Vk` / 上层头 |
| U1 `widgets/` | U0 + GNg 2D 绘制 API + `ViewCur` | U2 / `editor/` / `GN_Vk` |
| U2 `composite/` | U0 / U1 | ——（只许向下） |
| `editor/` | U0–U2 + 编辑器插件头 | 被 U0/U1 反向 include |

与 `layers.sh` 的关系：`layers.sh` 维持 `ui` = L5 不变（对外口径不动），UI 内部子层由
`ui_layers.sh` 单独判定，两者都进 `make lint-strict`。

> **2026-12-03 门禁升级**：上表 U0 的「禁 ImageDraw/OutText/LineFrame2dDraw/ViewCur」与全 UI 的
> 「禁 GN_Vk 直引」已从约定升级为 `ui_layers.sh` 检查项（剥注释后判使用，传递 include 带进声明不算违规；
> 注入探针实证两类违规都能抓到）。分离事实核验：U0 源文件零绘制调用、`libgn_ui_base.a` 零绘制未定义符号、
> vk 三层 `.a` 零 `GNu::` 引用；唯一反向接缝是 `GN_EngineContext.cpp` 门面持有 `&GN_UiBrowserState`
> 指针（B7-4 白名单，只取地址不调 UI 逻辑）。

### 4.3 步骤（每步独立提交、可回滚）

| 步 | 内容 | 产出 / 门禁 | 回滚点 |
|---|---|---|---|
| ~~B0~~ | ~~头自含~~ **改为「层内依赖方向」口径**（见下方实测结论） | `ui_layers.sh` 进 `lint-strict`；0 反向依赖 | `snap_create` |
| **B0 实测结论（2026-12-02，原计划被推翻）** | 逐个 `-fsyntax-only` 后分三层原因：①缺 `GN_API`（定义在 `containers/baseTypes.h`）——所有 UI 头都缺，属最小前置；②**子头依赖伞头**：`GN_Parallel.h`/`_Sys/GN_Sys.h` 用 `GN.h` 里的 `GT_PFUNC_VOID`（GN.h:103）、`GN_USING_PARALLEL_MAX` 等 typedef/宏，加 include 修不了；③**层级倒置**：`GN_Font.h`（L2）用 `sDRAW_AREA`（定义在 `src/ui/GN_Layout.h`，L5）、`GN_2D.h`（L2）用 `sIMAGE` 完整定义（在 `_Vulkan/vkImageTypes.inc`，L3，带 5 个 Vulkan 句柄）。结论：**「头自含」需要先做 `settle` 级重构（typedef 下沉 + sDRAW_AREA/sIMAGE 上提），不是补 include 能完成的** | B0 降级为「层内依赖方向」，由 `ui_layers.sh` 判（已验证有效）；头自含另立 B0a 待裁决 | —— |
| B0a | ✅ **已做（2026-12-03）**：上游头自含落地，实测依赖闭包比原计划三件事更深，一并处理——①`GT_PFUNC_*` 六个函数指针 typedef + `GN_USING_PARALLEL_MAX` 下沉 `containers/baseTypes.h`（GN.h 改包含）；②`sDRAW_AREA_` 家族上提 `graphics/GN_DrawArea.h`，**扩展**：`eENTER_TYPE/sARRANGE_FMT/ArrangeFmt/sDRAW_RANGE/DrawRange`（GN_Font.h 需要）与 `GNu::eNEAR_TYPE/eNEAR_MODE`（GN_Font.h 签名引用，保持 GNu 命名空间）一并上提，实现仍留 ui/GN_Layout.cpp；③`sIMAGE` 上提 `graphics/GN_ImageTypes.h`（Vulkan 句柄保留原类型，vulkan.h 是第三方 SDK 头不算引擎层），**扩展**：2D 绘制 API 声明上提 `graphics/GN_2Ddraw.h`（GN_2D.h inline Show 调 ImageDraw）、`extern sIMAGE Image` 移入 GN_ImageTypes.h（避免循环）；④计划外实测发现：`GN_3Ddecal.h` include 伞头 `<GN.h>` 的旧 hack 造成 GN_VkApi.h 包含循环，拆除改 baseTypes；`GN_Init.h` 六个默认值 extern 移出 `_GN_H_` 守卫（公开配置变量）；GN_Sys.h 自带 GN_SysDef.h、GN_Parallel/GN_File/GN_Format/GN_String/GN_Base/GN_Color/GN_AmCtrl/GN_Frame/GN_RunRec/GN_2Dmath/GN_2Dtype 等补最小合法向下 include；⑤core/GN_Frame.h → graphics 四头（GN_ImageTypes/GN_2Dmath/GN_Font/GN_2D）为 L1→L2 值成员/默认参所需，按既有白名单先例登记 layers.sh | **UI 头 12/12 自含**（headers.sh src/ui）；同日扩展把 UI 链外 18 个失败头也收清零：**全仓 181/181**，`headers.sh --strict` 进 lint-strict（任何失败即阻断），headers-baseline.txt 清空；`nm -D` 4431 符号零差异 | `snap-20261203-014753` / `snap-20261203-054537` |
| B1 | ✅ **已做（注册表部分）**：`GN_UI.cpp` 771→710 行，工厂 + 类型名表 + 可替换回调 + 插件挂接搬进新 `widgets/uiRegistry.cpp`（98 行），move-only、符号名与初始化值不变。**未做**：`GN_UI.h` 的 U0/U1 类型拆分（`base/uiTypes.h` + `widgets/uiGroup.h`），见 B1b | 单测 1024/0 | `snap-20261202-224009` |
| B1b | ✅ **已做**：`GN_UI.h` 410 行 → `base/uiTypes.h`（150 行，U0：eUI_TYPE/eUI_ACTION_TYPE/cSHARE_DATA/sUI_LEVEL/iUI_OBJECT/cUI_NEAR_OBJECT/工厂与回调指针）+ `widgets/uiGroup.h`（302 行，U1：cUI_GROUP/cUI_PTR/cUI_SCENE + 叶子控件）；`GN_UI.h` 留 16 行转发头，全仓 include 点**零改动**。新代码可只 include `uiTypes.h` 而不被拖进 cFRAME/cFRAME_RC 动画栈 | 单测 1024/0、uiCheck 15/0、ABI 4431 零变化 | 同上 |
| B2 | ✅ **已做**：`git mv` 建四目录（base 2 / widgets 14 / composite 17 / editor 1），CMake glob 与 include 路径、`layers.sh` 白名单、`headers.sh`/`warnings.sh` 的 `-I` 同步 | 单测 1024/0、uiCheck 15/0、gpuCheck 172/0、smoke 14/0 | 同上 |
| B3 | ✅ **已做（2026-12-03）**：CMake 加 `gn_ui_base` / `gn_ui_widgets` / `gn_ui_composite` 三个 STATIC（flags/宏/include 与 GN_mini 同源，PIC，层间 widgets→base、composite→widgets/base），`--whole-archive` 链进 `libGN_mini.so`（PRIVATE，防 ODR 双实例）；`editor/` 按计划留在 GN_mini 源集（S4 再拆）；每层薄封装 Makefile（`src/ui/{base,widgets,composite}/Makefile`，照抄 `_Vulkan/base` 写法）。注意：新增 CMake 目标后需先 `cmake --preset default` reconfigure，`cmake --build --target 新目标` 不会自动触发 | `make ci` 全绿（单测 1024/0、uiCheck 15/0、gpuCheck 172/0、smoke 14/0）；`nm -D` 对拆分前基线零差异（4431 符号；4217 是 11-29 旧基线，见 abi/changes.md 注） | `snap-20261203-003928` |
| B4 | ✅ **已做**：`tests/lint/ui_layers.sh` 并入 `lint-strict`。**首跑就抓到一处真实反向依赖**：`widgets/GN_UI.cpp`(U1) → `composite/GN_UiPopDlgInner.h`(U2)（`cUI_SCENE::UpdatePlay` 直接驱动 U2 的 `cSIM_DIALOGEX`）。用函数指针钩子 `UiSceneUpdatePriorityDlg`（U1 声明、U2 定义）解耦后 0 反向 | 0 反向依赖 | —— |
| B5 | ✅ **已做（2026-12-03）**：`docs/README.md` 索引行转 ✅ 现行（消除「代码未动」漂移）、`GETTING_STARTED.md` UI 节补「UI 分层编译」段（三层 make 入口 + whole-archive + editor 留源集口径）；`RELEASE.md` 核对无需改动（版本/ABI 中心清单，无 UI 专属条目，ABI 零变化已登记 changes.md） | `make doc-check` 通过 | —— |

### 4.4 风险与预案

| 风险 | 说明 | 预案 |
|---|---|---|
| 单编译单元语义 | `GN_UiBase.cpp` 用 8 个 `.inc` 拼一个 TU（`static`/宏语义依赖） | `.inc` 全部留在 `widgets/`，不拆进 `base/`；只挪目录不改包含顺序 |
| 类静态状态 | `cSCROLL_LIST::zCreateTotalNum`、`zInternalImg` 等跨层不变 | 类不做跨层拆分，只拆文件 |
| U1 反向依赖 U2 | `cUI_SCENE::InitLoadToData` 要通过工厂创建全部 19 类 | 走既有函数指针 `UiObjectCreate`（`GN_UI.h:109`），U1 不 include U2；registrar 在 main/引擎启动时装配 |
| `.gui` 兼容 | 存档里带类名与 `eUI_TYPE` 数值 | 本轮**不改**枚举值与类名（与 vk 那轮口径相反，写进 B0 的验收） |
| 编辑器耦合 | `GN_UiPopDlgIO.cpp` → `Payr/GN_EdPlugin.h`（`layers.sh` 白名单项） | 单独放 `editor/`，使 U0–U2 完全无插件依赖 |

## 5. 阶段 C — 能力项（**需裁决，默认不做**）

| 编号 | 项 | 收益 | 代价 |
|---|---|---|---|
| C1 | `sUI_THEME`（颜色/边距/字号集中）+ 全局 UI 缩放系数 | 替换 `GT_DEF_FOCUS_COLOR` 等散落硬编码；解决「换分辨率控件像素尺寸不变」 | 触及 19 类控件的绘制常量，需逐类视觉验收（真机） |
| C2 | 输入采样快照 `sUI_INPUT_STATE`（每帧一次采样、命中测试读快照） | headless 可注入输入（F9/A8 的解法）、多视图输入隔离 | 13 文件 / 58 处改写；与「直读 by-design」的既有裁决不冲突（语义不变，只换读法） |
| C3 | 排版行数组动态化（解除 256×256） | 长文/长列表不再截断 | `GN_Layout.cpp` 宏内数组需重构，ASan 全量回归 |

## 6. 明确不做

1. **不做输入直读重构**（`GN::Mouse[]` → `cINPUT_MAP`）：已核实 `cINPUT_MAP` 是为游戏语义动作设计，
   指针位置/连续拖拽无法映射成离散动作，`input` lint 也刻意豁免 UI——by-design。
2. **不把保留式对象改成即时模式**：对象持久 + 每帧驱动是明确范式，改了等于换一套库。
3. **不动 `.gui` 文件格式与 `eUI_TYPE` 枚举值**：存档兼容优先。
4. **不预先实现 9 种 Photoshop 混合与其公式**：无原始公式时猜实现比如实标注更危险。

## 7. 验收门禁与里程碑

```bash
make uiCheck        # UI 组件像素级验收（当前 12 → 阶段 A 后 17）
make check          # 单测（当前 1023/0）
make lint-strict    # 分层/输出/输入面（阶段 B 后含 ui_headers.sh、ui_layers.sh）
make doc-check      # 文档索引 + 数字 + 注释覆盖
make ci             # 以上全量 + smoke + spv-check + warnings
```

| 里程碑 | 内容 | 通过标准 |
|---|---|---|
| M1 | 阶段 A 的 A1–A3 | uiCheck 12→15、单测 +1、`make ci` 全绿 |
| M2 | A4–A7（含 F6/F9 定性） | uiCheck 15→17；F6/F9 结论写回本文 |
| M3 | B0（头自含）+ B1（拆注册表） | `ui_headers.sh` 10/10；单测 1023/0 |
| M4 | B2（move-only 建层） | gpuCheck 172/0、uiCheck 全过、符号零变化 |
| M5 | B3/B4（三层 `.a` + 门禁） | `make parity` 四项全过、`nm -D` 4217 符号一致 |
| M6 | B5（文档收尾）✅ 已达成（2026-12-03） | `make doc-check` 通过，本文件转 ✅ |

**建议顺序**：A1 → A2 → A3 → A6（示例修正）→ B0 → B1 → B2 → B3 → B4 → A5/A7/A8 → B5 → 阶段 C 待裁决。

## 8. 与其他文档的关系

- [UI_FIX_PLAN](archive/plans/UI_FIX_PLAN.md)：上一轮 UI 修复（5 项观察 → 1 真缺陷），已收口，本文取代其「后续」职能。
- [VK_LAYER_SPLIT](VK_LAYER_SPLIT.md)：分层手法（目录 + 每层 `.a` + lint 门禁）的来源；本文复用其形式，但**不采用**其破坏性重命名。
- [ENGINE_BUSINESS_SPLIT_PLAN](ENGINE_BUSINESS_SPLIT_PLAN.md)：UI 头目前不在 `public_headers.txt` 里（业务层只能经 `GN.h`）；
  B0 完成后可评估是否把 `uiTypes.h`/`uiLayout.h` 开放给业务层。
- [REMAINING_GAPS](REMAINING_GAPS.md)：阶段 A 新发现的缺陷进 `DEFECT_ANALYSIS.md`，缺口进缺口账本。
