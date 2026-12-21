"""普通shell输入、真实错误程序及可返回的恢复检查入口。"""
from pathlib import Path
import sys,json,tomllib,importlib.util
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/'labs/lab11-integration/shell-recovery'
HERE=Path(__file__).resolve().parent
for path in (ROOT/'labs/support/judge/host',ROOT/'labs/tools',ROOT):sys.path.insert(0,str(path))
from workload_build import applications,c_input,image
from json_output import save
spec=importlib.util.spec_from_file_location('course_shell_build',HERE.parent/'common/build.py')
common=importlib.util.module_from_spec(spec);spec.loader.exec_module(common)

def build(out,prefix):
    apps=applications(out/'apps',prefix)
    apps['shell'],address=common.shell(out/'shell',prefix)
    trap=c_input(HERE/'trap_probe.S','trapprobe',out/'trap',prefix,start=False)
    path=image(out/'ramdisk.img',{**apps,'badelf':b'shell-recovery-invalid-ELF','trapprobe':trap})
    cases=__import__('course_catalog').catalog(GROUP)
    header=['#define IMAGE_BYTES '+str(path.stat().st_size),'#define SHELL_RESULT_VA '+str(address)+'ULL',
      'struct recovery_case {const char *id,*name,*command,*program;int64_t result;};',
      'static const struct recovery_case recovery_cases[]={']
    errors={'ENOENT':-2,'ENOEXEC':-8,'ENOMEM':-12}
    for case in cases:
        fields=[case['id'],case['name'],case['command']+'\n',case['command'].split()[0]]
        header.append('{'+','.join(json.dumps(x,ensure_ascii=False)for x in fields)+','+str(errors.get(case.get('expected_errno'),1))+'},')
    header.append('};');(out/'scenario.h').write_text('\n'.join(header)+'\n')
    obj=common.driver(HERE/'driver.c',out,prefix)
    entries=['oslab_judge_lab_11_group_shell_recovery_testcase']+[c['entry']for c in cases]
    save(out/'inputs.json',{'runtime':'NOT_RUN','image':str(path),'support_objects':[str(obj)],'entry_symbols':entries})
    return path
