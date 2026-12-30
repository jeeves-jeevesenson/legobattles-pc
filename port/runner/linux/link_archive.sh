#!/usr/bin/env bash
# Link only on the machine holding the original desktop build.
set -euo pipefail
umask 077
if (( $# != 3 )); then
    echo "Usage: $0 <artifacts> <local v0.4.32 CMake build> <new candidate directory>" >&2
    exit 2
fi
root=$(cd "$(dirname "$0")/../../.." && pwd)
artifacts=$(realpath -e -- "$1")
local_build=$(realpath -e -- "$2")
registry="$local_build/CMakeFiles/nds_runner.dir/title_bank_registry.cpp.o"
libs=(libnds_runner.a libnds_support.a libnds_armv4t.a libslirp.a)
(
    cd "$artifacts"
    sha256sum REVISION "${libs[@]}" | LC_ALL=C sort -k2 | cmp - SHA256SUMS
)
revision=$(cat "$artifacts/REVISION")
[[ $revision =~ ^[0-9a-f]{40}$ ]] || { echo "Invalid build revision" >&2; exit 1; }
git -C "$root" cat-file -e "$revision:port/game.toml"
if ! grep -qxF 'NDS_BOOTSTRAP_FIRMWARE:BOOL=ON' "$local_build/CMakeCache.txt" ||
   ! grep -qxF 'NDS_TITLE_ROM_SHA1:STRING=da60469bd143eb8f47ecf0d7951181b4783c91b4' "$local_build/CMakeCache.txt" ||
   [[ ! -s "$registry" || ! -s "$local_build/libnds_banks.a" ]]; then
    echo "Expected a complete local European desktop build with bootstrap firmware" >&2
    exit 1
fi
deps=$(pkg-config --libs sdl2 soundtouch zlib)
read -ra flags <<< "$deps"
mkdir -m 700 -- "$3"
output=$(realpath -e -- "$3")
clang++ -O3 -DNDEBUG -o "$output/LegoBattles" \
    -Wl,--whole-archive "$artifacts/libnds_runner.a" -Wl,--no-whole-archive \
    "$registry" -Wl,--start-group "$local_build/libnds_banks.a" \
    "$artifacts/libnds_support.a" "$artifacts/libnds_armv4t.a" \
    "$artifacts/libslirp.a" -Wl,--end-group "${flags[@]}" -pthread -ldl
git -C "$root" show "$revision:port/game.toml" > "$output/game.toml"
printf '0.4.32\n' > "$output/version.txt"
cp "$artifacts/REVISION" "$output/"
(cd "$output" && sha256sum REVISION LegoBattles game.toml version.txt > SHA256SUMS)
echo "Linked $output/LegoBattles"
