# GN_mini 引擎 — 缺陷台账（2026-11-21 复核后重写）

> **状态**：✅ 现行 — 缺陷台账：每条带「文件:行」锚点与可复算命令；只有带锚点的条目才进表。

> 本文件在 B5e 复核（`docs/DEFECT_AUDIT_2026-11-21.md`）之后重写。原版有两个结构性问题：
> ① 进度表「剩余」列相加 22 条，但「剩余已知问题」表只枚举 5 条；② 另外 17 条只有计数、没有条目文本，
> 无法逐条复核。因此本台账不再保留「剩余 22 条」这一不可核口径：**只有带锚点的条目才进本表**。
>
> 台账口径：每条 = 判定 + 「文件:行」锚点 + 一条可复算命令。判定取值：已修复 / 仍成立 / 阻塞 / 已退役。

## 1. 现状（原版枚举的 5 条）

| ID | 问题 | 原严重度 | 判定（2026-11-21） | 锚点 | 复算入口 |
|---|---|:--:|---|---|---|
| DA-M1 | `memcpy(this)` / 逐字节覆写（`cFRAME_RC` 拷贝） | 🟡 | **已修复（B5g，2026-11-21）**：改为逐字段复制，`zSound` 不再共享（原字节拷贝会让两个对象共用一个 OpenAL 发声源 → 双重释放）；自赋值早退 | `src/core/GN_FrameCopy.cpp:9`（`zCopyFields`）、`src/core/GN_Frame.cpp:101`（`operator=`）、`src/core/GN_Frame.cpp:113`（`CopyData`）、`src/core/GN_Frame.h:154` | `make unit` → `frameCopy*` 4 例（438/0），见 §4 |
| DA-M2 | 全局可变状态 57+ 个（需 Context 封装） | 🟡 | **仍成立（planned，设计批次）**：代理计数 61 个文件级 `GT_`/`z` 定义；`extern` 123 条。本批不实现 Context 封装 | 原文无锚点；复算：`rg -n '^[A-Za-z_][A-Za-z0-9_:<>]*[ \*]+(GT_|z)[A-Za-z0-9_]+(\[[^]]*\])?\s*(=|;)' src -g '*.cpp' \| wc -l` → 61 | 同上命令；入口 `docs/BACKLOG.md` DA-M2 行 |
| DA-M3 | UI 组件 Vulkan 适配（`cFILE_BROWSER`/`cUI_SCENE`） | 🟢 | **核实纠正（2026-11-30）：非代码缺陷**。`sIMAGE::texture[]` 是 OpenGL 遗留字段，Vulkan 后端**零引用**（绘制走 `texnum`+texID 图集 + `vkImageView`），故 `GN_UiFBrowser.cpp:593` 跳过纹理合并是**正确的**（避免对废弃字段做合并致 heap corruption），图标经图集路径渲染、不依赖 texture[]。原「图标因 texture[] 未合并而损坏」前提不成立。仅缺 `assets/fileicon/` 资产做视觉验收（blocked，非修代码） | `src/ui/GN_UiFBrowser.cpp:593`（跳过，正确）、`src/graphics/_Vulkan/vkImageTypes.inc:14`（texture 遗留字段）、`vkDraw2d.cpp:52`（texnum 图集绘制） | `rg -n '->texture\[\|\.texture\[' src/graphics/_Vulkan/*.cpp` → 0（Vulkan 不用 texture[]）；`ls assets/fileicon` → 不存在 |
| DA-L1 | 编译警告 150+ | 🟢 | **仍成立；已定量（B5g，2026-11-21）**：全量重建 **24600** 条 `warning:`（139 个 `.cpp`，`-Wall -Wextra`） | `build/full_build_warn_20261121.log`（4.9 MB，本次全量 `make -B`） | `grep -c 'warning:' build/full_build_warn_20261121.log` → 24600；分布见 `docs/DEFECT_AUDIT_2026-11-21.md` §1 |
| DA-L2 | 32 处 `strcpy` TODO | 🟢 | **已修复（B5f，2026-11-21）**：`TODO: verify buffer size` 36→0；但当时未纳入台账的 71 处裸 `strcpy`/`strcat` 已在 B5g/B5h/B5i 逐处登记并加固：现存裸调用 65、加固 22 行（含 6 处改形）、契约残留 3（仅旧 ABI）、非代码 2 | `docs/BUFFER_SIZE_AUDIT.md`、`docs/STRCPY_AUDIT_2026-11-21.md` | `rg -n 'TODO: verify buffer size' src \| wc -l` → 0；`rg -n '\bstrcpy\s*\(|\bstrcat\s*\(' src \| wc -l` → 69 |

## 2. 已退役的计数（原版 17 条：5 critical / 5 high / 1 medium / 6 low）

原文只给计数、无任何条目文本（无文件、无行号、无复现），按「不可复核」退役：

| 级别 | 原声称剩余 | 有条目文本 | 处置 |
|:--:|:--:|:--:|---|
| 🔴 Critical | 5 | 0 | **已退役**：不经任何当前代码复核，不得再作为「剩余缺陷」引用 |
| 🟠 High | 5 | 0 | **已退役**：同上 |
| 🟡 Medium | 4 | 3（DA-M1/M2/M3） | 1 条无文本 → **已退役** |
| 🟢 Low | 8 | 2（DA-L1/L2） | 6 条无文本 → **已退役** |
| 合计 | 22 | 5 | 17 条退役；重建条目须按当前代码重新取证 |

## 3. 历史修复记录（2026-07，原文保留；均为当时口径，未经本次复核）

> 这些是「声称已修复」的历史记录，本次未逐条验证。其中 VkCheck 一条的量化措辞偏强：
> 当前树 `VkCheck` 使用 32 处、`vkCreate*/vkAllocate*` 调用点 213 处，同行带 `VkCheck` 的仅 7 处 —— 「覆盖全部关键路径」不可据此复现。

| 类别 | 原记录 |
|---|---|
| 🔴 严格别名 | `GN_ValuePackToHalf` / `GN_ValueFloatToHalf` / `GN_ValueUnPackHalf`、`GN_UiBase.cpp` 颜色位双关 |
| 🔴 `memcpy(this)` | `GN_Frame.cpp` 宏、`GN_Array.h` 的 `GT_RE_CONSTRUCTOR`（后者已改为 placement new；前者由 B5g 改为逐字段复制） |
| 🔴 strcpy/strcat | 98 处 → `strncpy` + 显式 NUL（12 个文件；口径见 B5f/B5g 台账） |
| 🔴 Vulkan 错误检查 | +25 处 `VkCheck`（见上方措辞保留） |
| 🟠 Vulkan 资源泄漏 | 默认 1×1 白纹理销毁、`GN_VkShutdown` 清理 |
| 🟠 光照系统 | 延迟光照 Cook-Torrance BRDF、方向光/聚光灯 `enableShadow`、`Clear()` 恢复 `shadowMapSize`、PBR IBL F0→Fresnel-Schlick |
| 🟠 视频播放 | FFmpeg 8.x matroska（`AVFMT_FLAG_IGNIDX`）、EOF 循环、`GN_SetWindowPos` |
| 🟡 RADV GPUVM fault | 渲染 pass 内 `vkQueueSubmit` → 帧首暂存上传（代码现状见 `vkFrame2d.cpp:115-128`） |
| 🟡 Makefile | 合并重复 `.o` 规则、自动依赖生成（`DEPFLAGS`） |

## 4. 复算入口

```bash
cd /home/ruicat/下载/GnVk/GnVk
# 台账本身：逐条复核报告（DA-M1..DA-L2 的锚点与差集）
sed -n '1,60p' docs/DEFECT_AUDIT_2026-11-21.md
# 全量警告定量（约 3–6 分钟；本文件引用的 24600 来自该命令）
make -B -j$(nproc) > build/full_build_warn_20261121.log 2>&1; grep -c 'warning:' build/full_build_warn_20261121.log
# DA-M1 回归
make unit    # 438 cases / 0 failed，含 frameCopy* 4 例
# DA-M2 代理计数
rg -n '^[A-Za-z_][A-Za-z0-9_:<>]*[ \*]+(GT_|z)[A-Za-z0-9_]+(\[[^]]*\])?\s*(=|;)' src -g '*.cpp' | wc -l   # 61
```

## 5. 2026-11-26 扩展警告审查批（DA-1126-*）

方法：GCC 13 扩展警告（`-Wall -Wextra -Wshadow -Wduplicated-cond -Wduplicated-branches -Wlogical-op
-Wuse-after-free=2 -Woverloaded-virtual`）全量语法检查（19385 条，多为头文件风格噪声）
+ `-fanalyzer` 对 13 个高风险模块的跨过程分析（**0 报告**）+ 近两周新增模块人工审查。
修复明细与回归测试见 `docs/CHANGELOG.md` 2026-11-26 条目；本节只留锚点与复算入口。

### 5.1 已修复（13）

| ID | 锚点 | 复算 |
|---|---|---|
| DA-1126-01 提取闭合符分支恒不进入 | `src/core/GN_String.cpp:356` | `make unit` → `stringExtractToData*` 2 例 |
| DA-1126-02 HDR 保存格式判定恒真 | `src/core/GN_FormatImgFile.cpp:839` | `make unit` → `hdrSave*` 2 例 |
| DA-1126-03 软键盘哨兵 short 溢出变正 | `src/input/GN_Input.cpp:956,958` | `grep -n 'softKeyboard[XY] = ' src/input/GN_Input.cpp` → -32768 |
| DA-1126-04 声音宏实参自初始化 UB | `src/core/GN_FrameRc.cpp:512` | 扩展警告 `-Wsequence-point` → 0 |
| DA-1126-05 函数地址当条件恒真 | `src/ui/GN_UI.cpp:735,740` | `grep -n 'RenderTargetSupport()' src/ui/GN_UI.cpp` → 2 处调用 |
| DA-1126-06 基类析构非虚 | `src/core/GN_Frame.h:140,315`、`src/core/GN_Linear.h:41` | `grep -n 'virtual ~' src/core/GN_Frame.h src/core/GN_Linear.h` |
| DA-1126-07 胶囊距离采样高估（斜交漏算） | `src/graphics/GN_CapsuleSweep.cpp`（capsuleMinDistance） | `make unit` → `capsuleMinDistance*` 2 例 |
| DA-1126-08 近接触等距探针探穿薄墙 | `src/graphics/GN_CapsuleSweep.cpp`（近接触分支） | `make unit` → `sweepSlideAlongFloorIntoThinWall` |
| DA-1126-09 边框缝隙优先级 >>3 | `src/ui/GN_UiPopDlgSetup.cpp:707` | `grep -n 'zBorderW =' src/ui/GN_UiPopDlgSetup.cpp` |
| DA-1126-10 鼠标滚动步进减半 | `src/ui/GN_UiTextIn.cpp:694,696` | `grep -n 'zOffsetN2) + 1' src/ui/GN_UiTextIn.cpp` → 2 处 |
| DA-1126-11 焊接量化键 int32 回绕 | `src/graphics/GN_MeshTools.cpp`（weldNormalsByPosition 校验） | `make unit` → `meshWeldRejectsUnquantizablePosition` |
| DA-1126-12 布料网格 int 乘法溢出 | `src/graphics/GN_3Dcloth.cpp`（create） | `make unit` → `clothCreateRejectsOversizedGrid` |
| DA-1126-13 GBK 尾字节下限检查恒假 | `src/ui/GN_UiTextIn.cpp:270` | `grep -n "text_code\[1\] < " src/ui/GN_UiTextIn.cpp` → `< 0xa0`（无 (char) 转换） |

### 5.2 已核安全 / 刻意保留（有警告但不是缺陷）

- `src/graphics/GN_2Dscene.cpp:147-149`、`src/core/GN_FormatAudio.cpp:250,254`（`delete this`）、
  `src/core/GN_Parallel.h:122,136,139`：`-Wdelete-non-virtual-dtor` 警告，但均为**按精确类型删除**，
  且无更深层派生类；今后若新增派生类需补虚析构。
- `src/ui/GN_UiTextIn.cpp:600,630` `w << (3 - bit)`：意图存疑（也可能是 `(w<<3)-bit`），
  已加显式括号**保持现行为**，待真机文本框验证后再定口径。
- `src/ui/GN_UiBase.cpp:1030` `(rng.h - ih2) >> 1`：语义是"箭头区域居中"，现行为正确，仅加显式括号。
- 7 处 `memset`/`memcpy` 非平凡类型（`GN_ShadowCascade.cpp:131`、`GN_UI.cpp:767`、
  `GN_UiPopDlgIO.cpp:250,262`、`GN_UiBase.cpp:2498,2500,2515`）：已核全 POD 布局 / 无虚表，
  `(void*)` 转换明示意图。

### 5.3 批量风格警告（本批不动，DA-L1 口径更新）

扩展警告扫描 19385 条（2026-11-26，语法检查口径）：`-Wreorder` 7860、`-Wignored-qualifiers` 5316、
`-Wmissing-field-initializers` 2734、`-Wdeprecated` 1440（access declarations）、`-Wunknown-pragmas` 641
（`#pragma comment`）、`-Wshadow` 496、`-Wclass-conversion` 320、`-Wwrite-strings` 180、
`-Wsign-compare` 167、`-Wswitch` 61（多有 default 兜底）。
复算：`find src -name '*.cpp' | xargs -P2 -I{} g++ <扩展flags> -fsyntax-only {}`（flags 见 CHANGELOG 本轮条目）。

### 5.4 审查批新发现（2026-11-26 分析报告；P0 已全部修复，2026-11-26）

| ID | 锚点 | 判定 |
|---|---|---|
| DA-1126-14 全角转 ASCII 死代码 | `src/core/GN_String.cpp:906`（GN_StrSymbolToSingleChar） | **已修复**：改 `uint8` 比较 + 尾字节缺失安全终止；`stringSymbolToSingleChar*` 2 例 |
| DA-1126-15 回调签名双重转型 | `src/ui/GN_UiBase.cpp`（SetZoningDrawCall / InitStyleToData / 分派点）、`src/ui/GN_UiBase.h`（zDrawCallHasUsArg） | **已修复**：分派改看注册签名标志 `zDrawCallHasUsArg`；`InitStyleToData` 清 `zUsArg`；`SetZoningDrawCall(fn9, 0)` 也按 9 参分派；`scrollListDrawCallSignatureFlag` 1 例。存储 cast 保留（往返转型），登记不修 |
| DA-1126-16 角色头注释过期 | `src/graphics/GN_Character.h:14`、`src/graphics/GN_Entity.h:342` | **已修复**：改为现行口径（可经 SetPhysicsWorld 单向推动态刚体） |
| DA-1126-17 缺口账本 D4 过期 | `docs/REMAINING_GAPS.md` D4 行 | **已修正**（2026-11-26）：deploy key 可用，容器内直接 push |
| DA-1126-18 SetZoningDrawCall 空指针 | `src/ui/GN_UiBase.cpp`（SetZoningDrawCall 尾行） | **已修复**（P0.2 测试暴露）：注册先于帧初始化时 `zFFrames->zMax_num` 解引用空指针；加空守卫。复现：构造后直接 SetZoningDrawCall |
| DA-1126-19 cornell 光追自检规则陈旧 | `Makefile` cornellRtProbe/GpuRtProbe/HwRtProbe | **已修复**（B8 parity 暴露）：三个目标含 cornellCpuRt.cpp（`#include <GN.h>` 且调用 GN3d:: 引擎函数），旧规则缺 `$(DEFINES) $(INCLUDES)` 与 `-lGN_mini`，编不过（不在 ci 内故长期未暴露）；补头路径/宏/链接与 $(TARGET) 依赖，CMake 侧同步 |

复算：`make unit` → `stringSymbolToSingleChar*` 2 例 + `scrollListDrawCallSignatureFlag` 1 例（943/0）。

### 5.5 B9-1 去 -fpermissive 暴露的潜在缺陷（2026-11-28，已修复）

| ID | 锚点 | 判定 |
|---|---|---|
| DA-1128-01 `GT_ReSetRenderView2D(this, true)` 指针截断 | `src/graphics/GN_2D.cpp:54` | **已修复**：该函数是空操作兼容桩（`GN_Main.h`，参数全 `(void)`），旧写法经 -fpermissive 把 `this` 指针截断成 short、true 转 short；改无参调用，行为不变。复算：`grep -n 'GT_ReSetRenderView2D' src/graphics/GN_2D.cpp` |
| DA-1128-02 `DataFill` 第 7 参值当指针 | `src/ui/GN_UiFBrowser.cpp:1469` | **已修复**：`unsigned short*` 形参收到 `_icon_ids[_i]` 值（-fpermissive 整数转指针）；改传 `&_icon_ids[_i]`。Vulkan 后端 `(void)texid` 忽略该参，行为不变；若将来后端启用 texid 语义，此修复是正确前提。复算：`make ci` |

| DA-1128-03 WAV data 块大小未校验 | `src/core/GN_FormatAudio.cpp`（LoadWavFileData） | **已修复（B9-5 fuzz 发现）**：data 块大小直接取自文件头，巨值经 int 转换变负 → memcpy negative-size 崩溃。加固：头读满 44 字节 + RIFF/WAVE 校验 + data 大小 clamp 到 GetSize-44。复现：`tests/fuzz/corpus/wav_neg_size.bin`；复算：`make fuzz`（60s 96 万次无崩溃） |

### 5.6 全场景图像抓取测试批（2026-11-30，DA-1130-*）

方法：lavapipe 离屏（无 `/dev/dri`），17 个视频场景按 Makefile 视频目标全帧数（共 5745 帧，1280×720）
+ 4 项附加（headlessCheck / cornellBox / cornellPt / shadowProbe），signalstats 验收（帧数 / 分辨率 /
非黑 / 有内容 / 帧间变化），每场景留 5 关键帧。**21 项 20 PASS / 1 FAIL**；FAIL 的 clothDemo
经 LD_PRELOAD 探针（`vkMapMemory`/`vkCmdDrawIndexed`/`vkCmdPushConstants` 拦截）定位到引擎缺陷。
抓取产物与诊断见 `.local/capture/`（README + summary.tsv + montage.png + 逐帧统计）。

#### DA-1130-01 canonical PBR 每帧索引 arena 溢出静默丢 draw（主缺陷）

- **判定：已修复（2026-11-30，B10，`b3e6e1d`）**　**严重度：🟠 High**（静默丢几何，无日志无告警）
- **修复**：arena 容量改可变（`s_vertexCapacity`/`s_indexCapacity`），溢出时 `growArena` 建 ≥need
  且 ≥2× 旧容量的新缓冲、memcpy 已上传区段（偏移连续，已录制命令仍引用旧缓冲）、旧缓冲入
  `s_retiredArena` 退休表（`GN_VkLayerPbrFrameReset` 帧首 fence 等待后释放，防 UAF）；扩容失败
  才丢 draw 并一次性 `fprintf` 告警。clothDemo rc 4→0（红 6279/绿 3300/橙 31631 px，动画恢复）；
  新增 gpuCheck `path.engineCanonical.arenaOverflow`（460 离屏立方体 16596 索引/11064 顶点超旧
  上限，末位中心红立方体中心像素 (1.133,0.061,0.063) 仍画出）。
- **锚点（修复后）**：
  - `src/graphics/_Vulkan/vkLayerPbr.cpp:55-56` — 可变容量 `s_vertexCapacity`/`s_indexCapacity`（初始 4096 顶点 / 16384 索引）
  - `src/graphics/_Vulkan/vkLayerPbr.cpp:418` — `growArena`（扩容 + 拷贝已上传区段 + 旧缓冲退休）
  - `src/graphics/_Vulkan/vkLayerPbr.cpp:514` — 溢出分支：先 `growArena`，失败才告警丢 draw
  - `src/graphics/_Vulkan/vkLayerPbr.cpp:619` — `FrameReset` 帧首 fence 后释放退休缓冲
  - `src/graphics/GN_3Dmodel.cpp:195` — `sMESH::DrawPBRLevel` → `GN_VkLayerDrawPBRPass`（D5 后恒 canonical，所有 PBR 绘制必经）
- **机制（修复前）**：旧 arena 固定 16384 索引/帧。clothDemo 每帧需 **17808** = 球 9408（28×56×6）
  + 横杆 4800（20×40×6）+ 两立方体 72 + 三块布 3528（1176×3）。绘制顺序 floor→sphere→bar→ramp→
  红→绿→橙；红布后已用 15456，绿布 +1176=16632 > 16384 → `drawPbrCore` 溢出分支静默 `return false`，
  绿/橙布整帧不画。红布顶边固定很快静止，会动的绿/橙布又被丢 → 300 帧逐字节相同 → 可见性验收 rc=4。
  顶点 arena（3237/4096）不是本场景约束项，索引先撞。探针（LD_PRELOAD 拦 `vkCmdDrawIndexed`）确认
  绿/橙布 `DRAW_IDX` 根本没被录制；降球/杆段数到 12/10 让 arena 装下后三块布全画出、动画恢复（对照实证）。
- **复算（修复后，lavapipe ICD 外部提供）**：
  ```bash
  ./build-cmake/clothDemo --out /tmp/cd --frames 60 --size 640 360; echo $?   # → 0
  md5sum /tmp/cd/frame_00000.png /tmp/cd/frame_00059.png                    # → 两帧不同（动画恢复）
  GN_HEADLESS=1 ./build-cmake/gpuCheck                                       # → pass=164，含 arenaOverflow
  ```
- **影响面（修复前）**：任何经 `sMESH::DrawPBRLevel` 且单帧超 arena 的场景都会静默丢几何；
  gpuCheck 测试场景小未暴露，clothDemo 是第一个撞上的真实场景（imoScene/mmdViewer 静态房间网格同走
  此路径，蒙皮走独立缓冲不受影响）。修复后动态增长，不再静默丢。

#### DA-1130-02 clothDemo 颜色分类阈值对 canonical IBL 偏严（次要，demo 侧）

- **判定：已修复（2026-11-30，`b6fddb5`）**　**锚点**：`tests/clothDemo/main.cpp:493`（`countClothPixelsByMask`）、`:560`（调用）
- **修复**：可见性统计改按**几何 mask** 计数（投影每块布三角形到屏幕光栅化成覆盖掩码，数掩码内
  非背景像素），不再依赖颜色阈值。canonical IBL 把纯色冲淡（红布渲染约 (202,113,123)，r/g 低至 1.3），
  旧 `classifyClothPixel` 红判据 `r>g×1.7` 既漏红布又误计 reddish 球 (160,80,64)。修复后红布
  1570 px（≥1500）/绿 2450/橙 7860（640×360），clothDemo rc 4→0；颜色判据函数已弃用移除。
- **复算**：`./build-cmake/clothDemo --frames 300 --size 1280 720` → rc=0，三块布可见像素均 ≥1500。

#### DA-1130-03 CORNELL_HEADLESS=1 触发口径与 README 不一致

- **判定：已修复（2026-11-30，`b6fddb5`）**　**锚点**：`tests/cornellBox/main.cpp:761`（`cornellHeadlessAlias` constructor）
- **修复**：cornellBox 加 `__attribute__((constructor))` 在 main 之前把 `CORNELL_HEADLESS=1` 转成
  `GN_HEADLESS_FRAMES=34`（若后者未设），使平台层 `GT_AppArgsSet`（`src/platform/_Main/GN_Main.cpp:243`）
  跳过 glfwInit——CORNELL_HEADLESS=1 单独可用（与 README 一致），cornell 专属逻辑留在本 demo 不污染平台层。
- **机制（修复前）**：无显示容器里 `CORNELL_HEADLESS=1` 单独使用 → 平台层 glfwInit 只认
  `GN_HEADLESS_FRAMES`，先失败 `exit(1)`，到不了 cornellBox 的 headless 分支。
- **复算（修复后）**：`CORNELL_HEADLESS=1 ./build-cmake/cornellBox` → rc=0，写 headless-engine.png（44 KB）。

#### DA-1130-04 人为翻转布料绕序后球体消失（未定论异常，非真实代码路径）

- **判定：阻塞（疑似 lavapipe 软件驱动怪癖，待真机 GPU 复核；不计为引擎缺陷结论）**
- 现象：翻转布料索引绕序后，球体无论绘制顺序如何都消失（确定性复现）；探针核验上传数据/偏移全正确。
- 复现：`.local/tmp/clothSmallFlip.cpp`（clothDemo 副本 + `main.cpp:214` memcpy 后插翻转循环）。
  真机 GPU 上若仍复现再升级为引擎缺陷条目。

#### DA-1130-05 2D 批表 255 上限静默丢几何 + flush 不按批绑管线（2D 实现分析发现）

- **判定：已修复（2026-11-30）**　**严重度：🟠 High**
- **锚点（修复后）**：`src/graphics/_Vulkan/vkContext.inc`（顶层 `batchEnd/batchDS/batchPipe` 动态 vector）、
  `vkFrame2d.cpp`（`BatchSwitch`/`FlushVertexBatch` 按批重绑管线）、`vkDraw2d.cpp`（`ImageDraw` 跟踪 `lastPipeline`、`ImageDrawRot` 统一走批表）。
- **机制（修复前）**：批表固定 `batchEnd[256]/batchDS[256]`，`BatchSwitch` 仅在 `batchCount<255` 记边界，
  超 255 次纹理切换后边界丢失；且 `FlushVertexBatch`/`EndFrame`/各 3D pass 的 flush 循环**只绑描述符不绑管线**，
  整帧所有批用最后绑定的管线 ⇒ 混合模式逐批失效。`vk3dPasses.cpp` 一处 flush 甚至只 `vkCmdDraw` 不绑描述符/顶点缓冲。
- **修复**：批表改 `std::vector`（无上限）；每批记录 {末顶点, 描述符集, 管线}，flush 按批重绑管线；
  五处重复 flush 循环（`vkFrame2d` EndFrame、`vk3dForward` Begin3DPass、`vk3dPasses` ×4）统一收口到 `FlushVertexBatch`；
  `ImageDrawRot` 去掉自行立即 flush，统一走 `BatchSwitch`。
- **复算**：`GN_HEADLESS=1 ./build-cmake/gpuCheck` → `2d.batchMany.normal/bright`（300 格偶 NORMAL 奇 BRIGHT，
  旧实现第 255 批后并入末批按末批管线绘 → 偶数格蓝色偏亮 FAIL；新实现逐批正确 PASS）。

#### DA-1130-06 2D 顶点缓冲扩容 UAF + 无错误处理（2D 实现分析发现）

- **判定：已修复（2026-11-30）**　**严重度：🟠 High**
- **锚点（修复后）**：`src/graphics/_Vulkan/vkFrame2d.cpp`（`GrowVBufIfNeeded` 改 bool + 退休表、`releaseRetired2DBuffers`）、
  `vkContext.inc`（`aRetired2DBuffers`/`retireTick2D`）、`vkDevice.cpp`（shutdown 释放退休缓冲 + CPU 批缓冲）。
- **机制（修复前）**：`GrowVBufIfNeeded` 扩容时立即 `vkDestroyBuffer/vkFreeMemory` 旧 GPU 缓冲，
  但中途 `FlushVertexBatch`/`Begin3DPass` 已上传并录制的 draw 仍引用它 ⇒ 提交后 UAF（同 DA-1130-01 3D arena）；
  `CreateBuf` 失败不做处理（void 返回，调用方不检查）；`vmax=0` 时 `while` 死循环。
- **修复**：旧缓冲入 `aRetired2DBuffers` 退休表，`BeginFrame` fence 等待后释放（同 3D `releaseRetired3DBuffers`）；
  先建新缓冲成功才换、失败返回 false 由调用方跳过绘制（不再越界写）；`vmax=0` 兜底 65536；shutdown 清退休表 + `delete[] vbuf`。
- **复算**：`gpuCheck` → `2d.vbufGrow`（12000 笔 ×6=72000 顶点触发扩容，末笔中心红块仍在、无崩溃）。

#### DA-1130-07 eBLEND_MODE 混合模式补全（部分修复）

- **判定：部分修复（2026-11-30）**　**锚点**：`src/graphics/GN_2Dtype.h`（`eBLEND_MODE` 15 种）、
  `src/graphics/_Vulkan/vkDraw2d.cpp`（`ImageDraw` switch）、`vkInit.cpp`（管线）、`vkFrame2d.cpp`（`BatchSwitchPipeline`）。
- **已修**：补 `eBLEND_DST_ALPHA_MASK`(14, src×dstA，UI 毛玻璃蒙版在用) 与 `eBLEND_BLACK_MASK`(5, dst×(1-srcA)) 两条管线。
  配套修两处混合正确性 bug：① 批边界只在纹理切换记录、**混合模式切换不产生边界** → 同纹理不同混合并入末批用错管线，
  新增 `BatchSwitchPipeline` 让管线切换也产生批边界；② `lastBlendMode` 跨帧不重置而帧首绑 NORMAL → stale 跳过绑管线，
  帧首同步重置 `lastBlendMode=1`。
- **仍成立**：其余 9 种（3 柔光/4 黑蒙发光/6 黑影/7 幻象/8 叠加深/9 反差乘/10 反差半/12 强光/13 调和发光）fallback NORMAL。
  原始 GL 公式不在 git 历史（仓库史自 Vulkan 迁移起），Photoshop 类需原始公式或着色器数学，**不凭空猜公式**，待规格补全。
- **复算**：`gpuCheck` → `2d.blend.blackMask`/`2d.blend.dstAlphaMask`；`2d.multiply.background` 期望由 0 改 dst
  （旧期望编码了「bg/fg 同批被乘成 0」的 bug，修复后 bg 独立 NORMAL 批保留底色）。

#### DA-1130-08 Draw2DAlphaDirection 空壳修复 + 抖动模糊报告纠正

- **判定：已修复（2026-11-30）＋ 原报告纠正**　**锚点**：`src/graphics/_Vulkan/vkDraw2d.cpp`
  （`Draw2DAlphaDirectionSet/Get`、`ImageDraw` 渐变分支）、`src/graphics/GN_2D.cpp:624`（公共抖动模糊）。
- **纠正**：原报告称「ImageDrawDitherBlur 空壳」**有误**——公共 API `GNg::ImageDrawDitherBlur`（GN_2D.cpp:624）
  早已实现旋转抖动叠加（中心 + count 个环形抖动副本，alpha/3），且被 UI 使用（`GN_UiPopDlg.cpp:48` 毛玻璃背景）。
  `vkDraw2d.cpp` 里那个 `ImageDrawDitherBlur(int blur)` 是**无调用者的死 stub**（与公共 API 不同签名）；`TextDraw` 亦无调用者
  （文本实际走 `cTEXT_ART`/`GN_RunTextOut`）。二者保留不动（ABI），仅登记为死代码。
- **真实缺口已修**：`Draw2DAlphaDirectionSet/Get` 被 `GN_RunRec.cpp:878`/`uiPalette.inc:391` 使用但 Vulkan 忽略 →
  纯色绘制的方向性 alpha 渐变（颜色选择器透明条、运行指示器淡入）画成纯色。修复：状态存入 `s2DRes.alphaDirection`，
  `ImageDraw` 对 img=null + 方向标记用 `ImageDraw4P` 逐顶点 alpha 渐变（方向指透明起始边）。
- **复算**：`gpuCheck` → `2d.alphaGradient.left/right`（左 alpha≈0、右≈1，颜色恒定）、`2d.ditherBlur`（公共抖动模糊渲染守卫）。

#### DA-1130-09 UI 排版 256 行/列栈缓冲溢出（UI 分析发现，已修复）

- **判定：已修复（2026-11-30）**　**严重度：🟠 High**　**锚点**：`src/ui/GN_Layout.cpp:849`（ASan 实测下溢点）、
  `:131`（原 `uint8 jnum`）、`:140,182,442,609`（`jnums1[256]`/`jnums2[256]` 栈数组）。
- **机制（ASan 实证）**：`uint8 jnum` 超 255 **回绕到 0**，随后 `jnums2[jnum-1]` 下溢到 `[-1]`
  （栈破坏，READ size 2，GN_Layout.cpp:849）。>256 行文本触发。注意：uint8 索引本身恒在 [0,255]，
  越界来自回绕后的 `[jnum-1]`，而非索引超 256。
- **修复**：行计数改饱和类型 `sROW_COUNTER`（读/比较/算术按 uint8 语义，`++`/赋值饱和于 255），
  统一拦截所有递增/赋值点杜绝回绕；≤255 行行为逐位不变，>256 行并入末行（逻辑限制，无内存错误）。
- **复算**：`make asan` 跑 `unit_tests` → `layoutSmallTextRegression`/`layoutOver256RowsNoOverflow`/
  `layoutOver256ColsNoOverflow`/`layoutRowBoundaryNoOverflow`（300 行/300 列/254~257 行边界）ASan 无越界；
  单测 1019→1023/0。中期动态化解除 256 限制见 `UI_FIX_PLAN.md`（可选）。

#### DA-1130-10 分层编译 PUBLIC 静态库传播致 GN_Vk 双实例（VK_LAYER_SPLIT 分层编译引入，同批修复）

- **判定：已修复（2026-11-30）**　**严重度：🔴 Critical**　**锚点**：`CMakeLists.txt`（GN_mini 对三层 .a 的链接可见性）、
  `src/graphics/_Vulkan/GN_Vk.cpp:22`（`GN_Vk` 全局定义）。
- **机制（ASan odr-violation 实证）**：分层编译把 vk 三层做成 STATIC 库后，若以 `PUBLIC` 链进 GN_mini，
  CMake 会把三个 .a 传播给所有链接 GN_mini 的可执行文件；测试/示例直引 `GN_Vk` 等符号时按需抽取
  会把 `GN_Vk.o` 再抽一份进 exe——`GN_Vk` 全局在 exe 与 .so 各一份（11872 B × 2），状态分裂：
  exe 侧初始化的上下文与 .so 侧绘制用的上下文不是同一个，表现为初始化后 `free(): double free detected in tcache 2`
  / `corrupted size vs. prev_size`，smoke 13 项里 11 项崩溃。
- **修复**：三层 .a 改 `PRIVATE` 链接（whole-archive 仍只作用于 GN_mini 自身），exe 只见 .so 单一实例；
  glfw/vulkan/png/openal/z 维持 PUBLIC 不变。
- **复算**：ASan 构建 `headlessCheck` 报 odr-violation（修复前）→ 修复后消失；`nm -D` 与分层前零差异；
  smoke 13/0、gpuCheck 172/0（修复后全量门禁）。
- **教训**：静态库吸收进共享库时链接可见性必须 PRIVATE；PUBLIC 传播 + 按需抽取 = 全局变量双实例。
  分层构建的验收必须包含**可执行文件侧**的冒烟，不能只看库的 nm/单测。

#### DA-1130-11 构建产物目录硬编码致 asan/fuzz 覆盖 release 产物（B8 遗留，分层编译验收时暴露，已修复）

- **判定：已修复（2026-11-30）**　**严重度：🟠 High（工程流程）**　**锚点**：`CMakeLists.txt`（`GN_OUT_DIR` 原硬编码 `${CMAKE_SOURCE_DIR}/build-cmake`）、`Makefile:326,121`（`make asan`/`make fuzz` 期望 `./build-asan/unit_tests`、`./build-fuzz/fuzzParsers`）。
- **机制（实证）**：所有构建目录（default/debug/asan/fuzz）的可执行文件与库都输出到 `build-cmake/`——
  ASan 构建会**覆盖 release 的 libGN_mini.so 与二进制**（本次分层编译验收时 nm 出现 `__odr_asan.*` 符号实证）；
  且 `make asan`/`make fuzz` 按 Makefile 路径找不到自己的产物（`build-asan/unit_tests` 不存在）。
- **修复**：`GN_OUT_DIR` 改 `${CMAKE_BINARY_DIR}`——产物跟随各自构建目录；default 仍 build-cmake（smoke/parity/根软链零改动），asan→build-asan、fuzz→build-fuzz、debug→build-cmake-debug，与 Makefile 期望对齐。
- **复算**：修复后 `make asan` 产出 `build-asan/unit_tests` 并跑通；default 构建 nm 无 `__odr_asan.*`；smoke 13/0。
- **教训**：多构建目录共用一个产物目录 = 互相覆盖；验收 ASan/调试构建后必须重链 release 产物再跑门禁。

#### DA-1130-12 sCLOTH_DESC.aFriction 承诺默认 0 但无初始化器（ASan 单测暴露，已修复）

- **判定：已修复（2026-11-30）**　**严重度：🟠 High**　**锚点**：`src/graphics/GN_3Dcloth.h`（`float aFriction;` 原无初始化器）、`src/graphics/GN_3Dcloth.cpp`（create 校验 `!(desc.aFriction >= 0.0f)`）、`tests/unit/testCloth.cpp:17`（makeDesc 不填 aFriction）。
- **机制（ASan 实证）**：注释承诺「默认 0（保持 v1 无摩擦行为）」但字段无初始化器；调用方不填时读栈垃圾。
  release 优化下栈碰巧为 0 → 单测通过；ASan 毒化栈（0xbe…）→ `aFriction >= 0` 校验失败 → create 返回 false，
  testCloth 4 例失败（1023 中 4 failed / 11 assertions）。属既有潜伏缺陷（摩擦字段引入时即存在），非本批改动引入。
- **修复**：`float aFriction = 0.0f;`（与注释契约一致；显式填值的调用方行为逐位不变）。
- **复算**：`make asan`（修复后产物在 build-asan/，见 DA-1130-11）单测 1023/0；release 单测 1023/0 无回归。
- **教训**：「注释承诺的默认值」必须由初始化器兑现；ASan 构建是未初始化栈读的有效探针，门禁应常跑。

#### DA-1130-13 文本剪裁区泄漏到整帧致后续图像消失（UI 视觉验收暴露，已修复）

- **判定：已修复（2026-11-30）**　**严重度：🔴 Critical**　**锚点**：`src/graphics/_Vulkan/vkFrame2d.cpp`（`FlushVertexBatch`）、`src/graphics/GN_2D.cpp:101`（`ScissorRectRemove`）、`src/graphics/GN_Font.cpp:410`（`Show` 设/撤剪裁区）。
- **机制**：`cTEXT_ART::Show`（rect_fill=false 路径）绘制前 `ScissorRectSetup(文本区)`、绘制后 `ScissorRectRemove()`。
  Remove 走 `GN_VkSetScissor(0,0,0,0,false)` 只把 `scissorDirty` 置位、`scissorRect` 恢复全视口，真正的
  `vkCmdSetScissor` 推迟到下一次绘制的 `FlushBatchIfScissorDirty`。2D 是帧末统一 `FlushVertexBatch` 按批绘制——
  若文本是帧内最后一笔（或其后无触发 flush 的绘制），命令缓冲就停在最后一个文本剪裁区，flush 把**整帧所有批**
  都裁到该区域。表现：UI 文本之后画的图像全部消失，画面只剩最后一批文本（视觉验收里「只有矩形/只剩脚注」的根因之一）。
- **修复**：`FlushVertexBatch` 绘制前若 `scissorDirty` 补记一次 `vkCmdSetScissor(scissorRect)` 并清 dirty，
  保证帧末 flush 用恢复后的全视口剪裁。
- **复算**：`tests/uiCheck` 新增回归 `ui.scissor.beforeText`/`ui.scissor.afterText`（图像→文本→图像，回读文本前后
  两矩形都必须呈现）——修复前 FAIL、修复后 PASS；uiCheck 12/0、make ci 全绿。
- **遗留**：大字号标题文本在视口顶部（y≈24）渲染成实心填充块、同字体同参数在底部（y≈660）正常——疑似字体绘制
  另一处 y 相关缺陷，未根因定位，视觉验收暂以底部文本带承载可读标题；待后续单独排查（不属本条 scissor 修复范围）。

#### DA-1130-14 cSCROLL_LIST::SetOffsetRatio 手动偏移不触发重排（已修）+ headless 滚动输入待排查

- **判定：部分修复（2026-11-30）**　**严重度：🟠 High**　**锚点**：`src/ui/uiScrollList.inc:243`（`SetOffsetRatio`）、`src/ui/uiScrollCtrl.inc`（滚动输入/偏移动画）。
- **已修部分**：`SetOffsetRatio` 设 `zTextOffsettg`/`zTextOffset` 后**未置 `zReArrange=true`**，绘制区位置不随偏移重排——
  手动设偏移比率后画面不更新。修复：末尾补 `zReArrange = true`（与 `RePos` 一致）。
- **待排查部分（如实记录，未根因）**：视觉验收里想驱动滚动列表自动滚动，实测 headless 下
  `SetOffsetRatio`（每帧往复）、合成滚轮 `Mouse1[GM_TOP/GM_BOTTOM]`、左键拖动 `mouseMSY`、
  乃至置 `RecvInputUiObject=&list`，`GetOffsetRatio()` 始终为 0（`zTextOffset` 不动）。
  `GetTotalOffset()=-1224`（24 项可滚动范围正常）。疑似 `cSCROLL_LIST::UpdateRun(dt,parent)` 的滚动偏移
  动画路径与 `cSCROLL_RECT` 不同（后者在单参 `UpdateRun(dt)` 里做 `zTextOffset += (tg-cur)*zOffsetSheep*TimeRatioL`），
  列表版可能需另走的重排/动画触发。**未定位根因**，演示先呈现静态滚动容器（24 项 + 滚动条，首屏 Item 0..7），
  自动滚动动画待后续排查滚动输入路径后补。
- **复算**：`make ci` 全绿；SetOffsetRatio 重排修复不影响既有单测/冒烟。

## 6. 2026-12-02 批（UI 修复段 A1–A7）

> 背景：`docs/UI_REFACTOR_PLAN.md` 的修复段。四条都是「先修/先定性、再改代码」，每条都带 uiCheck 回归站点。
> 门禁：单测 1024/0（+1）、uiCheck 15/0（+3）、gpuCheck 172/0、smoke 14/0。

#### DA-1202-01 `ComputeArrangeRangeData` 在 i/j_compartment==0 时整数除零 SIGFPE（已修）

- **判定：已修复**　**严重度：🟠 High**　**锚点**：`src/ui/GN_Layout.cpp:615-616`（`ww / parm->i_compartment`），另 736/890/907/1001 行同类。
- **机制**：`i_compartment`/`j_compartment` 的注释写着「值0:自动合适的间距」，即 0 是合法值，但本函数多处对它们做**整数**除法；
  0 直接 SIGFPE（进程异常退出，不是画错）。长期没暴露是因为 `sARRANGE_FMT()` 默认构造是空实现（F4），
  局部变量里的值是不确定的脏数据，碰巧非 0 掩盖了除零。
- **触发条件**：修掉 F4（默认构造初始化）后立即复现——`tests/unit/testLayout.cpp` 新增 `layoutArrangeFmtDefaultInit`
  第一次跑就 `Floating point exception (core dumped)`（exit=136）。
- **修复**：函数入口对 0 做局部规整（`parm_fixed` 副本，0→1），不修改调用方对象；本函数没有「自动间距」算法，按 1 处理是唯一不崩且不越界的解。
- **复算**：`./build-cmake/unit_tests` → `layoutArrangeFmtDefaultInit` PASS；全量 1024 cases / 0 failed。

#### DA-1202-02 顶点批跨 scissor 共用最后矩形：剪裁区中途恢复后内容溢出边框（已修）

- **判定：已修复**　**严重度：🔴 High（视觉）**　**锚点**：`src/graphics/_Vulkan/vkFrame2d.cpp`（`GN_VkSetScissor` / `FlushBatchIfScissorDirty` / `FlushVertexBatch`）。
- **机制**：2D 顶点一路攒到帧末才 `vkCmdDraw`，而 scissor 是命令缓冲状态 → 一次 flush 里**所有批共用最后一次设置的矩形**。
  `cSCROLL_LIST` 画自己的行时设了包围框剪裁、画完 `ScissorRectRemove` 恢复全视口，于是先前那批本该被裁的行
  按全视口绘制：视觉验收里 `examples/uiShowcase` 的 Item 8/9 直接画到面板外（截图可见）。
- **修复**：批边界记录**每批自己的矩形**（`GN_Vk.s2DDyn.batchScissor`），flush 时逐批 `vkCmdSetScissor` 再 draw。
  `GN_VkSetScissor` 在矩形真正变化时封上一批（`BatchSwitchScissor`），不再需要帧中强制 flush。
  附带修：帧首必须把 CPU 侧 `GN_Vk.scissorRect` 同步为全视口（否则帧首那批带 NSDMI 零矩形=全裁掉，画面全黑）。
- **复算**：`uiCheck` 新增 `ui.scrolllist.clip`（4 项×20px 内容塞进 40px 视口，框外像素必须为背景）——
  修复前 FAIL（重叠色 241,99,241）、修复后 PASS（0,0,0）；`uiShowcase` 重出帧，溢出消失。

#### DA-1202-03 批表三张数组与顶点批可能错位（已修）

- **判定：已修复**　**严重度：🟠 High**　**锚点**：`vkFrame2d.cpp` `BatchSwitchPipeline`（原只 push End/DS/Pipe 三张，漏 Scissor）、
  `FlushVertexBatch` 帧末（原 `if(lastDS != VK_NULL_HANDLE)` 才 push，lastDS 为空时跳过）。
- **机制**：flush 用 `batchEnd[i]` 和 `batchPipe[i]` 按下标配对；任一张表少 push 一条，后面所有批的管线/描述符/scissor 全部错位一格。
  DA-1202-02 引入第四张表（scissor）后先暴露为「红矩形被裁成文本框」；追到根因是 `BatchSwitchPipeline` 漏 push。
- **修复**：四条 push 收进同一处（`BatchSwitchScissor` 与各 switch 函数），帧末无条件封批；flush 时下标统一。
- **复算**：uiCheck 15/0（`ui.scissor.beforeText` 从 FAIL 转 PASS 即为该条修复的证据）。

#### DA-1202-04 2D 绘制对「有视图无描述符集」的图静默退回白纹理（已修）

- **判定：已修复**　**严重度：🟠 High（视觉）**　**锚点**：`src/graphics/_Vulkan/vkDraw2d.cpp` 四处取描述符集
  （原 `img && img->vkDescriptorSet ? ... : GN_Vk.defaultDS`）。
- **机制**：`defaultDS` 是 1×1 纯白。图有 `vkImageView` 但描述符集还没建（字体图集在 Vulkan 就绪前创建、`GrowAtlas` 换图后旧集悬垂）
  时，整块被画成实心白——这正是 `examples/uiShowcase` 里「首笔可见字形成实心块、必须屏外 warmup」的机制。
- **修复**：新增 `EnsureImageDescriptorSet`（有视图无集时惰性补建）+ `ResolveDrawDescriptorSet` 统一取集；
  有图却建不出集时**不画**（宁缺也不画白块），`img==nullptr` 的纯色绘制仍走 `defaultDS`。
- **复算**：`uiCheck` 新增 `ui.image.lazyDS`（人为清空描述符集后绘制红图，回读必须是红 241,99,99 而非白）——
  修复前 FAIL、修复后 PASS（已双向验证：撤掉修复即 FAIL）。
- **未覆盖**：本容器无 CJK/DejaVu 字体，FreeType 路径不可达（`aFont.zFontMapFormat==1`，走内建位图字库），
  故「字体图集」这一具体场景无法在此复现；本条修的是**机制**（静默用错纹理），与字体无关。

## 7. 相关台账

- `docs/DEFECT_AUDIT_2026-11-21.md` — B5e 逐条复核（判定、锚点、17 条差集、越界发现）。
- `docs/STRCPY_AUDIT_2026-11-21.md` — 71 处裸 `strcpy`/`strcat` 逐处登记（加固 9 / 契约 22 / 已核 39 / 非代码 1）。
- `docs/BUFFER_SIZE_AUDIT.md` — B5f 的 36 处 buffer-size TODO 收口记录。
- `docs/BACKLOG.md` — 唯一待办账本（DA-M2/M3 的 planned/blocked 行在此）。
