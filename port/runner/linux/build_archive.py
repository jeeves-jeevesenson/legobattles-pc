"""Compile the v0.4.32 desktop runner without generating or shipping game banks."""

import argparse
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys

from anchors import Source
from assemble import assemble


def archive_target(cmake: Path, revision: str) -> None:
    """Keep the upstream runner source list, flags and support libraries."""
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise ValueError("Expected a full Git commit ID")
    config = Source(cmake)
    # BIOS and cartridge banks and the matching dispatch registry are all
    # provided together at final link time by the machine with the cartridge.
    start = "add_library(nds_banks STATIC"
    end = "# Build one registry translation unit"
    config.check(start)
    config.check(end)
    first = config.text.index(start)
    last = config.text.index(end, first)
    config.text = config.text[:first] + config.text[last:]
    config.replace('    "${TITLE_BANK_REGISTRY}"\n', "")
    config.replace("add_executable(nds_runner\n", "add_library(nds_runner STATIC\n")
    config.replace("Threads::Threads z nds_banks nds_support", "Threads::Threads z nds_support")
    # The build directory may itself be inside an unrelated checkout.
    config.replace('    NDS_RUNNER_BUILD_ID="${NDS_RUNNER_BUILD_ID}"',
                   f'    NDS_RUNNER_BUILD_ID="{revision[:12]}"')
    config.write()


def build(release: Path, imgui: Path, dest: Path, revision: str, jobs: int) -> None:
    dest.mkdir(mode=0o700, exist_ok=False)
    tree = dest / "tree"
    build_dir = dest / "build"
    shutil.copytree(release, tree)
    runner = tree / "runner"
    cmake = runner / "CMakeLists.txt"
    subprocess.run([sys.executable, Path(__file__).with_name("fix_release.py"),
                    cmake, imgui, runner / "src"], check=True)
    assemble(tree)
    archive_target(cmake, revision)
    if not (tree / "recompiler/third_party/toml.hpp").is_file():
        raise ValueError("Stage the release's toml.hpp locally before configuring")
    flags = ["-DCMAKE_C_COMPILER=clang", "-DCMAKE_CXX_COMPILER=clang++",
             "-DCMAKE_BUILD_TYPE=Release", "-DNDS_BOOTSTRAP_FIRMWARE=ON",
             f"-DLB_IMGUI_DIR={imgui}", "-DCMAKE_C_FLAGS=-march=x86-64-v2",
             "-DCMAKE_CXX_FLAGS=-march=x86-64-v2"]
    if shutil.which("ccache"):
        flags += ["-DCMAKE_C_COMPILER_LAUNCHER=ccache", "-DCMAKE_CXX_COMPILER_LAUNCHER=ccache"]
    subprocess.run(["cmake", "-S", runner, "-B", build_dir, "-G", "Ninja", *flags], check=True)
    subprocess.run(["cmake", "--build", build_dir, "--target", "nds_runner",
                    "--parallel", str(jobs)], check=True)
    output = dest / "artifacts"
    output.mkdir()
    for lib in ("libnds_runner.a", "libnds_support.a", "libnds_armv4t.a",
                "vendor/melonds/net/libslirp/libslirp.a"):
        shutil.copy2(build_dir / lib, output)
    (output / "REVISION").write_text(revision + "\n")
    hashes = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n"
              for p in sorted(output.iterdir())]
    (output / "SHA256SUMS").write_text("".join(hashes))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("release", type=Path)
    parser.add_argument("imgui", type=Path)
    parser.add_argument("output", type=Path, help="new directory outside release and imgui")
    parser.add_argument("revision")
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("Job count must be positive")
    if any(p.resolve() in args.output.resolve().parents for p in (args.release, args.imgui)):
        parser.error("Choose a separate output directory")
    build(args.release.resolve(), args.imgui.resolve(), args.output.resolve(),
          args.revision, args.jobs)
