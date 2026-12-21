"""编译公开真实用户输入；仅复用已提供的用户ABI库与普通应用。"""
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from elf_check import inspect_elf
from json_output import save
from tools.minifs import Capacity, parse_image
from tools.minifs.mkfs import InputFile, MkfsPlan, build_image
ARCH = ["-march=rv64imac_zicsr_zifencei", "-mabi=lp64", "-mcmodel=medany", "-mno-relax"]

def run(command, out: Path, *, env=None, cwd=None):
    out.mkdir(parents=True, exist_ok=True)
    with (out / "commands.jsonl").open("a") as stream:
        stream.write(json.dumps([str(a) for a in command])+"\n")
    subprocess.run([str(a) for a in command], env=env, cwd=cwd, check=True)

def audit(elf: Path):
    result = inspect_elf(elf.read_bytes())
    if not result.ok:
        raise ValueError(f"{elf}: {result.code}: {result.message}")

def c_input(source: Path, name: str, out: Path, prefix: str, *, defines=(), linker=None, start=True):
    out.mkdir(parents=True, exist_ok=True)
    lib = ROOT / "user/c/lib"
    sources = ([ROOT / "user/c/start.S"] if start else []) + [source]
    if source.suffix != ".S":
        sources += [lib / "app/src/app_syscall.c", lib / "app/src/file.c", lib / "app/src/spawn.c",
                    lib / "app/src/string.c", lib / "syscall/src/syscall.c", lib / "mq/src/mq.c"]
    objects=[]
    for index, item in enumerate(sources):
        obj = out / f"{name}-{index}.o"
        flags = [*ARCH, "-O2", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
                 "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
                 "-ffunction-sections", "-fdata-sections", "-fno-ident", "-g0", "-Wall", "-Wextra", "-Werror"]
        includes = ["-I"+str(ROOT / "user/c/include"), *["-I"+str(p) for p in lib.glob("*/include")]]
        run([prefix+"gcc", *flags, *includes, *defines, "-c", item, "-o", obj], out)
        objects.append(obj)
    # Raw trap inputs carry their own entry and required ELF sections; GC would
    # discard the deliberate data/rodata inputs and produce empty LOAD segments.
    elf=out/f"{name}.elf"
    run([prefix+"gcc", *ARCH, "-nostdlib", "-nostartfiles", "-nodefaultlibs", "-static", "-no-pie",
         "-Wl,--build-id=none", "-Wl,--no-relax", *(["-Wl,--gc-sections"] if start else []), "-Wl,--fatal-warnings",
         "-Wl,-T,"+str(linker or ROOT / "labs/tools/user-input.ld"), "-o", elf, *objects],out)
    audit(elf)
    return elf

def rust_inputs(manifest: Path, names: list[str], out: Path, prefix: str, *, features=None, env_extra=None, linker=None):
    out.mkdir(parents=True, exist_ok=True)
    target="riscv64imac-unknown-none-elf"
    rustc=["rustup","run","nightly-2026-09-01","rustc"]
    sysroot=Path(subprocess.check_output([*rustc,"--print","sysroot"],text=True).strip())
    version=subprocess.check_output([*rustc,"--version","--verbose"],text=True)
    host=next(line.split(": ",1)[1] for line in version.splitlines() if line.startswith("host: "))
    linker_bin=sysroot/"lib/rustlib"/host/"bin/rust-lld"
    flags=["-C", "linker="+str(linker_bin), "-C", "link-arg=-T"+str(linker or ROOT/"user/rust/linker.ld"),
           "-C", "link-arg=-zmax-page-size=4096", "-C", "link-arg=--build-id=none",
           "-C", "link-arg=--no-relax", "-C", "relocation-model=static"]
    env={**os.environ,"CARGO_TARGET_DIR":str(out/"target"),"CARGO_ENCODED_RUSTFLAGS":"\x1f".join(flags),
         "CARGO_NET_OFFLINE":"true",**(env_extra or {})}
    cmd=["rustup","run","nightly-2026-09-01","cargo","build","--manifest-path",manifest,
         "--bins","--release","--target",target,"--offline"]
    if features:cmd += ["--features",features]
    run(cmd,out,env=env)
    result={}
    for name in names:
        elf=out/(name+".elf")
        shutil.copy2(out/"target"/target/"release"/name,elf)
        audit(elf);result[name]=elf
    return result

def image(path: Path, files: dict[str, bytes | Path]):
    profile=__import__("course_catalog").load()["minifs_fixture"]
    capacity=Capacity(profile["entry_count"],profile["slot_size"])
    inputs=tuple(InputFile(name.encode(),data.read_bytes() if isinstance(data,Path) else data) for name,data in files.items())
    raw=build_image(MkfsPlan(capacity,inputs));path.write_bytes(raw)
    parsed=parse_image(raw,capacity=capacity)
    if [r.text_name for r in parsed.records] != list(files):raise ValueError("镜像文件顺序与输入不一致")
    return path

def applications(out: Path, prefix: str):
    # Only ordinary public user application builds; KERNEL is never an output.
    out.mkdir(parents=True,exist_ok=True)
    run(["make","-C",ROOT/"user/c","all",f"BUILD_DIR={out/'c'}",f"RISCV_PREFIX={prefix}"],out)
    run(["make","-C",ROOT/"user/rust","all",f"BUILD_DIR={out/'rust'}"],out)
    result={"shell":out/"c/shell/shell.elf","editor":out/"rust/editor.elf",
            "cat":out/"c/cat/cat.elf","rm":out/"rust/rm.elf"}
    for elf in result.values():audit(elf)
    return result
