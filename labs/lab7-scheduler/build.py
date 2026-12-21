"""分别编译 C 和 Rust 调度程序，将各自结果页的用户地址交给用例。"""
from pathlib import Path
import json, re, subprocess, sys
ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / 'labs/support/judge/host'))
sys.path.insert(0, str(ROOT / 'labs/tools'))
from course_catalog import catalog
from actor_inputs import c_actor, rust_actor, rust_libraries
from workload_build import ARCH, run
from json_output import save
TOTALS = {'counter': 0, 'sleep': 0, 'input': 0, 'exit': 0,
          'sleep-peer': 300000, 'input-peer': 3000000}

def build(out, prefix):
    out.mkdir(parents=True, exist_ok=True)
    rows = catalog(ROOT / 'labs/lab7-scheduler')
    libraries = rust_libraries(out / 'rust-libraries')
    files = {}
    programs = []
    for index, row in enumerate(rows):
        languages = []
        for language in ('C', 'Rust'):
            roles = []
            for role, kind in enumerate(row['programs']):
                cookie = 17 if role == 0 else 39
                name = row['id'] + '-' + str(role)
                dst = out / language.lower() / name
                if language == 'C':
                    dst.mkdir(parents=True, exist_ok=True)
                    source = dst / 'payload.c'
                    tag = kind.upper().replace('-', '_')
                    source.write_text(
                        f'#define SCHED_{tag} 1\n#define SCHED_TOTAL {TOTALS[kind]}\n'
                        f'#define SCHED_COOKIE {cookie}\n#include ' +
                        json.dumps(str(HERE / 'input/course.c')) + '\n')
                    elf = c_actor(source, name, dst, prefix, start=HERE / 'input/start.S', anchor=HERE / 'input/anchor.c')
                else:
                    elf = rust_actor(HERE / 'input/course.rs', name, dst, prefix, start=HERE / 'input/rust_start.S', anchor=HERE / 'input/anchor.c', libraries=libraries, cfg=['--cfg', 'scheduler_kind="' + kind + '"', '--cfg', 'scheduler_cookie="' + str(cookie) + '"'])
                # 符号属于课程自己的U数据页；借用普通Space读取，不要求内核监控结构。
                nm = subprocess.check_output([prefix + 'nm', '--defined-only', str(elf)], text=True)
                address = next((int(parts[0], 16) for line in nm.splitlines() if len((parts := line.split())) == 3 and parts[2] == 'oslab_scheduler_course_result'))
                path = 'lab7-scheduler/inputs/' + str(elf.relative_to(out))
                roles.append((path, address, TOTALS[kind], cookie))
                files[row['id'] + '::' + language + '::' + str(role)] = elf
            languages.append(roles)
        programs.append(languages)
    table = 'struct scheduler_program{const char *path;uint64_t result_va,total,cookie;};\nstruct scheduler_case{const char *id,*name;unsigned count;struct scheduler_program programs[2][2];};\nstatic const struct scheduler_case cases[]={\n'
    for index, row in enumerate(rows):
        table += '  {' + json.dumps(row['id']) + ',' + json.dumps(row['name'], ensure_ascii=False) + ',' + str(len(row['programs'])) + ', {'
        table += ','.join(('{' + ','.join(('{' + json.dumps(path) + ',' + str(address) + 'ULL,' + str(total) + 'ULL,' + str(cookie) + 'ULL}' for path, address, total, cookie in roles)) + '}' for roles in programs[index])) + '}},\n'
    table += '};\n#define OSLAB_SCHEDULER_ENTRIES(X) ' + ' '.join(('X(' + str(i) + ',' + re.sub('[^A-Za-z0-9_]', '_', row['id']) + ')' for i, row in enumerate(rows))) + '\n'
    (out / 'cases.h').write_text(table)
    driver = out / 'scheduler-driver.o'
    run([prefix + 'gcc', *ARCH, '-std=c11', '-O2', '-ffreestanding', '-fno-builtin', '-fno-pic', '-fno-pie', '-fno-stack-protector', '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'kernel/c-kernel/include'), '-I' + str(out), '-c', HERE / 'driver.c', '-o', driver], out)
    save(out / 'inputs.json', {'runtime': 'NOT_RUN', 'files': {k: str(v) for k, v in files.items()}, 'support_objects': [str(driver)], 'entry_symbols': ['oslab_judge_lab_7_testcase', 'oslab_judge_lab_7_group_scheduler_testcase']})
    return files
