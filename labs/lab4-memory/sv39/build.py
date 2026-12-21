"""为 Sv39 用例编译 S 态检查程序和 C、Rust 两个用户态读写程序。"""
from pathlib import Path
import importlib.util
import json
import sys

ROOT = Path(__file__).resolve().parents[3]
GROUP = ROOT / "labs/lab4-memory/sv39"
sys.path[:0] = [str(GROUP), str(ROOT / "labs/support/judge/host"),
               str(ROOT / "labs/tools"), str(ROOT)]
from course_catalog import catalog
from workload_build import ARCH, run
from json_output import save

HERE = Path(__file__).resolve().parent


def build(out, prefix):
    out = out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    spec = importlib.util.spec_from_file_location("public_sv39_abi_build", HERE / "abi/build.py")
    abi = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(abi)
    files = abi.build(out / "abi", prefix)

    # 两个 ELF 是独立 ABI 阶段实际交给 oslab_task_create 的普通用户程序。
    # 仅嵌入它们的真实字节并保留 driver 已使用的四个边界符号。
    lines = ['.section .rodata.sv39_inputs,"a",@progbits', '.balign 8']
    for language in ("c", "rust"):
        symbol = "oslab_sv39_sv39_abi_" + language
        path = files["sv39-abi-" + language + ".elf"].resolve(strict=True)
        lines += [f'.global {symbol}_start', f'{symbol}_start:',
                  '.incbin ' + json.dumps(str(path)),
                  f'.global {symbol}_end', f'{symbol}_end:', '.balign 8']
    embedded_source = out / "abi-inputs.S"
    embedded_source.write_text("\n".join(lines) + "\n")
    embedded = out / "abi-inputs.o"
    run([prefix + 'gcc', *ARCH, '-c', embedded_source, '-o', embedded], out)

    # 把六个用例、用户指令和两个读写程序链接成一个对象。
    driver = out / 'memory-driver.o'
    probe = out / 'memory-probe.o'
    combined = out / 'sv39-testcase.o'
    run([prefix + 'gcc', *ARCH, '-march=rv64imac_zicsr_zifencei', '-O2', '-ffreestanding', '-fno-builtin',
         '-fno-stack-protector', '-Wall', '-Wextra', '-Werror',
         '-I' + str(ROOT / 'kernel/c-kernel/include'), '-c', HERE / 'driver.c', '-o', driver], out)
    run([prefix + 'gcc', *ARCH, '-c', HERE / 'probes.S', '-o', probe], out)
    run([prefix + 'ld', '-r', '-m', 'elf64lriscv', '--no-relax', '-o', combined,
         embedded, driver, probe], out)
    rows = catalog(GROUP)
    result = {
        'schema_version': 2, 'producer': 'passive-memory-api-with-user-probes',
        'runtime': 'NOT_RUN', 'public_object': str(combined),
        'files': {name: str(path) for name, path in files.items()},
        'entry_symbols': ['oslab_judge_lab_4_group_sv39_testcase',
                          'oslab_judge_lab_4_group_sv39_abi_testcase',
                          *['oslab_judge_lab_4_case_' + row['id'].replace('.', '_').replace('-', '_')
                            + '_testcase' for row in rows],
                          'oslab_judge_lab_4_case_vm_bad_pointer_abi_testcase'],
    }
    save(out / 'inputs.json', result)
    return result
