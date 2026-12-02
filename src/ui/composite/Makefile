# U2 层独立编译入口（UI_REFACTOR_PLAN B3 分层编译）。
# 产物：build-cmake/libgn_ui_composite.a；最终由顶层 CMake 以 --whole-archive 链接进 libGN_mini.so。
# 薄封装（B8 口径）：flags/宏/include 的唯一来源仍是仓库根 CMakeLists.txt，
# 本文件只提供「按层单独编译」的 make 入口，不手写编译规则。
ROOT   := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/../../..)
BUILD  ?= build-cmake
PRESET ?= default

.PHONY: all clean
all:
	@cd $(ROOT) && { test -f $(BUILD)/CMakeCache.txt || cmake --preset $(PRESET); } \
		&& cmake --build --preset $(PRESET) --target gn_ui_composite
	@echo "✅ U2 层: $(ROOT)/$(BUILD)/libgn_ui_composite.a"

clean:
	@rm -f $(ROOT)/$(BUILD)/libgn_ui_composite.a
