# GnVk — CMake 构建（B8，2026-11-26）
#
# 与 Makefile 的 Linux/Vulkan 配置做 parity（同一套源码/宏/特性检测/优化级别）：
#   cmake --preset default && cmake --build --preset default -j2
#   LD_LIBRARY_PATH=build-cmake ./build-cmake/unit_tests
#   GN_BUILD_DIR=build-cmake tests/smoke/runSamples.sh
#
# D3（2026-11-26）：官方仅支持 Linux。本 CMake 构建只实现 Linux/Vulkan；
# Windows/macOS/Android 的 experimental 目标仍走 Makefile（PLATFORM=...）。
# parity 验证完成前，Makefile 仍是 ci 的驱动（make ci 不变）。
cmake_minimum_required(VERSION 3.16)
project(GnVk LANGUAGES CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "GnVk CMake 构建仅支持 Linux（D3）。experimental 平台请用 Makefile PLATFORM=...")
endif()

set(CMAKE_CXX_STANDARD 17) # B9-2：C++17（Linux-only，D3；全仓扫描 0 error）
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF) # -std=c++17（不是 gnu++17）；Makefile.legacy 交叉平台仍 c++11（experimental）
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
# parity：Makefile 恒用 -O3 且不带 -DNDEBUG（assert 保持启用），这里对齐
set(CMAKE_CXX_FLAGS_RELEASE "-O3")

option(GN_BUILD_TESTS "编译引擎验证（单测/GPU 验收/headless/fuzz/cornell）" ON)
option(GN_BUILD_EXAMPLES "编译业务示例（examples/，ENGINE_BUSINESS_SPLIT_PLAN S1）" ON)

# 产物跟随各自构建目录（DA-1130-11）：default→build-cmake/（runSamples.sh 用 GN_BUILD_DIR
# 指向这里做 parity）、asan→build-asan/、fuzz→build-fuzz/、debug→build-cmake-debug/。
# 此前硬编码 build-cmake 会让 asan/fuzz 构建覆盖 release 产物，且 make asan/fuzz 找不到自己的二进制。
set(GN_OUT_DIR "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${GN_OUT_DIR}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${GN_OUT_DIR}")

# ── 可选特性检测（与 Makefile 同一组 pkg-config 项）──────────────
find_package(PkgConfig REQUIRED)
set(GN_FEATURE_DEFS "")
set(GN_FEATURE_LIBS "")

pkg_check_modules(GN_X11 QUIET x11)
if(GN_X11_FOUND)
    list(APPEND GN_FEATURE_DEFS GN_HAS_X11_CLIPBOARD)
    list(APPEND GN_FEATURE_LIBS ${GN_X11_LINK_LIBRARIES})
endif()
pkg_check_modules(GN_ALSA QUIET alsa)
if(GN_ALSA_FOUND)
    list(APPEND GN_FEATURE_DEFS GN_HAS_ALSA_VOLUME)
    list(APPEND GN_FEATURE_LIBS ${GN_ALSA_LINK_LIBRARIES})
endif()
pkg_check_modules(GN_FFMPEG QUIET libavcodec libavformat libavutil libswscale)
if(GN_FFMPEG_FOUND)
    list(APPEND GN_FEATURE_DEFS GN_HAS_FFMPEG)
    list(APPEND GN_FEATURE_LIBS ${GN_FFMPEG_LINK_LIBRARIES})
endif()
pkg_check_modules(GN_FT QUIET freetype2)
if(GN_FT_FOUND)
    list(APPEND GN_FEATURE_DEFS GN_HAS_FREETYPE)
    list(APPEND GN_FEATURE_LIBS ${GN_FT_LINK_LIBRARIES})
    # parity 注意：pkg_check_modules 的 INCLUDE_DIRS 是传递闭包（会带出 libpng16 的头，
    # 抢在 external/include 的 libpng 1.2.4 之前导致 png_struct 变 opaque）。
    # Makefile 只用 freetype2 自身的 Cflags，这里只保留 freetype2 目录。
    set(GN_FT_OWN_INCS ${GN_FT_INCLUDE_DIRS})
    list(FILTER GN_FT_OWN_INCS INCLUDE REGEX "freetype2$")
    include_directories(${GN_FT_OWN_INCS})
endif()
pkg_check_modules(GN_JPEG QUIET libjpeg)
if(GN_JPEG_FOUND)
    list(APPEND GN_FEATURE_DEFS GN_HAS_JPEG)
    list(APPEND GN_FEATURE_LIBS ${GN_JPEG_LINK_LIBRARIES})
endif()

# ── 引擎共享库（源文件集合与 Makefile 的 ENGINE_SRC 一致）────────
file(GLOB GN_ENGINE_SRC CONFIGURE_DEPENDS
    src/core/*.cpp
    src/graphics/*.cpp
    src/audio/*.cpp src/audio/_Sound/*.cpp
    src/input/*.cpp
    src/ui/*.cpp
    # UI 分层（docs/UI_REFACTOR_PLAN.md §4）：U0 base / U1 widgets / U2 composite
    # 已拆为下方三个 STATIC（B3）；editor/ 是唯一带编辑器插件耦合的目录，
    # 留在 GN_mini 源集（将来 S4 拆 libGN_editor 时再动）。
    src/ui/editor/*.cpp
    src/network/*.cpp src/network/_Net/*.cpp
    src/file/*.cpp
    src/platform/_Main/*.cpp src/platform/_Sys/*.cpp
    src/media/Media/*.cpp
    src/mmd/*.cpp)
# ── vk 后端三层静态库（VK_LAYER_SPLIT：分层编译 → .a → 链接进 GN_mini）────
# V0 base（纯 vk）/ V1 modules（只依赖 vk）/ V2 cross（交叉依赖）。
# 编译 flags/宏/include 与 GN_mini 完全同源（下方变量），避免分层后漂移；
# 每层另有独立 make 入口（src/graphics/_Vulkan/{base,modules,.}/Makefile，薄封装到本 CMake 目标）。
set(GN_PUBLIC_INCS
    src src/core src/graphics src/graphics/_Vulkan src/graphics/_Vulkan/base
    src/graphics/_Vulkan/modules src/audio src/input src/ui
    src/ui/base src/ui/widgets src/ui/composite src/ui/editor
    src/network src/file src/platform src/media src/plugin external/include)
set(GN_PUBLIC_DEFS
    GN_USING_VULKAN_GLFW_LINUX
    GN_USING_SOURCE_CODE GN_INIT_USING_SOURCE_CODE GN_MAIN_USING_SOURCE_CODE
    GN_SYS_USING_SOURCE_CODE GN_G_USING_SOURCE_CODE GN_SOUND_USING_SOURCE_CODE
    GN_NET_USING_SOURCE_CODE GNm_USING_SOURCE_CODE
    ${GN_FEATURE_DEFS})

file(GLOB GN_VK_BASE_SRC CONFIGURE_DEPENDS src/graphics/_Vulkan/base/*.cpp)
file(GLOB GN_VK_MODULES_SRC CONFIGURE_DEPENDS src/graphics/_Vulkan/modules/*.cpp)
file(GLOB GN_VK_CROSS_SRC CONFIGURE_DEPENDS src/graphics/_Vulkan/*.cpp)
add_library(gn_vk_base STATIC ${GN_VK_BASE_SRC})
add_library(gn_vk_modules STATIC ${GN_VK_MODULES_SRC})
add_library(gn_vk_cross STATIC ${GN_VK_CROSS_SRC})
foreach(t gn_vk_base gn_vk_modules gn_vk_cross)
    # .a 要链接进共享库，全部目标文件必须 PIC
    set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${t} PUBLIC ${GN_PUBLIC_INCS})
    target_compile_definitions(${t} PUBLIC ${GN_PUBLIC_DEFS})
    target_compile_options(${t} PRIVATE -Wall -Wextra -Wno-unused-parameter -msse2 -include cctype)
    target_link_libraries(${t} PUBLIC vulkan)
endforeach()
# 层间依赖方向：modules → base；cross → modules/base（lint 钉住，见 tests/lint/vk_layers.sh）
target_link_libraries(gn_vk_modules PUBLIC gn_vk_base)
target_link_libraries(gn_vk_cross PUBLIC gn_vk_modules gn_vk_base)

# ── UI 三层静态库（UI_REFACTOR_PLAN B3：move-only 分层编译 → .a → 链接进 GN_mini）──
# U0 base（类型+排版）/ U1 widgets（组/场景+基础控件，8 个 .inc 留在本层保单 TU 语义）/
# U2 composite（复合控件+序列化）。flags/宏/include 与 GN_mini 完全同源（上方变量）；
# 每层另有独立 make 入口（src/ui/{base,widgets,composite}/Makefile，薄封装到本 CMake 目标）。
# 符号名零变化（.gui 存档带类名与 eUI_TYPE 数值，本轮不许破坏性重命名）。
file(GLOB GN_UI_BASE_SRC CONFIGURE_DEPENDS src/ui/base/*.cpp)
file(GLOB GN_UI_WIDGETS_SRC CONFIGURE_DEPENDS src/ui/widgets/*.cpp)
file(GLOB GN_UI_COMPOSITE_SRC CONFIGURE_DEPENDS src/ui/composite/*.cpp)
add_library(gn_ui_base STATIC ${GN_UI_BASE_SRC})
add_library(gn_ui_widgets STATIC ${GN_UI_WIDGETS_SRC})
add_library(gn_ui_composite STATIC ${GN_UI_COMPOSITE_SRC})
foreach(t gn_ui_base gn_ui_widgets gn_ui_composite)
    set_target_properties(${t} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_include_directories(${t} PUBLIC ${GN_PUBLIC_INCS})
    target_compile_definitions(${t} PUBLIC ${GN_PUBLIC_DEFS})
    target_compile_options(${t} PRIVATE -Wall -Wextra -Wno-unused-parameter -msse2 -include cctype)
    target_link_libraries(${t} PUBLIC vulkan)
endforeach()
# 层间依赖方向：widgets → base；composite → widgets/base（lint 钉住，见 tests/lint/ui_layers.sh）
target_link_libraries(gn_ui_widgets PUBLIC gn_ui_base)
target_link_libraries(gn_ui_composite PUBLIC gn_ui_widgets gn_ui_base)

add_library(GN_mini SHARED ${GN_ENGINE_SRC})
target_include_directories(GN_mini PUBLIC
    src src/core src/graphics src/graphics/_Vulkan src/graphics/_Vulkan/base src/graphics/_Vulkan/modules src/audio src/input src/ui
    src/ui/base src/ui/widgets src/ui/composite src/ui/editor
    src/network src/file src/platform src/media src/plugin external/include)
# 宏与 Makefile 的 DEFINES + MODULE_DEFINES 一致；PUBLIC 让测试目标同样拿到
target_compile_definitions(GN_mini PUBLIC
    GN_USING_VULKAN_GLFW_LINUX
    GN_USING_SOURCE_CODE GN_INIT_USING_SOURCE_CODE GN_MAIN_USING_SOURCE_CODE
    GN_SYS_USING_SOURCE_CODE GN_G_USING_SOURCE_CODE GN_SOUND_USING_SOURCE_CODE
    GN_NET_USING_SOURCE_CODE GNm_USING_SOURCE_CODE
    ${GN_FEATURE_DEFS})
# parity：-O3 来自 CMAKE_CXX_FLAGS_RELEASE；其余与 CXXFLAGS_BASE+EXTRA 一致
# -Wno-unused-parameter：接口桩/虚函数空实现的未用形参过多（约 1.1 万条），降噪但保留其余警告
target_compile_options(GN_mini PRIVATE -Wall -Wextra -Wno-unused-parameter -msse2 -include cctype)
# whole-archive：三层 .a 的全部目标文件都进 .so——导出 API 可能只被外部调用，
# 按需抽取会静默丢符号（ABI 破坏）；这里显式全量吸收，nm -D 与分层前一致。
# 三层 .a 必须 PRIVATE：PUBLIC 会把静态库传播给链接 GN_mini 的可执行文件，
# 测试/示例直引 GN_Vk 等符号时会从 .a 再抽一份目标文件进 exe——GN_Vk 全局出现
# 两份实例（ODR 违规，ASan 实证），状态分裂导致 double free。PRIVATE 后 exe 只见 .so。
target_link_libraries(GN_mini PRIVATE
    -Wl,--whole-archive gn_vk_cross gn_vk_modules gn_vk_base
    gn_ui_composite gn_ui_widgets gn_ui_base -Wl,--no-whole-archive)
target_link_libraries(GN_mini PUBLIC glfw vulkan png openal z ${GN_FEATURE_LIBS})

# ── 引擎验证与业务示例（-O2；B9-1 起无 -fpermissive）───
# S1（ENGINE_BUSINESS_SPLIT_PLAN）：GN_BUILD_TESTS 只管 tests/ 引擎验证，
# GN_BUILD_EXAMPLES 只管 examples/ 业务示例；两个开关互不牵连。
if(GN_BUILD_TESTS OR GN_BUILD_EXAMPLES)
    function(gn_add_exe name)
        cmake_parse_arguments(ARG "" "" "SRCS;INCS" ${ARGN})
        add_executable(${name} ${ARG_SRCS})
        target_compile_options(${name} PRIVATE -O2)
        if(ARG_INCS)
            target_include_directories(${name} PRIVATE ${ARG_INCS})
        endif()
        target_link_libraries(${name} PRIVATE GN_mini)
        # 产物同目录即可找到 libGN_mini.so（Makefile 靠 LD_LIBRARY_PATH=.）
        set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
    endfunction()
endif()

if(GN_BUILD_TESTS)
    # 单测：tests/unit + 两个示例的键位绑定表/换装规则（examples/，S1）+ 程序化资产生成器
    file(GLOB GN_UNIT_SRC CONFIGURE_DEPENDS tests/unit/*.cpp)
    gn_add_exe(unit_tests SRCS ${GN_UNIT_SRC}
        examples/mmdViewer/mmdViewerActions.cpp
        examples/imoScene/imoSceneActions.cpp
        examples/imoScene/imoSceneOutfitConfig.cpp
        examples/imoScene/imoSceneOutfit.cpp
        tests/fixtures/fixtures.cpp
        INCS tests/unit examples/mmdViewer examples/imoScene tests/fixtures)

    file(GLOB GN_FIXTURE_SRC CONFIGURE_DEPENDS tests/fixtures/*.cpp)
    gn_add_exe(fixtures SRCS ${GN_FIXTURE_SRC} INCS tests/fixtures)

    file(GLOB GN_GPU_SRC CONFIGURE_DEPENDS tests/gpu/*.cpp)
    gn_add_exe(gpuCheck SRCS ${GN_GPU_SRC} tests/fixtures/fixtures.cpp INCS tests/fixtures)

    file(GLOB GN_HEADLESS_SRC CONFIGURE_DEPENDS tests/headless/*.cpp)
    gn_add_exe(headlessCheck SRCS ${GN_HEADLESS_SRC})

    # UI 组件验收（无窗口离屏 + 合成输入 + 像素回读）
    gn_add_exe(uiCheck SRCS tests/uiCheck/main.cpp)

    # 2D 绘制面 golden 验收（2D_LIBRARY_PLAN P0：不驱动 UI，直接画标准图案断言像素）
    gn_add_exe(draw2dCheck SRCS tests/draw2dCheck/main.cpp tests/draw2dCheck/sites_golden.cpp tests/draw2dCheck/sites_c0.cpp tests/draw2dCheck/sites_c1.cpp tests/draw2dCheck/sites_c2.cpp tests/draw2dCheck/sites_c3.cpp tests/draw2dCheck/sites_c4a.cpp tests/draw2dCheck/sites_c4b.cpp tests/draw2dCheck/sites_c5.cpp tests/draw2dCheck/sites_c6.cpp tests/draw2dCheck/sites_c7.cpp)

    # B9-5 解析器模糊测试（纯 CPU 解析器；ASan 构建见 make fuzz）
    gn_add_exe(fuzzParsers SRCS tests/fuzz/fuzzParsers.cpp INCS src/mmd)

endif()

# ── 业务示例（examples/，S1：与引擎验证分开关）─────────────────
if(GN_BUILD_EXAMPLES)
    # 普通示例：examples/<dir>/*.cpp → <name>
    foreach(name physicsBoxes characterDemo physicsVideo clothDemo fireLighting
                 editorGizmo gizmoInput undoDemo characterPush mmdViewer imoScene deskLamp lightLab glassBulb glassCup
                 skyShowcase uiShowcase canvasShowcase)
        file(GLOB GN_SRC_${name} CONFIGURE_DEPENDS examples/${name}/*.cpp)
        gn_add_exe(${name} SRCS ${GN_SRC_${name}})
    endforeach()

    # 带 examples/common 的示例
    foreach(name shadowProbe multiShadowDemo ragdollDemo ikDemo rootMotion animBlend)
        file(GLOB GN_SRC_${name} CONFIGURE_DEPENDS examples/${name}/*.cpp)
        gn_add_exe(${name} SRCS ${GN_SRC_${name}} INCS examples/common)
    endforeach()

endif()

if(GN_BUILD_TESTS)
    # ── Cornell 家族（引擎验证：parity 参考基准，留 tests/；Makefile 用显式源列表）──
    # cornellBox：链引擎，-O2 -pthread（其余同普通示例）
    gn_add_exe(cornellBox SRCS
        tests/cornellBox/main.cpp tests/cornellBox/cornellScene.cpp
        tests/cornellBox/cornellCamera.cpp tests/cornellBox/cornellHud.cpp
        tests/cornellBox/cornellGeometry.cpp tests/cornellBox/cornellCapture.cpp
        tests/cornellBox/cornellCpuRt.cpp tests/cornellBox/cornellProbeBake.cpp
        tests/cornellBox/cornellGpuRt.cpp
        tests/cornellBox/cornellRtAs.cpp tests/cornellBox/cornellRtDevice.cpp)
    target_compile_options(cornellBox PRIVATE -pthread)

    # 独立工具（不链引擎库，与 Makefile 一致）
    function(gn_add_standalone name)
        cmake_parse_arguments(ARG "" "OPT" "SRCS;INCS;LIBS" ${ARGN})
        add_executable(${name} ${ARG_SRCS})
        target_compile_options(${name} PRIVATE ${ARG_OPT})
        if(ARG_INCS)
            target_include_directories(${name} PRIVATE ${ARG_INCS})
        endif()
        target_link_libraries(${name} PRIVATE ${ARG_LIBS})
        set_target_properties(${name} PROPERTIES BUILD_RPATH "$ORIGIN")
    endfunction()
    gn_add_standalone(cornellPt OPT -O3 -pthread INCS tests/cornellBox LIBS png z
        SRCS tests/cornellBox/cornellGeometry.cpp tests/cornellBox/cornellPathTracer.cpp
             tests/cornellBox/cornellPtMain.cpp)
    gn_add_standalone(cornellCompare OPT -O2 LIBS png z
        SRCS tests/cornellBox/cornellCompare.cpp)
    gn_add_standalone(cornellRtProbe OPT -O2 -pthread LIBS png z
        SRCS tests/cornellBox/cornellGeometry.cpp tests/cornellBox/cornellCpuRt.cpp
             tests/cornellBox/cornellCpuRtProbe.cpp)
    gn_add_standalone(cornellGpuRtProbe OPT -O2 -pthread LIBS vulkan png z
        SRCS tests/cornellBox/cornellGeometry.cpp tests/cornellBox/cornellCpuRt.cpp
             tests/cornellBox/cornellGpuRt.cpp tests/cornellBox/cornellRtAs.cpp
             tests/cornellBox/cornellGpuRtProbe.cpp)
    gn_add_standalone(cornellHwRtProbe OPT -O2 -pthread LIBS vulkan png z
        SRCS tests/cornellBox/cornellGeometry.cpp tests/cornellBox/cornellCpuRt.cpp
             tests/cornellBox/cornellGpuRt.cpp tests/cornellBox/cornellRtAs.cpp
             tests/cornellBox/cornellRtDevice.cpp tests/cornellBox/cornellHwRtProbe.cpp)

    # 三个光追自检含 cornellCpuRt.cpp（#include <GN.h>）且调用 GN3d:: 引擎函数：
    # 需要引擎头路径、宏并链接引擎库。Makefile 旧规则漏了 -I 与 -lGN_mini 导致编不过，
    # 2026-11-26 两边同步修复（DEFECT_ANALYSIS 登记）。
    foreach(probe cornellRtProbe cornellGpuRtProbe cornellHwRtProbe)
        target_link_libraries(${probe} PRIVATE GN_mini)
    endforeach()
endif()