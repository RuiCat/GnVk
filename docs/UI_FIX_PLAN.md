# UI 组件修复规划

> **状态**：🚧 规划 — 2026-11-30。基于 2D UI 子系统（`GNu`）分析。**区分真实缺陷与架构偏好/by-design**，
> 每项带核实锚点；不制造无收益的大重构。执行顺序见 §3，缺口账本见 `REMAINING_GAPS.md`。

## 0. 范围与诚实性声明

UI 分析（见 CHANGELOG 2026-11-30「分析 2d UI 组件」）初列了 5 项「观察」。逐项核实后：
**2 项是真实缺陷**（§1），**3 项是架构选择/by-design/理论边界，不算缺陷**（§2，澄清不修）。
吸取 DA-1130-08 误判教训（曾把已实现的抖动模糊报成空壳），本规划每项都先核实代码行为再定性。

## 1. 真实缺陷（可修）

### UI-A · 排版 256 行/列栈缓冲溢出（DA-1130-09，🟠 High）

- **锚点**：`src/ui/GN_Layout.cpp:140,182`（`uint8 jnums1[256]` / `GT_sSEGMENT_S jnums2[256]` 栈数组，宏内）、
  `:145,151,156,391,399,451`（`jnums1[++jnum]` / `jnums2[jnum++]` **无 `jnum<256` 守卫**）、`:131`（`uint8 jnum`）。
- **机制**：`ComputeArrangeRangeData` 排版时，文本超过 256 行（或单行 256 字）→ `++jnum` 越界写栈数组
  （栈破坏），且 `uint8 jnum` 在 256 处回绕到 0。与 DA-1130-05 2D 批表上限同构（固定容量 + 无守卫）。
- **修复**：
  - 短期（小）：写入前 `jnum<256` 守卫，超限钳制 + 一次性告警（防栈破坏，行为可预期）。
  - 中期（中，可选）：行数组改动态容器，解除 256×256 限制（宏内数组需重构）。
- **验收**：ASan 单测——>256 行 / 单行 >256 字排版不溢出；现有 ≤256 排版逐单元无回归。
- **量级**：短期小（容器可验）；中期中。

### UI-B · 文件浏览器图标 Vulkan 适配（DA-M3，🟡 Medium，部分阻塞）

- **锚点**：`src/ui/GN_UiFBrowser.cpp:593`（「Vulkan: 跳过 OpenGL 纹理合并(texture 数组未使用, 避免 heap corruption)」
  `(void)_img;`）、`:1465`（`ad->icon.texture[_icon_ids[_i]]` 交换仍引用 texture[]）。
- **机制**：默认图标图加载成功但**纹理合并被跳过** → `sIMAGE::texture[]` 未填充，而绘制路径仍按 texture[]
  取子图 → 文件图标渲染缺失/错乱。跳过是为绕开原合并代码在 Vulkan 下的 heap corruption。
- **修复**：查清原合并 heap corruption 根因，改用 Vulkan 纹理环集（`GN_Vk` 纹理集缓存）正确填充 texture[]，
  恢复图标合并；不再 `(void)_img` 丢弃。
- **阻塞**：视觉验收需 `assets/fileicon/` 资产 + 真机 GPU（仓库 `.gitignore` 掉资产）；
  **代码路径可容器内修 + 单测**（纹理 ID 填充正确性），视觉留 Phase 2。
- **量级**：中。

## 2. 非缺陷（澄清，不修）

| 观察 | 核实结论 | 处置 |
|---|---|---|
| UI 直读 `GN::Mouse[]`/`GN::Key`（111 处/13 文件） | `cINPUT_MAP` 为**游戏语义动作**设计（可重绑键）；input lint **刻意豁免 UI**。UI 读原始指针做命中/拖拉/文本输入是合理的——指针位置/连续状态无法映射成离散动作。`cINPUT_MAP::SetEnabled` 已处理「UI 抢输入」 | **by-design，不重构** |
| `UpdateRun` 更新+绘制耦合 | 即时模式绘制 + 保留模式对象是明确范式（GN_UiBase.h 开篇）；非 bug | 架构选择，不改 |
| `sDRAW_AREA2` short 坐标（±32767）+ `*((unsigned short*)&x)` type-punning | 典型 UI 视口内无溢出；定点 docking 数学功能正确。仅超大虚拟画布理论边界 | 低优先级，登记观察不修 |

## 3. 执行顺序

1. **UI-A 短期守卫**（容器可验，先做）：防栈破坏，ASan 单测。
2. **UI-B 代码路径**（容器可修）：纹理合并 Vulkan 化 + 单测；视觉验收留真机/资产。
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