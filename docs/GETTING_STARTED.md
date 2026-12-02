# GN_mini 快速入门指南 (Linux)

> **状态**：✅ 现行 — 从零编译到跑通第一个应用的路径；含无 GPU（lavapipe）与 `make ci` 的口径。

> Vulkan 后端 | 最后更新: 2026-07-04

## 环境要求

- **Linux** (推荐 Ubuntu 22.04+)
- **GPU** 支持 Vulkan 1.0+ (含 RADV/AMDVLK/NVIDIA 驱动)
- **编译工具**: g++ 11+ / clang 14+, GNU Make
- **依赖库**: 见 [README.md](../README.md#依赖)

### 安装依赖 (Ubuntu/Debian)

```bash
sudo apt install build-essential libglfw3-dev libvulkan-dev \
  libpng-dev libfreetype-dev libopenal-dev libz-dev \
  libx11-dev libasound2-dev \
  libavcodec-dev libavformat-dev libswscale-dev libavutil-dev \
  glslang-tools
```

## 编译引擎

```bash
git clone <repo-url> GnVk
cd GnVk
make              # 编译 libGN_mini.so
make shaders      # 编译 GLSL → SPIR-V (如有着色器修改)
```

### 分层编译（vk 后端三层，VK_LAYER_SPLIT）

vk 后端按依赖方向分三层，各自编译成静态库再链接进 `libGN_mini.so`：

```bash
make -C src/graphics/_Vulkan/base      # V0 纯 vk 原语 → build-cmake/libgn_vk_base.a
make -C src/graphics/_Vulkan/modules   # V1 设备参数化模块 → libgn_vk_modules.a
make -C src/graphics/_Vulkan           # V2 交叉层（帧编排/绑定）→ libgn_vk_cross.a
```

- 三个 .a 由顶层 CMake 以 `--whole-archive` 全量吸收（PRIVATE 链接，防导出符号丢失/双实例）；
- 每层 Makefile 是薄封装，编译定义唯一来源仍是根 `CMakeLists.txt`；
- 依赖方向由 `tests/lint/vk_layers.sh` 门禁钉住（V0/V1 禁引擎上下文与向上 include），随 `make ci` 执行；
- 业务示例在 `examples/`（`GN_BUILD_EXAMPLES` 开关），只许 include 公共头清单
  `tests/lint/public_headers.txt`（L6 门禁）；引擎验证在 `tests/`（`GN_BUILD_TESTS`）。

### UI 四层目录（UI_REFACTOR_PLAN §4）

`src/ui/` 按依赖方向分四层，**只许向下**，由 `tests/lint/ui_layers.sh`（在 `make lint-strict` 里）判定：

| 层 | 目录 | 内容 |
|---|---|---|
| U0 | `src/ui/base/` | 纯类型与算法：`GN_Layout`（靠边方式 / 排列格式 / `sDRAW_AREA`）+ `uiTypes`（组件类型枚举 / `iUI_OBJECT` / `cUI_NEAR_OBJECT` / 工厂与回调指针） |
| U1 | `src/ui/widgets/` | 组/指针/场景（`uiGroup`）+ 基础控件（`GN_UiBase` + 8 个 `.inc`）+ 类型工厂 `uiRegistry.cpp`；`GN_UI.h` 是转发头（`uiTypes.h` + `uiGroup.h`），旧 include 点不用改 |
| U2 | `src/ui/composite/` | 复合控件：文件浏览器 / 树 / 文本输入 / 对话框 / 嵌套列表 + 场景序列化 |
| U2+ | `src/ui/editor/` | 编辑器插件耦合（唯一 include `GN_EdPlugin.h` 的地方，将来可单独拆库） |

两条纪律（不是建议，是门禁）：

1. **U0/U1 不得 include U2/U1 之上的头**。需要 U2 的能力时用函数指针钩子
   （例：`GNu::UiSceneUpdatePriorityDlg`，U1 声明、U2 定义），别直接 include。
2. **`GN_EdPlugin.h` 只许出现在 `src/ui/editor/`**，其余目录零插件依赖。

注意：UI 对外依赖 `GNg` 2D 绘制栈是设计使然（UI 就建在它上面），不在这里判——那由 `layers.sh` 的 L5 口径管。

**UI 分层编译（B3，2026-12-03）**：U0/U1/U2 三层与 vk 后端同款——各自编译成静态库再链接进 `libGN_mini.so`：

```bash
make -C src/ui/base        # U0 类型+排版 → build-cmake/libgn_ui_base.a
make -C src/ui/widgets     # U1 组/场景+基础控件 → libgn_ui_widgets.a
make -C src/ui/composite   # U2 复合控件+序列化 → libgn_ui_composite.a
```

- 三个 .a 由顶层 CMake 以 `--whole-archive` 全量吸收（PRIVATE 链接，防双实例）；
  每层 Makefile 是薄封装，编译定义唯一来源仍是根 `CMakeLists.txt`；
- `editor/`（U2+）暂留 GN_mini 源集，将来 S4 拆 `libGN_editor` 时再动；
- 8 个 `.inc` 实现片段留在 `widgets/` 不拆（保 `GN_UiBase.cpp` 单编译单元语义）；
- 符号名零变化（`.gui` 存档带类名与 `eUI_TYPE` 数值，UI 分层不许破坏性重命名——与 vk 那轮口径相反）。

## 创建应用

应用入口是 `main.cpp` + 回调函数：

```cpp
#include <GN.h>

extern "C" {
GN_CALL void AppInit() {}
GN_CALL void AppUnInit() {}

GN_CALL void AppDisplay2D(unsigned int nTime) {
    // 2D 绘制代码
    GN_RunTextOut("Hello Vulkan!", 0, 150, 100, 0, 0, 0xffff3434, GNg::eBLEND_NORMAL);
}

GN_CALL void AppDisplay3D(unsigned int nTime) {}
GN_CALL void AppRun(unsigned int nTime) {}
}

GN_MAIN;
GN_InitLoadCallBackFunc(AppInit, AppUnInit);
GN_InitLoopCallBackFunc(AppDisplay2D, AppDisplay3D, AppRun);
GN_StartRun("My App", 800, 600, 0, false, true, true, 0,0,0,0);
GN_EXIT;
```

编译运行:
```bash
g++ -O2 -std=c++11 -fpermissive \
  -DGN_USING_VULKAN_GLFW_LINUX \
  -DGN_USING_SOURCE_CODE \
  -Isrc -Isrc/core -Isrc/graphics -Isrc/graphics/_Vulkan \
  -Isrc/audio -Isrc/input -Isrc/ui -Isrc/network \
  -Isrc/file -Isrc/platform -Isrc/media -Isrc/plugin \
  -Iexternal/include \
  main.cpp \
  -L. -lGN_mini -lglfw -lvulkan -lpng -lfreetype \
  -lopenal -lz -lX11 -lasound \
  -lavformat -lavcodec -lswscale -lavutil \
  -o myapp

export LD_LIBRARY_PATH=.:$LD_LIBRARY_PATH
./myapp
```

## 回调时序

```
GT_InitAllAndRun:
  └─ AppInit()                    // 一次性初始化
  └─ GF_FrameCycleProc1           // PreFrame回调 (pass前)
  └─ GF_FrameCycleProc2:
       ├─ GN_VkBeginFrame()       // 渲染pass开始
       ├─ AppRun(nTime)           // 逻辑更新
       ├─ AppDisplay2D(nTime)     // 2D绘制
       ├─ AppDisplay3D(nTime)     // 3D绘制
       └─ GN_VkEndFrame()         // 渲染pass结束+提交
  └─ AppUnInit()                  // 清理
```

## 常用 API

| 函数 | 用途 |
|------|------|
| `GNg::ImageDraw(img, x, y, w, h, color, texID, blend)` | 2D 纹理绘制 |
| `GNg::ImageDraw9Square(img, x, y, w, h, color)` | 9宫格绘制 |
| `GNg::LineFrame2dDraw(x, y, w, h, lw, color)` | 矩形边框 |
| `GNg::ImageLoad(path, num, &img, fmt)` | 加载纹理 |
| `GN_RunTextOut(text, count, x, y, w, h, color, blend)` | 文本输出 |
| `GNg::ViewCur->ortho_left/top/right/bottom` | 视口范围 |

## 调试

```bash
# 调试版本 (含符号)
make debug

# 启用 Vulkan Validation Layer
export VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation
./myapp
```
