"""把五个用户堆用例编译为 ELF，并为驱动生成检查项名称。"""
from pathlib import Path
import json, re, subprocess, sys
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'labs/support/judge/host'))
sys.path.insert(0, str(ROOT / 'labs/tools'))
from course_catalog import catalog
from workload_build import ARCH, audit, run
from json_output import save


def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    rows = catalog(ROOT / 'labs/lab6-user-heap')
    images = {}
    for index, row in enumerate(rows):
        # 最后一项先后运行 A、B 两个无参程序。
        roles = (1, 2) if index == 4 else (1,)
        for role in roles:
            name = row['id'] + ('-b' if role == 2 else '')
            obj = out / (name + '.o')
            elf = out / (name + '.elf')
            run([prefix + 'gcc', *ARCH, '-c', '-x', 'assembler-with-cpp', f'-DBRK_CASE={index}', f'-DBRK_ROLE={role}', HERE / 'workload.S', '-o', obj], out)
            run([prefix + 'ld', '-m', 'elf64lriscv', '--no-relax', '--build-id=none', '-z', 'max-page-size=0x1000', '-T', ROOT / 'labs/tools/user-input.ld', obj, '-o', elf], out)
            audit(elf)
            images[name] = elf
    table = 'struct brk_case {const char *id,*name,*path;unsigned count;const char *facts[30];};\nstatic const struct brk_case cases[]={\n'
    for row in rows:
        path = 'lab6-user-heap/inputs/' + row['id'] + '.elf'
        # 用户程序的 FACT 0、1、2…… 对应本用例依次列出的 user.* 项。
        names = [c['id'] for c in row['checks'] if c['id'].startswith('user.')]
        fields = ', '.join(json.dumps(x, ensure_ascii=False) for x in (row['id'], row['name'], path))
        facts = ', '.join(json.dumps(name) for name in names)
        table += f'  {{{fields}, {len(names)}, {{{facts}}}}},\n'
    table += '};\n#define OSLAB_BRK_ENTRIES(X) ' + ' '.join(('X(' + str(i) + ',' + re.sub('[^A-Za-z0-9_]', '_', row['id']) + ')' for i, row in enumerate(rows))) + '\n'
    (out / 'cases.h').write_text(table)
    driver = out / 'brk-driver.o'
    run([prefix + 'gcc', *ARCH, '-std=c11', '-O2', '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-pie', '-fno-stack-protector', '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'kernel/c-kernel/include'), '-I' + str(out), '-c', HERE / 'driver.c', '-o', driver], out)
    save(out / 'inputs.json', {'runtime': 'NOT_RUN', 'images': {k: str(v) for k, v in images.items()}, 'support_objects': [str(driver)], 'entry_symbols': ['oslab_judge_lab_6_testcase', 'oslab_judge_lab_6_group_brk_testcase']})
    return images
