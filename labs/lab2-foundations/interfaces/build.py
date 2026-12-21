"""分别编译调用者与外部定义，输出由两语言框架共同链接的RV64 C ABI对象。"""
from pathlib import Path
import json
import shutil
import subprocess
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]

def build(out: Path, prefix: str):
    out.mkdir(parents=True, exist_ok=True)
    compiler = shutil.which(prefix + 'gcc')
    if not compiler:
        raise FileNotFoundError(prefix + 'gcc')
    objects = []
    for name in ('external', 'practice', 'foundations-judge'):
        obj = out / (name + '.o')
        command = [compiler, '-std=c11', '-O2', '-g0', '-ffreestanding', '-fno-builtin',
                   '-fno-pic', '-fno-pie', '-fno-stack-protector', '-fno-ident',
                   '-ffunction-sections', '-fdata-sections', '-fno-unwind-tables',
                   '-fno-asynchronous-unwind-tables', '-mcmodel=medany', '-mno-relax',
                   '-march=rv64imac_zicsr', '-mabi=lp64', '-Wall', '-Wextra', '-Werror',
                   '-I', str(ROOT / 'kernel/c-kernel/include'),
                   '-c', str(HERE.parent / 'judge.c' if name == 'foundations-judge' else HERE / (name + '.c')), '-o', str(obj)]
        process = subprocess.run(command, capture_output=True)
        (out / (name + '.stdout')).write_bytes(process.stdout)
        (out / (name + '.stderr')).write_bytes(process.stderr)
        (out / (name + '.process.json')).write_text(json.dumps(
            {'argv': command, 'exit_code': process.returncode}, indent=2) + '\n')
        process.check_returncode()
        objects.append(str(obj.resolve()))
    manifest = {'schema_version': 1, 'suite_id': 'practice.interfaces-services',
                'purpose': 'practice', 'objects': dict(zip(('external', 'practice', 'foundations-judge'), objects)),
                'entry_symbols': ['oslab_judge_lab_2_testcase', 'oslab_judge_lab_2_group_practice_testcase', 'oslab_judge_lab_2_case_interfaces_direct_testcase', 'oslab_judge_lab_2_case_interfaces_callback_testcase', 'oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase', 'oslab_judge_lab_2_case_heap_allocate_read_testcase', 'oslab_judge_lab_2_case_heap_invalid_preserve_testcase', 'oslab_judge_lab_2_case_heap_exhaust_preserve_testcase', 'oslab_judge_lab_2_case_heap_release_reuse_testcase', 'oslab_judge_lab_2_case_heap_restore_sie_testcase'],
                'required_symbols': ['oslab_heap_alloc', 'oslab_heap_free', 'oslab_heap_usable_bytes', 'oslab_sbi_base_get_spec_version', 'oslab_sbi_base_probe_extension', 'oslab_sbi_time_set_timer', 'oslab_sbi_system_reset', 'oslab_uart_flush']}
    (out / 'inputs.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return manifest
