#!/system/bin/sh
# 骨骼推导离线单测：从 core.cpp 抽取 DerivePose / AlignToCenter，
# 用合成骨架（站姿 / 转身 / 跑姿 / 整体偏高半身）跑断言。
# 不依赖驱动、窗口、Vulkan；只需要 clang++。
#
# 用法（在 jni 目录）：sh tests/run_bone_pose_check.sh
set -e
cd "$(dirname "$0")/.."

start=$(awk '/enum class PickMode/{print NR-3; exit}' src/core.cpp)
end=$(awk '/void BuildPose/{print NR-2; exit}' src/core.cpp)
out="${TMPDIR:-/data/local/tmp}/bone_pose_check_bin"

{
    echo '#include "types.h"'
    echo '#include "bone.h"'
    echo '#include <cstdio>'
    echo '#include <cmath>'
    echo '#include <vector>'
    echo ''
    echo 'namespace Skeleton {'
    sed -n "${start},${end}p" src/core.cpp
    echo '}  // namespace Skeleton'
    sed -n '/^static void dump/,$p' tests/bone_pose_check.cpp
} > tests/bone_pose_check_gen.cpp

clang++ -std=c++17 -I include -I include/paradise tests/bone_pose_check_gen.cpp -o "$out"
"$out"
