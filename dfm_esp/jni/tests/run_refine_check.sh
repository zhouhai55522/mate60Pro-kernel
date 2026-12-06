#!/system/bin/sh
# 骨架 -> 角色框的离线单测。抽取两段生产代码:
#   Skeleton::FitBonesToCapsule  骨架整体缩放/平移到胶囊框
#   Player::RefineFromBones      骨骼包围盒 -> 实体中心/身高
# 不依赖驱动、窗口、Vulkan; 只需要 clang++。
#
# 用法（在 jni 目录）：sh tests/run_refine_check.sh
set -e
cd "$(dirname "$0")/.."

fit_start=$(awk '/void FitBonesToCapsule/{print NR; exit}' src/core.cpp)
fit_end=$(awk '/void FitBonesToCapsule/{flag=1} flag && /^    }/{print NR; exit}' src/core.cpp)
ref_start=$(awk '/骨骼世界包围盒 -> 实体中心/{print NR; exit}' src/core.cpp)
ref_end=$(awk '/bool RefineFromBones/{flag=1} flag && /^    }/{print NR; exit}' src/core.cpp)
out="${TMPDIR:-/data/local/tmp}/refine_check_bin"

{
    echo '#include "bone.h"'
    echo '#include "player.h"'
    echo '#include "types.h"'
    echo '#include <algorithm>'
    echo '#include <cmath>'
    echo '#include <cstdio>'
    echo '#include <vector>'
    echo ''
    echo 'namespace Skeleton {'
    sed -n "${fit_start},${fit_end}p" src/core.cpp
    echo '}  // namespace Skeleton'
    echo 'namespace Player {'
    sed -n "${ref_start},${ref_end}p" src/core.cpp
    echo '}  // namespace Player'
    sed -n '/^namespace {/,$p' tests/refine_check.cpp
} > tests/refine_check_gen.cpp

clang++ -std=c++17 -I include -I include/paradise -include cstdint \
    tests/refine_check_gen.cpp -o "$out"
"$out"
