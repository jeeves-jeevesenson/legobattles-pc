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
python3 "$tests/test_menu_limit.py"
python3 "$tests/test_trace_summary.py"
python3 "$tests/test_compositor.py" "$release"
python3 "$tests/test_stop_flag.py" "$release"
python3 "$tests/test_dispatch.py" "$release"

read -ra soundtouch <<< "$(pkg-config --cflags --libs soundtouch)"
read -ra headers <<< "$(pkg-config --cflags sdl2 soundtouch)"
flags=(-std=c++20 -O1 -Wall -Wextra -I"$runner/src")
"$CXX" "${flags[@]}" "$tests/test_audio.cpp" "${soundtouch[@]}" -o "$tmp/audio"
"$tmp/audio"
"$CXX" "${flags[@]}" "$tests/test_motion.cpp" -o "$tmp/motion"
"$tmp/motion"
"$CXX" "${flags[@]}" "$tests/test_tracker.cpp" -o "$tmp/tracker"
"$tmp/tracker"
"$CXX" "${flags[@]}" "$tests/test_smooth.cpp" -o "$tmp/smooth"
"$tmp/smooth"
"$CXX" "${flags[@]}" "$tests/test_steps.cpp" -o "$tmp/steps"
"$tmp/steps"
"$CXX" "${flags[@]}" "$tests/test_held.cpp" -o "$tmp/held"
"$tmp/held"
"$CXX" "${flags[@]}" "$tests/test_hud_anchor.cpp" -o "$tmp/hud_anchor"
"$tmp/hud_anchor"
if "$tmp/hud_anchor" earlier >/dev/null 2>&1; then
    echo "test_hud_anchor does not notice the earlier rule" >&2
    exit 1
fi

read -ra sdl <<< "$(pkg-config --cflags --libs sdl2)"
"$CXX" "${flags[@]}" "$tests/check-cinema.cpp" "${sdl[@]}" -o "$tmp/cinema"

"$CXX" "${flags[@]}" "$tests/test_refresh.cpp" "${sdl[@]}" -o "$tmp/refresh"
"$tmp/refresh"
"$tmp/cinema"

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

sed -n '/^extern "C" int lb_rules2_live(void) {/,/^}/p' "$runner/src/lb_patches.cpp" > "$tmp/rules2_live.inc"
"$CXX" "${flags[@]}" "${headers[@]}" -I"$tmp" "$tests/test_select_more.cpp" -o "$tmp/select-more"
"$tmp/select-more"

# Movement on small synthetic maps. With an argument each program runs the
# earlier rule, which has to fail: a check that cannot fail proves nothing.
for name in group_targets unit_routes; do
    "$CXX" "${flags[@]}" -I"$tests" -I"$tmp" "$tests/test_$name.cpp" -o "$tmp/$name" &
done
wait
for name in group_targets unit_routes; do
    "$tmp/$name" 2> "$tmp/$name.log" || { cat "$tmp/$name.log" >&2; exit 1; }
    # Its last line has to count the failures: a crash proves nothing either.
    last=$("$tmp/$name" earlier 2> /dev/null | tail -n 1 || true)
    if [[ ! $last =~ ^[1-9][0-9]*\ failed$ ]]; then
        echo "test_$name does not notice the earlier movement: $last" >&2
        exit 1
    fi
done

# Compile the actual hooked translation units without linking generated banks.
cp -R "$release" "$tmp/tree"
python3 "$runner/linux/assemble.py" "$tmp/tree"
cd "$tmp/tree"
grep -q '#include "lb_steps.inc"' runner/src/frontend.cpp
grep -q 'lb_steps\.wait_to(' runner/src/frontend.cpp
grep -q 'lb_top_titled(' runner/src/frontend.cpp
compile=(
    -std=c++20 -fsyntax-only -DNDS_HAVE_SDL2=1 -DNDS_BOOTSTRAP_FIRMWARE=1
    -DNDS_HAVE_COMPUTE_RENDERER=1 '-DMELONDS_GL_HEADER="glad/glad.h"'
    '-DNDS_RUNNER_BUILD_ID="syntax-check"'
    -I"$imgui" -I"$imgui/backends" -Irunner/src/melonds_compute
    -Irunner/src -Irunner/vendor/melonds -Irecompiler/armv4t
    -Irecompiler/support -Ivendor/freebios -isystem recompiler/third_party
    -isystem runner/vendor/melonds/net/libslirp/src
)
# Two rows side by side, about equally long. Both are waited for by name, so
# neither can be missed.
check_units() {
    local src out
    for src in "$@"; do
        out=$("$CXX" "${compile[@]}" "${headers[@]}" -DLB_LINUX_DESKTOP=1 "runner/$src" 2>&1) || {
            printf 'Failed %s\n%s\n' "$src" "$out" >&2
            return 1
        }
        printf 'Checked %s\n' "$src"
        if [[ -n $out ]]; then printf '%s\n' "$out"; fi
    done
}
check_units src/{lb_patches,main,gpu2d,lb_visuals,lb_demo,runtime_arm}.cpp vendor/melonds/GPU3D_Soft.cpp &
first=$!
check_units src/{lb_overlay,frontend,lb_widemap,debug_server,tier3,lb_hud}.cpp &
second=$!
status=0
wait "$first" || status=1
wait "$second" || status=1
exit "$status"
