#!/usr/bin/env python3
"""Build and validate the production base ramdisk from an explicit manifest."""

from __future__ import annotations

import argparse
import lzma
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tomllib

from tools.minifs import Capacity
from tools.minifs.mkfs import main as mkfs


ROOT = Path(__file__).resolve().parents[2]
MANIFEST = ROOT / "tools/minifs/manifests/base-production.toml"
ROM_ARCHIVE = ROOT / "user/mgba/assets/pokemon-phantom.gba.xz"
# 这几份 ELF 同时也是可独立装入的教学资源。其余命令只放进 MiniFS。
STANDALONE = ("shell", "editor", "cat", "rm", "mgba")
COMMANDS = ("echo", "touch", "cp", "wc", "hexdump", "grep", "head", "calc", "ls", "stat", "mv")
EXPECTED_NAMES = (*STANDALONE, "pokemon.gba", "pokemon.sav", *COMMANDS)


def run(argv: list[str], *, env: dict[str, str]) -> None:
    subprocess.run(argv, cwd=ROOT, env=env, check=True)


def build(output: Path) -> None:
    output = output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    manifest = tomllib.loads(MANIFEST.read_text(encoding="utf-8"))
    capacity = Capacity(manifest["entry_count"], manifest["slot_size"], tuple(manifest["slot_sizes"]))
    names = tuple(item["name"] for item in manifest["files"])
    if names != EXPECTED_NAMES:
        raise ValueError("base manifest must contain the normal applications, ROM, save and commands")
    slots = {item["name"]: item.get("slot", index)
             for index, item in enumerate(manifest["files"])}

    env = {**os.environ, "PYTHONDONTWRITEBYTECODE": "1", "PYTHONNOUSERSITE": "1",
           "PYTHONUTF8": "1", "LC_ALL": "C", "TZ": "UTC", "CARGO_NET_OFFLINE": "true",
           "PYTHONPATH": str(ROOT)}
    # 正常资源生产直接消费用户工程的构建入口。维护者 ELF 审计与
    # 历史生成检查不再是学生构建镜像必须调用的前置。
    for language, apps in (("c", ("shell", "cat", *COMMANDS)), ("rust", ("editor", "rm"))):
        for name in apps:
            run(["make", "-C", str(ROOT / "user" / language / "apps" / name),
                 "all", f"BUILD_DIR={output / name}"], env=env)
    run(["make", "-C", str(ROOT / "user/mgba"), "all", f"BUILD_DIR={output / 'mgba'}"], env=env)
    with lzma.open(ROM_ARCHIVE, "rb") as source:
        rom = source.read(capacity.sizes[slots["pokemon.gba"]] + 1)
    if not 0 < len(rom) <= capacity.sizes[slots["pokemon.gba"]]:
        raise ValueError("Pokemon ROM does not fit the dedicated slot")
    (output / "pokemon.gba").write_bytes(rom)
    (output / "pokemon.sav").write_bytes(b"\xff" * capacity.sizes[slots["pokemon.sav"]])
    staged_manifest = output / "base-production.toml"
    shutil.copyfile(MANIFEST, staged_manifest)

    # mkfs derives table alignment, slot offsets and exact image length from the
    # manifest. It validates all inputs before atomically replacing the image.
    image_path = output / "ramdisk.img"
    if mkfs(["--manifest", str(staged_manifest), "--output", str(image_path)]):
        raise ValueError("could not create production ramdisk")
    print(f"OSLAB BASE RAMDISK BUILT image={image_path} files={','.join(names)} "
          f"free_entries={capacity.entry_count - len(names)} bytes={image_path.stat().st_size}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path("build/base-ramdisk"))
    parser.add_argument("--publish-course", action="store_true", help="更新课程固定正常资源")
    args = parser.parse_args()
    try:
        build(args.output)
        if args.publish_course:
            destination = ROOT / "labs/support/teaching/artifacts"
            destination.mkdir(parents=True, exist_ok=True)
            for name in STANDALONE:
                shutil.copyfile(args.output / name / (name + ".elf"), destination / (name + ".elf"))
            shutil.copyfile(args.output / "ramdisk.img", destination / "ramdisk.img")
    except (KeyError, ValueError, OSError, lzma.LZMAError, subprocess.CalledProcessError) as error:
        print(f"OSLAB BASE RAMDISK BUILD FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
