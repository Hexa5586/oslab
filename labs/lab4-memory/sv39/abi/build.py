"""构建C/Rust真实read/write ABI输入；无内核实现，结果页属于普通用户数据。"""
from pathlib import Path
from workload_build import ROOT, ARCH, run, audit
HERE = Path(__file__).resolve().parent
SUPPORT = ROOT / 'labs/support/memory-workloads'


def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    flags = [*ARCH, '-O2', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
             '-fno-pic', '-fno-pie', '-Wall', '-Wextra', '-Werror']
    start = out / 'start.o'
    run([prefix + 'gcc', *flags, '-c', SUPPORT / 'start.S', '-o', start], out)
    syscall = ROOT / 'user/c/lib/syscall'
    c = out / 'c.o'
    wrapper_c = out / 'syscall-c.o'
    run([prefix + 'gcc', *flags, '-I' + str(syscall / 'include'), '-c', HERE / 'probe.c', '-o', c], out)
    run([prefix + 'gcc', *flags, '-I' + str(syscall / 'include'), '-c', syscall / 'src/syscall.c', '-o', wrapper_c], out)
    compiler = ['rustup', 'run', 'nightly-2026-09-01', 'rustc', '--edition=2024',
                '--crate-type=lib', '--emit=obj', '--target', 'riscv64imac-unknown-none-elf',
                '-C', 'opt-level=2', '-C', 'panic=abort', '-C', 'relocation-model=static', '-D', 'warnings']
    rust = out / 'rust.o'
    wrapper_rust = out / 'syscall-rust.o'
    run([*compiler, HERE / 'probe.rs', '-o', rust], out)
    run([*compiler, ROOT / 'user/rust/lib/syscall/src/lib.rs', '-o', wrapper_rust], out)
    files = {}
    for language, objects in [('c', [c, wrapper_c]), ('rust', [rust, wrapper_rust])]:
        elf = out / ('sv39-abi-' + language + '.elf')
        run([prefix + 'ld', '-m', 'elf64lriscv', '--no-relax', '--build-id=none',
             '-z', 'max-page-size=0x1000', '--defsym=OSLAB_DATA_BASE=0x20000',
             '-T', SUPPORT / 'linker.ld', '-o', elf, start, *objects], out)
        audit(elf)
        files[elf.name] = elf
    return files
