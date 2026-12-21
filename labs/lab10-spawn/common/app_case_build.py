"""公开实验十判定表与原生入口生产；事实来自真正U程序的普通数据页。"""
from pathlib import Path
import json
import re
import subprocess
import tomllib
ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent

def facts(group,index):
    row=__import__('course_catalog').catalog(ROOT/'labs/lab10-spawn'/group)[index]
    checks=row['checks']
    result=[]
    for c in checks:
        if c['variant']!='c' or not c['id'].startswith('u.'): continue
        peer=next(r for r in checks if r['id']==c['id'] and r['variant']=='rust')
        result.append((c['id'],c['label'],c['expected'],peer['expected']))
    return result

def build(group,out,prefix,elves,images):
    rows=__import__('course_catalog').catalog(ROOT/'labs/lab10-spawn'/group)
    text=['struct app_fact {const char *id,*label;int64_t c,rust;unsigned positive;};',
          'struct app_input {const char *path,*program;uint64_t bytes,program_bytes;unsigned image;};',
          'struct app_case {const char *id,*name;unsigned argc,echo,count;const struct app_fact *facts;struct app_input inputs[2];};']
    for i,row in enumerate(rows):
        text += [f'static const struct app_fact facts_{i}[]={{']
        text += ['{'+json.dumps(key)+','+json.dumps(label,ensure_ascii=False)+f',{c},{rust},'+str(int(key in ('u.queue','u.spare','u.child.id','u.next.id','u.limit.id'))) + '},' for key,label,c,rust in facts(group,i)]
        text += ['};']
    text+=['static const struct app_case cases[]={']
    for i,row in enumerate(rows):
        entries=[]
        for language in ('c','rust'):
            program=f'spawn-{language}' if group=='spawn' else f'app-abi-{language}-'+('parent'if i==0 else 'stdio')
            image=not(group=='app-abi' and i==1)
            path=images[language] if image else elves[program]
            name='lab10-spawn/'+group+'/inputs/'+str(path.relative_to(out))
            entries.append('{'+json.dumps(name)+','+json.dumps(program)+f',{path.stat().st_size},{len(program)},{int(image)}'+'}')
        text+=['{'+json.dumps(row['id'])+','+json.dumps(row['name'],ensure_ascii=False)+f',{2 if group=="spawn" else 1},{int(not image)},{len(facts(group,i))},facts_{i},'+'{'+','.join(entries)+'}},']
    text+=['};', '#define APP_GROUP '+json.dumps(group),
           '#define APP_GROUP_ENTRY oslab_judge_lab_10_group_'+group.replace('-','_')+'_testcase',
           '#define APP_ENTRIES(X) '+' '.join(f'X({i},'+re.sub('[^A-Za-z0-9_]','_',row['id'])+')' for i,row in enumerate(rows))]
    if group=='spawn':text+=['#define APP_LAB_ENTRY 1']
    (out/'cases.h').write_text('\n'.join(text)+'\n')
    obj=out/(group+'-driver.o')
    subprocess.run([prefix+'gcc','-O2','-std=c11','-ffreestanding','-fno-builtin','-fno-pic','-fno-pie',
      '-fno-stack-protector','-ffunction-sections','-fdata-sections','-march=rv64imac_zicsr','-mabi=lp64',
      '-mcmodel=medany','-mno-relax','-Wall','-Wextra','-Werror','-I'+str(out),
      '-I'+str(ROOT/'kernel/c-kernel/include'),
      '-c',str(HERE/'driver.c'),'-o',str(obj)],check=True)
    entry=['oslab_judge_lab_10_group_'+group.replace('-','_')+'_testcase']
    if group=='spawn':entry+=['oslab_judge_lab_10_testcase']
    entry+=['oslab_judge_lab_10_case_'+re.sub('[^A-Za-z0-9_]','_',row['id'])+'_testcase' for row in rows]
    return {'support_objects':[str(obj)],'entry_symbols':entry}
