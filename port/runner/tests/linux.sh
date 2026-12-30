#!/usr/bin/env bash
# Exercise the opt-in desktop path without a cartridge, firmware or display.
set -euo pipefail

if (( $# != 2 )); then
    echo "Usage: $0 <unpacked v0.4.32 runner source> <pinned ImGui checkout>" >&2
    exit 2
fi

root=$(cd "$(dirname "$0")/../../.." && pwd)
release=$(cd "$1" && pwd)
imgui=$(cd "$2" && pwd)
runner="$root/port/runner"
tests="$runner/tests"
export CXX="${CXX:-clang++}"
tmp=$(mktemp -d)
trap 'rm -r -- "$tmp"' EXIT

bash -n "$root/port/build-linux.sh"
python3 "$tests/test_stage_run.py"
python3 "$tests/test_trace_summary.py"
python3 "$tests/test_compositor.py" "$release"

read -ra soundtouch <<< "$(pkg-config --cflags --libs soundtouch)"
read -ra headers <<< "$(pkg-config --cflags sdl2 soundtouch)"
flags=(-std=c++20 -O1 -Wall -Wextra -I"$runner/src")
"$CXX" "${flags[@]}" "$tests/test_audio.cpp" "${soundtouch[@]}" -o "$tmp/audio"
"$tmp/audio"
"$CXX" "${flags[@]}" "$tests/test_motion.cpp" -o "$tmp/motion"
"$tmp/motion"
"$CXX" "${flags[@]}" "$tests/test_smooth.cpp" -o "$tmp/smooth"
"$tmp/smooth"
"$CXX" "${flags[@]}" "$tests/test_steps.cpp" -o "$tmp/steps"
"$tmp/steps"
"$CXX" "${flags[@]}" "$tests/test_held.cpp" -o "$tmp/held"
"$tmp/held"

"$CXX" "${flags[@]}" -pthread "$tests/test_frame_trace.cpp" -o "$tmp/trace"
mkdir "$tmp/capture"
(cd "$tmp/capture" && "$tmp/trace")

"$CXX" "${flags[@]}" "$tests/test_display.cpp" -o "$tmp/display"
mkdir "$tmp/layout"
(cd "$tmp/layout" && "$tmp/display")

# Exercise the actual group-order factory against a synthetic guest map.
sed -n '/^constexpr uint32_t kMoveFactory = /,/^void smart_move_factory_override(/{ /^void smart_move_factory_override(/!p; }' \
    "$runner/src/lb_patches.cpp" > "$tmp/group_hook.inc"
"$CXX" "${flags[@]}" -I"$tmp" "$tests/test_group_orders.cpp" -o "$tmp/group-orders"
"$tmp/group-orders" 2> "$tmp/orders.log" || { cat "$tmp/orders.log" >&2; exit 1; }

# Compile the actual hooked translation units without linking generated banks.
cp -R "$release" "$tmp/tree"
python3 "$runner/linux/assemble.py" "$tmp/tree"
cd "$tmp/tree"
grep -q '#include "lb_steps.inc"' runner/src/frontend.cpp
grep -q 'lb_steps\.wait_to(' runner/src/frontend.cpp
compile=(
    -std=c++20 -fsyntax-only -DNDS_HAVE_SDL2=1 -DNDS_BOOTSTRAP_FIRMWARE=1
    -DNDS_HAVE_COMPUTE_RENDERER=1 '-DMELONDS_GL_HEADER="glad/glad.h"'
    '-DNDS_RUNNER_BUILD_ID="syntax-check"'
    -I"$imgui" -I"$imgui/backends" -Irunner/src/melonds_compute
    -Irunner/src -Irunner/vendor/melonds -Irecompiler/armv4t
    -Irecompiler/support -Ivendor/freebios -isystem recompiler/third_party
    -isystem runner/vendor/melonds/net/libslirp/src
)
for src in src/{main,debug_server,frontend,gpu2d,tier3,lb_visuals,lb_hud,lb_widemap,lb_overlay,lb_patches}.cpp \
           vendor/melonds/GPU3D_Soft.cpp; do
    echo "Checking $src"
    "$CXX" "${compile[@]}" "${headers[@]}" -DLB_LINUX_DESKTOP=1 "runner/$src"
done
