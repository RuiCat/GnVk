# UI 组件修复规划

> **状态**：📋 已完成 — 2026-11-30 收口：UI-A（DA-1130-09）已修（饱和行计数 + 4 例回归），UI-B 核实为非代码缺陷（DA-M3 纠正），其余 3 项 by-design 不修；中期行数组动态化为可选项未做。基于 2D UI 子系统（`GNu`）分析，**区分真实缺陷与架构偏好/by-design**，
> 每项带核实锚点；不制造无收益的大重构。执行顺序见 §3，缺口账本见 `REMAINING_GAPS.md`。

## 0. 范围与诚实性声明

UI 分析（见 CHANGELOG 2026-11-30「分析 2d UI 组件」）初列了 5 项「观察」。逐项核实后：
**1 项是真实缺陷**（UI-A，§1，已修），**4 项非缺陷**（§2 澄清不修，含 UI-B 核实后纠正——
`texture[]` 在 Vulkan 零引用、跳过合并本就正确）。吸取 DA-1130-08 误判教训（曾把已实现的抖动模糊报成空壳），
本规划每项都先核实代码行为再定性。

## 1. 真实缺陷（可修）

### UI-A · 排版 256 行/列栈缓冲溢出（DA-1130-09，🟠 High）✅ 短期守卫已修（2026-11-30）

- **锚点**：`src/ui/GN_Layout.cpp:849`（ASan 实测下溢点）、`:131`（原 `uint8 jnum`）、`:140,182,442,609`（栈数组）。
- **机制（ASan 实证）**：`uint8 jnum` 超 255 回绕到 0 → `jnums2[jnum-1]` 下溢到 [-1]（栈破坏）。
- **修复（已落地）**：行计数改饱和类型 `sROW_COUNTER`（++/赋值饱和于 255），杜绝回绕；≤255 行逐位不变。
  回归 `tests/unit/testLayout.cpp` 4 例（小文本回归 + 300 行/300 列/254~257 边界），`make asan` 无越界，单测 1023/0。
- **中期（可选，未做）**：行数组动态化解除 256×256 限制（宏内数组需重构）。

### UI-B · 文件浏览器图标 Vulkan 适配（DA-M3）—— 核实后非代码缺陷，不修

- **核实结论（2026-11-30）**：`sIMAGE::texture[]` 是 OpenGL 遗留字段，**Vulkan 后端零引用**
  （`rg '->texture[|.texture[' src/graphics/_Vulkan/*.cpp` → 0）。Vulkan 绘制走 `texnum`+texID 图集
  （`vkDraw2d.cpp:52`）+ `vkImageView`，图标经此路径渲染、**不依赖 texture[]**。
- 故 `GN_UiFBrowser.cpp:593` 跳过纹理合并是**正确的**（避免对废弃字段做 OpenGL 式合并致 heap corruption）。
  原「图标因 texture[] 未合并而损坏」前提**不成立**（同 DA-1130-08 抖动模糊误判的教训：先核实再定性）。
- **处置**：不改代码。仅缺 `assets/fileicon/` 资产做视觉验收（blocked，并入 Phase 2 真机/资产）。

## 2. 非缺陷（澄清，不修）

| 观察 | 核实结论 | 处置 |
|---|---|---|
| UI 直读 `GN::Mouse[]`/`GN::Key`（111 处/13 文件） | `cINPUT_MAP` 为**游戏语义动作**设计（可重绑键）；input lint **刻意豁免 UI**。UI 读原始指针做命中/拖拉/文本输入是合理的——指针位置/连续状态无法映射成离散动作。`cINPUT_MAP::SetEnabled` 已处理「UI 抢输入」 | **by-design，不重构** |
| `UpdateRun` 更新+绘制耦合 | 即时模式绘制 + 保留模式对象是明确范式（GN_UiBase.h 开篇）；非 bug | 架构选择，不改 |
| `sDRAW_AREA2` short 坐标（±32767）+ `*((unsigned short*)&x)` type-punning | 典型 UI 视口内无溢出；定点 docking 数学功能正确。仅超大虚拟画布理论边界 | 低优先级，登记观察不修 |

## 3. 执行顺序

1. **UI-A 短期守卫** ✅ 已修（2026-11-30）：饱和行计数防栈破坏，ASan 单测 4 例。
2. **UI-B** 核实后非代码缺陷（texture[] Vulkan 零引用，跳过正确），不改代码；视觉验收留真机/资产。
3. **UI-A 中期动态化**（可选）：解除 256 限制，按需。

## 4. 验收门禁

```bash
make ci                 # 单测 + smoke + doc-check + spv-check + lint-strict + warnings
make asan               # UI-A 溢出回归（ASan/UBSan）
```

涉及图标的视觉验收（UI-B）需真机 GPU + fileicon 资产，并入 Phase 2（见 INTEGRATION_PLAN）。

## 5. 维护规则

1. 完成一项：先改 `REMAINING_GAPS.md` 对应条目标 ✅，再在本文标 ✅ 与日期；
2. 新缺陷进 `DEFECT_ANALYSIS.md`（带锚点），新缺口进 `REMAINING_GAPS.md`；
3. `make doc-check` 校验本文状态行与索引一致。