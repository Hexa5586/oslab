"""编译两种用户程序，把各自数据区的用户虚拟地址交给测试入口。"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
sys.path[:0] = [str(ROOT / 'labs/tools'), str(ROOT)]
from actor_inputs import c_actor, rust_actor, rust_libraries
from json_output import save
from workload_build import ARCH, run


def work_address(path, prefix):
    symbols = subprocess.check_output(
        [prefix + 'nm', '-S', '--defined-only', str(path)], text=True)
    for line in symbols.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[3] == 'oslab_mq_work':
            address, size = (int(field, 16) for field in parts[:2])
            if parts[2] in 'Bb' and size == 2568 and address % 8 == 0:
                return address
    raise ValueError(f'{path} 中的 oslab_mq_work 应占用 2568 字节，按 8 字节对齐')


def build(group, out, prefix):
    group = Path(group).resolve()
    out.mkdir(parents=True, exist_ok=True)
    src = HERE / 'input'
    files = {
        'C': c_actor(src / 'c_actor.c', 'actor-c', out / 'c', prefix,
                     start=src / 'start.S', anchor=src / 'anchor.c'),
        'Rust': rust_actor(src / 'rust_actor.rs', 'actor-rust', out / 'rust', prefix,
                           start=src / 'rust_start.S', anchor=src / 'anchor.c',
                           libraries=rust_libraries(out / 'rust-libraries')),
    }
    (out / 'actor-layout.h').write_text(''.join(
        f'#define {lang.upper()}_WORK_VA {work_address(path, prefix)}ULL\n'
        for lang, path in files.items()))
    driver = out / 'mq-driver.o'
    run([prefix + 'gcc', *ARCH, '-std=c11', '-O2', '-ffreestanding', '-fno-builtin',
         '-fno-pic', '-fno-pie', '-fno-stack-protector', '-ffunction-sections',
         '-fdata-sections', '-Wall', '-Wextra', '-Werror',
         '-I' + str(ROOT / 'kernel/c-kernel/include'), '-I' + str(out),
         '-c', group / 'driver.c', '-o', driver], out)
    entry = ('oslab_judge_lab_10_group_completion_testcase'
             if group.name == 'completion' else 'oslab_judge_lab_8_testcase')
    save(out / 'inputs.json', {
        'runtime': 'NOT_RUN', 'files': {k: str(v) for k, v in files.items()},
        'support_objects': [str(driver)], 'entry_symbols': [entry],
    })
    return files
