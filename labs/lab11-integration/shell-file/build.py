from pathlib import Path
import sys
ROOT=Path(__file__).resolve().parents[3]
GROUP=ROOT/"labs/lab11-integration/shell-file"
sys.path.insert(0,str(GROUP))
sys.path.insert(0,str(ROOT/"labs/support/judge/host"))
sys.path.insert(0,str(ROOT/"labs/tools"))
sys.path.insert(0,str(ROOT))
from workload_build import applications, image
from uart_observations import content, load_scenario
import json

from json_output import save

def build(out,prefix):
    apps=applications(out/"apps",prefix)
    data=__import__('course_catalog').scenario(GROUP)
    for variant in data["variants"]:load_scenario(GROUP,variant)
    files={**apps, **{name:content(spec) for name,spec in data["seed_files"].items()}}
    path=image(out/"ramdisk.img",files)
    # 把公开场景的输入顺序编译进普通课程函数；宿主过滤不能改变它。
    import subprocess
    header=['struct step {const unsigned char *marker,*input;unsigned marker_bytes,input_bytes;};',
            'struct scenario {const char *name;const struct step *steps;unsigned count;};',
            '#define IMAGE_BYTES '+str(path.stat().st_size)]
    for name,scenario in data['variants'].items():
        slug=name.replace('-','_');steps=scenario['steps']
        for i,step in enumerate(steps):
            for kind,raw in [('marker',step['expect'].encode()),('input',bytes.fromhex(step['uart_input_hex']))]:
                header.append('static const unsigned char '+slug+'_'+str(i)+'_'+kind+'[]={'+','.join(str(v)for v in raw)+'};')
        header.append('static const struct step '+slug+'_steps[]={')
        header += ['{'+slug+'_'+str(i)+'_marker,'+slug+'_'+str(i)+'_input,'+str(len(step['expect'].encode()))+','+str(len(bytes.fromhex(step['uart_input_hex'])))+'},' for i,step in enumerate(steps)]
        header.append('};')
    header.append('static const struct scenario scenarios[]={')
    header += ['{'+json.dumps(name)+','+name.replace('-','_')+'_steps,'+str(len(scene['steps']))+'},' for name,scene in data['variants'].items()]
    header.append('};');(out/'scenario.h').write_text('\n'.join(header)+'\n')
    obj=out/'shell-file-driver.o'
    subprocess.run([prefix+'gcc','-O2','-std=c11','-ffreestanding','-fno-builtin','-fno-pic','-fno-pie','-fno-stack-protector',
      '-ffunction-sections','-fdata-sections','-march=rv64imac_zicsr','-mabi=lp64','-mcmodel=medany','-mno-relax','-Wall','-Wextra','-Werror',
      '-I'+str(out),'-I'+str(ROOT/'kernel/c-kernel/include'),
      '-c',str(Path(__file__).parent/'driver.c'),'-o',str(obj)],check=True)
    save(out/"inputs.json",{"runtime":"NOT_RUN","image":str(path),'support_objects':[str(obj)],
      'entry_symbols':['oslab_judge_lab_11_group_shell_file_testcase','oslab_judge_lab_11_case_shell_file_roundtrip_testcase']})
    return path
