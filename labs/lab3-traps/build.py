"""Build the six U-mode programs and two stand-alone syscall examples."""
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent

ROOT = HERE.parents[1]

ARCH = ["-march=rv64imac_zicsr_zifencei", "-mabi=lp64", "-mcmodel=medany", "-mno-relax"]

ROLES = {
    "registers": "oslab_trap_registers",
    "next": "oslab_trap_next",
    "fault": "oslab_trap_fault",
    "unknown": "oslab_trap_unknown",
    "continuous": "oslab_trap_continuous",
    "timer": "oslab_trap_timer_spin",
}

RUST = ["rustup", "run", "nightly-2026-09-01", "rustc"]

def save(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n")

def command(argv, out):
    """保存编译器原始输出，并直接报告失败命令。"""
    argv = [str(x) for x in argv]
    index = len(list(out.glob("command-*.json")))
    path = out / f"command-{index:02d}.json"
    with (out / f"command-{index:02d}.stdout").open("wb") as stdout, (out / f"command-{index:02d}.stderr").open("wb") as stderr:
        process = subprocess.run(argv, cwd=ROOT, stdout=stdout, stderr=stderr)
    save(path, {"argv": argv, "exit_code": process.returncode})
    process.check_returncode()
    return (out / f"command-{index:02d}.stdout").read_text()

def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    flags = [*ARCH, "-O2", "-ffreestanding", "-fno-builtin", "-fno-pic", "-fno-pie",
             "-fno-stack-protector", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
             "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", "-Werror"]
    rust_flags = ["--edition=2024", "--crate-type=lib", "--emit=obj",
                  "--target=riscv64imac-unknown-none-elf", "-C", "opt-level=2",
                  "-C", "panic=abort", "-C", "relocation-model=static", "-C", "codegen-units=1"]
    payload = out / "trap-workload.o"
    command([prefix+"gcc", *flags, "-c", HERE/"input/trap_workload.S", "-o", payload], out)
    driver = out / "course-trap.o"
    command([prefix+"gcc", *flags, "-std=c11", "-c", HERE/"kernel/course-trap.c", "-o", driver], out)
    native = {"c": driver, "rust": driver}
    libs = ROOT / "user/c/lib/syscall"
    c_lib = out / "normal-syscall-c.o"
    command([prefix+"gcc", *flags, "-I"+str(libs/"include"), "-c",
             libs/"src/syscall.c", "-o", c_lib], out)
    rust_lib = out / "normal-syscall-rust.o"
    command([*RUST, *rust_flags, ROOT/"user/rust/lib/syscall/src/lib.rs", "-o", rust_lib], out)
    fragments = {}
    c = out / "syscall-probe-c.o"
    command([prefix+"gcc", *flags, "-I"+str(libs/"include"), "-c",
             HERE/"input/syscall_probe_user.c", "-o", c], out)
    r = out / "syscall-probe-rust.o"
    command([*RUST, *rust_flags, HERE/"input/syscall_probe_user.rs", "-o", r], out)
    entries = {**{name: (role, [payload]) for name, role in ROLES.items()},
               "sdk-c": ("oslab_trap_syscall_user", [c, c_lib]),
               "sdk-rust": ("oslab_rust_trap_syscall_user", [r, rust_lib])}
    for name, (symbol, objects) in entries.items():
        entry = out / (name+"-entry.o")
        original = name in ROLES
        macro = "OSLAB_TRAP_ROLE" if original else "OSLAB_TRAP_SYSCALL_ROLE"
        source = "entry.S" if original else "syscall-probe-entry.S"
        command([prefix+"gcc", *ARCH, "-D"+macro+"="+symbol, "-c",
                 HERE/"input"/source, "-o", entry], out)
        elf = out / (name+".elf")
        command([prefix+"ld", "-m", "elf64lriscv", "--no-relax", "--gc-sections",
                 "--build-id=none", "-T", HERE/"input/payload.ld",
                 "-o", elf, entry, *objects], out)
        blob = out / (name+".bin")
        command([prefix+"objcopy", "-O", "binary", "--only-section=.payload",
                 "--only-section=.rodata", "--only-section=.data", elf, blob], out)
        size = blob.stat().st_size
        if not 0 < size <= 4096:
            raise ValueError(f"original controlled fragment must fit one page: {name}={size}")
        nm = command([prefix+"nm", "--defined-only", elf], out)
        symbols = {line.split()[2]: int(line.split()[0], 16)
                   for line in nm.splitlines() if len(line.split()) == 3}
        if symbols.get("_start") != 0x10000 or symbol not in symbols:
            raise ValueError(f"actual linked entry missing: {name}")
        fragments[name] = {"elf": str(elf), "blob": str(blob), "bytes": size,
                           "symbols": symbols, "role": name}
    manifest = {"schema_version": 1,
                "input_source": "original trap assembly and C/Rust syscall SDK fragments",
                "fragments": fragments, "native_alternatives": {k: str(v) for k, v in native.items()},
                "case_ids": ["trap.registers", "trap.sepc", "trap.scause", "trap.bad-syscall",
                             "trap.continuous", "trap.s-timer"],
                "runtime": "NOT_RUN", "native_link_rule": "course-owned C ABI controller in either language kernel",
                "entry_symbols": ["oslab_judge_lab_3_testcase", "oslab_judge_lab_3_group_trap_testcase", "oslab_judge_lab_3_case_trap_registers_testcase", "oslab_judge_lab_3_case_trap_sepc_testcase", "oslab_judge_lab_3_case_trap_scause_testcase", "oslab_judge_lab_3_case_trap_bad_syscall_testcase", "oslab_judge_lab_3_case_trap_continuous_testcase", "oslab_judge_lab_3_case_trap_s_timer_testcase"],
                "required_symbols": [
                    "oslab_space_create", "oslab_space_map_zeroed_range",
                    "oslab_space_copy_out", "oslab_space_unmap", "oslab_space_map",
                    "oslab_page_free", "oslab_space_execute", "oslab_space_copy_in",
                    "oslab_space_destroy",
                ]}
    save(out/"inputs.json", manifest)
    return manifest
