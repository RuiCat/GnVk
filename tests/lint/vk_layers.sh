#!/bin/bash
# tests/lint/vk_layers.sh — Vulkan 后端三层依赖检查（VK_LAYER_SPLIT）
#
# 三层定义（数字越小越底层）：
#   V0 base/     vk 底层：只依赖 Vulkan/系统，无 GN_Vk 上下文、无引擎头
#   V1 modules/  只依赖 vk：可用 V0 + Vulkan，无 GN_Vk 上下文、无引擎头
#   V2 根目录    交叉依赖：GN_VkContext / 引擎模块 / 绑定层（不检查）
#
# 退出码：0 = 干净；1 = 有越界；2 = SKIP
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 2
VK=src/graphics/_Vulkan
[ -d "$VK/base" ] || { echo "[SKIP] 无 $VK/base"; exit 2; }

bad=0
echo "==== Vulkan 三层依赖检查 ===="
for layer in base modules; do
    for f in $(find "$VK/$layer" -name '*.cpp' -o -name '*.h' | sort); do
        # 1) 上下文引用：V0/V1 一律禁止
        if grep -qE '\bGN_Vk\.|GN_VkContext' "$f"; then
            echo "  [越界] $f 引用 GN_Vk 上下文（$layer 层禁止）"; bad=1
        fi
        # 2) include 方向：只许系统头、本层、（modules 还许 base）；禁引擎头与根层 vk 头
        grep -oE '#include "[A-Za-z0-9_/.]+\.(h|inc)"' "$f" 2>/dev/null | sed 's/#include "//; s/"//' |
        while read -r inc; do
            base=$(basename "$inc")
            target=$(find src -name "$base" 2>/dev/null | head -1)
            [ -z "$target" ] && continue   # 示例本地/第三方
            case "$target" in
                "$VK/$layer"/*) continue ;;
                "$VK/base"/*) [ "$layer" = modules ] && continue ;;
            esac
            echo "  [越界] $f → $base（$layer 层只许本层$([ "$layer" = modules ] && echo '/base')与系统头）"
            echo x >> /tmp/vk-layers-bad.txt
        done
    done
done
[ -f /tmp/vk-layers-bad.txt ] && { bad=1; rm -f /tmp/vk-layers-bad.txt; }
if [ "$bad" -eq 0 ]; then echo "  OK：base/modules 无上下文引用、无向上 include"; fi
echo "---- 越界: $bad ----"
exit "$bad"
