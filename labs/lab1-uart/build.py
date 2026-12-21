from __future__ import annotations
from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[2]
GROUP=ROOT/"labs/lab1-uart"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))

import json

from pathlib import Path

import shutil

import subprocess

HERE = Path(__file__).resolve().parent

def build(output: Path, prefix: str) -> Path:
    compiler = shutil.which(prefix + "gcc")
    if compiler is None:
        raise FileNotFoundError(f"未找到课程 RV64 编译器：{prefix}gcc")
    output.mkdir(parents=True, exist_ok=True)
    source, obj = HERE / "workload.c", output / "uart-workload.o"
    command = [compiler, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
               "-fno-pic", "-fno-pie", "-fno-stack-protector", "-fno-ident",
               "-mcmodel=medany", "-mno-relax", "-march=rv64imac_zicsr", "-mabi=lp64",
               "-Wall", "-Wextra", "-Werror", "-c", str(source), "-o", str(obj)]
    recipe = output / "build.argv.json"
    if (obj.is_file() and recipe.is_file() and obj.stat().st_mtime_ns >= max(source.stat().st_mtime_ns, source.with_name("workload.h").stat().st_mtime_ns)
            and json.loads(recipe.read_text()) == command):
        return obj
    recipe.write_text(json.dumps(command, indent=2) + "\n")
    child = subprocess.run(command, capture_output=True, timeout=120)
    (output / "build.stdout").write_bytes(child.stdout)
    (output / "build.stderr").write_bytes(child.stderr)
    (output / "build.exit.json").write_text(json.dumps({"returncode": child.returncode}) + "\n")
    if child.returncode:
        raise RuntimeError(f"UART workload 编译失败：{output / 'build.stderr'}")
    (output / "artifact.json").write_text(json.dumps({"object": str(obj),
        "entry": "oslab_judge_lab_1_testcase", "required_hooks": ["oslab_uart_put",
        "oslab_uart_try_get", "oslab_uart_flush"], "runtime": "NOT_RUN"}, indent=2) + "\n")
    return obj
