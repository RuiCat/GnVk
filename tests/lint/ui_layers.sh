#!/bin/bash
# tests/lint/ui_layers.sh — UI 四层依赖方向检查（docs/UI_REFACTOR_PLAN.md §4.2）
#
# 为什么需要它：`src/ui/{base,widgets,composite,editor}` 的分层如果只写在文档里，
# 三个月后必然出现「base 里去 include composite」这种反向依赖——而它不会导致编译失败
# （`GN.h` 把全部 UI 头按序包含，谁 include 谁都能编过），只会让分层编译和拆库永远做不成。
# 所以用脚本钉住方向。
#
# 四层（数字越小越底层，只许向下）：
#   U0 base/      纯类型与排版算法（eUI_TYPE/iUI_OBJECT/cSHARE_DATA/sUI_LEVEL、靠边与排版）
#   U1 widgets/   组/指针/场景 + 基础控件（含 8 个 .inc 片段）
#   U2 composite/ 复合控件（浏览器/树/输入/对话框/嵌套列表）+ 场景序列化
#   U2+ editor/   编辑器插件耦合（唯一 include GN_EdPlugin.h 的地方）
#
# 注意：本脚本只判「层内方向」。UI 对外依赖 GNg 2D 绘制栈是设计使然（UI 就是建在它上面），
# 不在这里判——那由 tests/lint/layers.sh 的 L5 口径管。
#
# 退出码：0 = 干净；1 = 有反向依赖；2 = SKIP（不在仓库根）
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 2
[ -d src/ui/base ] || { echo "[SKIP] 无 src/ui/base（UI 未分层）"; exit 2; }

level_of() {
    case "$1" in
        src/ui/base/*) echo 0 ;;
        src/ui/widgets/*) echo 1 ;;
        src/ui/composite/*) echo 2 ;;
        src/ui/editor/*) echo 3 ;;
        *) echo "" ;;
    esac
}

bad=0
echo "==== UI 四层依赖方向检查 ===="
for f in $(find src/ui -name '*.cpp' -o -name '*.h' -o -name '*.inc' | sort); do
    from=$(level_of "$f")
    [ -z "$from" ] && continue
    # 只解析双引号 include（系统头 / 第三方不判）
    grep -oE '#include "[A-Za-z0-9_/.]+\.(h|inc)"' "$f" 2>/dev/null | sed 's/#include "//; s/"//' |
    while read -r inc; do
        base=$(basename "$inc")
        target=$(find src/ui -name "$base" 2>/dev/null | head -1)
        [ -z "$target" ] && continue      # 非 UI 头（引擎/2D 栈），不判
        to=$(level_of "$target")
        [ -z "$to" ] && continue
        if [ "$to" -gt "$from" ]; then
            echo "  [反向] $f (U$from) → $base (U$to)"
            echo x >> /tmp/ui-layers-bad.txt
        fi
    done
done

# editor/ 独占唯一性：GN_EdPlugin.h 只许出现在 editor/ 下（层外零耦合）
for f in $(find src/ui -name '*.cpp' -o -name '*.h' | grep -v '/editor/' | sort); do
    if grep -q '#include "GN_EdPlugin.h"' "$f" 2>/dev/null; then
        echo "  [越界] $f 直接 include 编辑器插件头（应只在 src/ui/editor/）"
        echo x >> /tmp/ui-layers-bad.txt
    fi
done

# 绘制面分离（UI_REFACTOR_PLAN §4.2，2026-12-03 从约定升级为门禁）：
#   U0 base/ 禁绘制调用（ImageDraw/OutText/LineFrame2dDraw/ViewCur）——纯类型与排版算法；
#   全部 src/ui 禁 GN_Vk 直引——UI 只走 GNg 2D 公共面，不摸后端。
# 只判「使用」：剥掉 // 注释与 * / /* 开头的注释行；传递 include 带进声明不算违规。
strip_comments() { sed 's|//.*||' "$1" | grep -vE '^[[:space:]]*(\*|/\*)'; }
for f in $(find src/ui/base -name '*.cpp' -o -name '*.h' -o -name '*.inc' 2>/dev/null | sort); do
    hits=$(strip_comments "$f" | grep -nE '\b(ImageDraw|OutText|LineFrame2dDraw|ViewCur)\b')
    if [ -n "$hits" ]; then
        echo "  [U0绘制] $f 使用绘制面（U0 只算位置不画东西）："
        echo "$hits" | head -3 | sed 's/^/    /'
        echo x >> /tmp/ui-layers-bad.txt
    fi
done
for f in $(find src/ui -name '*.cpp' -o -name '*.h' -o -name '*.inc' | sort); do
    hits=$(strip_comments "$f" | grep -nE '\bGN_Vk[A-Za-z0-9_]*')
    if [ -n "$hits" ]; then
        echo "  [后端直引] $f 直引 GN_Vk（UI 只许走 GNg 2D 公共面）："
        echo "$hits" | head -3 | sed 's/^/    /'
        echo x >> /tmp/ui-layers-bad.txt
    fi
done

[ -f /tmp/ui-layers-bad.txt ] && { bad=1; rm -f /tmp/ui-layers-bad.txt; }
if [ "$bad" -eq 0 ]; then
    echo "  OK：U0→U1→U2→editor 单向，且插件耦合只在 editor/"
fi
echo "---- 反向依赖: $bad ----"
exit "$bad"
