"""Stage one private Linux desktop test run without launching the game."""

import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def stage(build: Path, output: Path, profile: Path, running_pid=None) -> dict:
    # Settings live beside the executable. A launcher symlink would let the
    # runner resolve the original installation and write into its directory.
    binary = build / "LegoBattles"
    config = build / "game.toml"
    if not binary.is_file() or not os.access(binary, os.X_OK) or not config.is_file():
        raise ValueError("Expected an executable LegoBattles and game.toml")
    if not profile.is_file() or profile.stat().st_size != 512:
        raise ValueError("Expected a 512-byte European campaign snapshot")
    saved = profile.read_bytes()
    if len(saved) != 512:
        raise ValueError("Snapshot changed size while reading")

    # Do not silently attribute an old binary to the current Git checkout.
    receipt = {}
    if running_pid is not None:
        receipt["running_sha256"] = digest(Path("/proc") / str(int(running_pid)) / "exe")
    output.mkdir(mode=0o700, exist_ok=False)
    try:
        for directory in ("saves", "logs", "mods"):
            (output / directory).mkdir()
        for source in (binary, config):
            target = output / source.name
            shutil.copyfile(source, target)
            target.chmod(0o700 if source == binary else 0o600)
            receipt[source.name + "_sha256"] = digest(target)
        version = build / "version.txt"
        if version.is_file():
            receipt["base_version"] = version.read_text(encoding="utf-8").strip()
        (output / "saves" / "LEGO Battles.sav").write_bytes(saved)
        if profile.read_bytes() != saved:
            raise ValueError("Snapshot changed during staging")
        (output / "run.json").write_text(
            json.dumps(receipt, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
    except BaseException:
        shutil.rmtree(output)
        raise
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path, help="packaged desktop build directory")
    parser.add_argument("output", type=Path, help="new directory outside the repository")
    parser.add_argument("--snapshot", required=True, type=Path, help="offline .sav backup")
    parser.add_argument("--running-pid", type=int, help="also fingerprint this running executable")
    args = parser.parse_args()
    if Path(__file__).resolve().parents[3] in args.output.resolve().parents:
        parser.error("Choose an output directory outside this checkout")
    try:
        receipt = stage(args.build, args.output, args.snapshot, args.running_pid)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(receipt, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
