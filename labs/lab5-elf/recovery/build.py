"""为实验五准备装载失败、同一程序反复启动和代码页重用的输入。"""
import json
import os
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path[:0] = [str(ROOT / "labs/tools"), str(ROOT / "labs/support/judge/host"), str(HERE), str(ROOT)]

from course_catalog import catalog, descriptor, load
from elf_inputs import positive, recovery
from json_output import save
from workload_build import ARCH, run


def write_cases(out, rows):
    # 把用例名映射到表下标。调整登记顺序不应改变驱动选择的实验。
    table = [
        "struct recovery_case { const char *id, *name; };",
        "static const struct recovery_case cases[] = {",
    ]
    constants = []
    functions = []
    calls = []
    for i, row in enumerate(rows):
        key = re.sub("[^A-Za-z0-9_]", "_", row["id"]).upper()
        constants.append(f"  {key} = {i},")
        table.append(f'  {{{json.dumps(row["id"])}, {json.dumps(row["name"], ensure_ascii=False)}}},')

        # 连续装入三次的用例只有 default。其余用例另有各自的 C 和 Rust 入口。
        entry = row["entry"]
        variants = row.get("variant_entry_symbols", {})
        body = []
        for variant in row["variants"]:
            steps = [f'  run_case({key}, "{variant}", "{phase}");'
                     for phase in row["phases"]]
            if variant in variants:
                name = variants[variant]
                functions.extend([f"void {name}(void) {{", *steps, "}"])
                body.append(f"  {name}();")
            else:
                body.extend(steps)
        functions.extend([f"void {entry}(void) {{", *body, "}"])
        calls.append(f"  {entry}();")
    group = descriptor(HERE)["entry"]
    functions.extend([f"void {group}(void) {{", *calls, "}"])
    (out / "cases.h").write_text("\n".join([*table, "};", "enum {", *constants, "};", ""]))
    (out / "entries.inc").write_text("\n".join(functions) + "\n")


def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    programs = positive(out / "positive", prefix)
    variants = recovery(out / "variants", prefix)
    write_cases(out, catalog(HERE))

    c = out / "elf-recovery.o"
    rust = out / "elf-recycle-rust.o"
    run([
        prefix + "gcc", *ARCH, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
        "-fno-pic", "-fno-pie", "-fno-stack-protector", "-ffunction-sections", "-fdata-sections",
        "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "kernel/c-kernel/include"),
        "-I" + str(out), "-c", HERE / "driver.c", "-o", c,
    ], out)

    platform = load()["platform"]
    pages = (platform["ram_end"] - platform["free_start"]) // platform["page_size"]
    layout = out / "recycle-layout.rs"
    layout.write_text(f"const INVENTORY_PAGES: usize = {pages};\n")
    run([
        "rustup", "run", "nightly-2026-09-01", "rustc", "--edition=2024", "--crate-type=lib",
        "--emit=obj", "--target=riscv64imac-unknown-none-elf", "-Copt-level=2",
        "-Cpanic=abort", "-Crelocation-model=static", "-Ccode-model=medium",
        HERE / "input/recycle.rs", "-o", rust,
    ], out, env={**os.environ, "OSLAB_RECYCLE_LAYOUT_RS": str(layout.resolve())})
    save(out / "inputs.json", {
        "runtime": "NOT_RUN",
        "files": {k: str(v) for k, v in programs.items()},
        "elves": {k: str(v) for k, v in variants.items()},
        "support_objects": [str(c), str(rust)],
        "entry_symbols": [descriptor(HERE)["entry"]],
    })
    return programs
