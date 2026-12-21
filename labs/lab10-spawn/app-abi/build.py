from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab10-spawn/app-abi"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))
from pathlib import Path

import json

import subprocess

from workload_build import ARCH, ROOT, audit, image, rust_inputs

from json_output import save

HERE = Path(__file__).resolve().parent

KINDS = ("parent", "child", "stdio")

def command(argv, out):
    """保存实际命令与原始输出，直接报告编译失败。"""
    out.mkdir(parents=True, exist_ok=True)
    records = out / "commands.jsonl"
    index = len(records.read_text().splitlines()) if records.exists() else 0
    argv = [str(v) for v in argv]
    with (out / f"{index:02d}.stdout").open("xb") as stdout, (out / f"{index:02d}.stderr").open("xb") as stderr:
        process = subprocess.run(argv, stdin=subprocess.DEVNULL, stdout=stdout, stderr=stderr)
        code = process.returncode
    record = {"argv": argv, "exit_code": code}
    with records.open("a") as stream:
        stream.write(json.dumps(record) + "\n")
    if code:
        raise subprocess.CalledProcessError(code, argv)
    return (out / f"{index:02d}.stdout").read_text()

def symbol_check(elf, prefix, out, language, kind):
    defined = command([prefix + "nm", "--defined-only", elf], out)
    names = {line.split()[-1] for line in defined.splitlines() if line.split()}
    stem = "oslab_sys_" if language == "c" else "oslab_rust_sys_"
    needed = {"_start", stem + "exit", stem + "write"}
    if kind == "stdio":
        needed.add(stem + "read")
    if not needed <= names or command([prefix + "nm", "-u", elf], out).strip():
        raise ValueError(f"{elf}: public entry/syscall symbols missing or unresolved")

def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    if (out / "inputs.json").exists():
        raise ValueError("输出已有完整 inputs.json；用 judge --inputs 显式复用，不隐式重建")
    c = out / "c"
    lib = ROOT / "user/c/lib"
    includes = ["-I" + str(ROOT / "user/c/include"),
                *["-I" + str(p) for p in sorted(lib.glob("*/include"))]]
    flags = [*ARCH, "-std=c11", "-O2", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
             "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
             "-ffunction-sections", "-fdata-sections", "-fno-ident", "-g0", "-Wall", "-Wextra", "-Werror"]
    common_sources = [ROOT / "user/c/start.S", HERE / "c/anchor.c",
                      *[lib / f"app/src/{name}.c" for name in ("app_syscall", "file", "spawn", "string")],
                      lib / "mq/src/mq.c", lib / "syscall/src/syscall.c"]
    common = []
    for index, source in enumerate(common_sources):
        obj = c / f"common-{index}.o"
        command([prefix + "gcc", *flags, *includes, "-c", source, "-o", obj], c)
        common.append(obj)
    elves = {}
    for kind in KINDS:
        name = f"app-abi-c-{kind}"
        obj, elf = c / f"{name}.o", c / f"{name}.elf"
        command([prefix + "gcc", *flags, *includes, "-c", HERE / f"c/{kind}.c", "-o", obj], c)
        command([prefix + "gcc", *ARCH, "-nostdlib", "-nostartfiles", "-nodefaultlibs", "-static", "-no-pie",
                 "-Wl,-T," + str(ROOT / "user/c/linker.ld"), "-Wl,--build-id=none", "-Wl,--no-relax",
                 "-Wl,--fatal-warnings", "-Wl,--orphan-handling=error", "-Wl,--gc-sections",
                 "-o", elf, *common, obj], c)
        audit(elf)
        symbol_check(elf, prefix, c, "c", kind)
        elves[name] = elf
    rust = rust_inputs(HERE / "rust/Cargo.toml", [f"app-abi-rust-{k}" for k in KINDS],
                       out / "rust", prefix, features="rv64", linker=ROOT / "user/rust/linker.ld")
    for kind in KINDS:
        elf = rust[f"app-abi-rust-{kind}"]
        symbol_check(elf, prefix, out / "rust-static-checks", "rust", kind)
    elves.update(rust)
    images = {language: image(out / f"app-abi-{language}-parent.img",
                             {f"app-abi-{language}-{k}": elves[f"app-abi-{language}-{k}"] for k in ("parent", "child")})
              for language in ("c", "rust")}
    result = {"schema_version": 1, "producer": "normal-app-abi-six-role-build", "runtime": "NOT_RUN",
              "source": str(ROOT), "elves": {k: str(v.resolve()) for k, v in elves.items()},
              "parent_images": {k: str(v.resolve()) for k, v in images.items()}}
    sys.path.insert(0,str(HERE.parent/"common"))
    import app_case_build
    result.update(app_case_build.build("app-abi",out,prefix,elves,images))
    save(out / "inputs.json", result)
    return result
