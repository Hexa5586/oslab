"""把两个程序的同址数据和不含系统调用的循环一起打进实验十一的磁盘。"""
import importlib.util
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "labs/tools"))

from course_catalog import scenario
from json_output import save
from workload_build import applications, c_input, image, rust_inputs

spec = importlib.util.spec_from_file_location("course_concurrent_build", HERE.parent / "common/build.py")
common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(common)


def check_programs(prefix, c, rust, probe_va):
    for elf in [c, rust]:
        symbols = subprocess.check_output([prefix + "nm", "-g", "-S", "--defined-only", elf], text=True)
        probe = next(line.split() for line in symbols.splitlines()
                     if line.endswith(" CONCURRENT_ISOLATION_PROBE"))
        if int(probe[0], 16) != probe_va or int(probe[1], 16) != 5 * 8:
            raise ValueError(f"{elf.name} 应在 {probe_va:#x} 放置 5 个 64 位字")

    loop = subprocess.check_output(
        [prefix + "objdump", "-d", "--disassemble=concurrent_pure_compute", c], text=True
    )
    if "<concurrent_pure_compute>:" not in loop or "rdtime" not in loop:
        raise ValueError("没有找到计数循环或检查超时的 rdtime")
    if re.search(r"\b(ecall|jal|jalr|call|tail)\b", loop):
        raise ValueError("计数循环中不允许系统调用或函数调用")


def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    apps = applications(out / "apps", prefix)
    apps["shell"], address = common.shell(out / "shell", prefix)
    linker = HERE / "concurrent-linker.ld"
    c = c_input(HERE / "coordinator.c", "concurrent-run", out / "c", prefix, linker=linker)
    rust = rust_inputs(HERE / "rust/Cargo.toml", ["concurrent-actor"],
                       out / "rust", prefix, linker=linker)["concurrent-actor"]
    probe = scenario(HERE)["workload"]["isolation_va"]
    check_programs(prefix, c, rust, int(probe, 0))
    path = image(out / "ramdisk.img", {**apps, "concurrent-run": c, "concurrent-actor": rust})
    (out / "scenario.h").write_text(
        f"#define IMAGE_BYTES {path.stat().st_size}\n#define SHELL_RESULT_VA {address}ULL\n"
    )
    obj = common.driver(HERE / "driver.c", out, prefix)
    save(out / "inputs.json", {
        "runtime": "NOT_RUN", "image": str(path), "probe_va": probe,
        "support_objects": [str(obj)],
        "entry_symbols": [
            "oslab_judge_lab_11_group_concurrency_testcase",
            "oslab_judge_lab_11_case_scheduler_concurrent_isolation_testcase",
        ],
    })
    return path
