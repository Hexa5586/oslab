"""统一编译公开用例并发布有限必要成品；不启动或构建被测内核。"""
from pathlib import Path
import argparse,json,os,shutil,subprocess,sys,time
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'labs/tools'))
sys.path.insert(0,str(ROOT/'labs/support/judge/host'))
from input_artifacts import read_document

from course_catalog import modules, descriptor

def module_path(key):
    return ROOT/'labs'/descriptor(key)['module']

FIELDS={'image','images','elves','objects','public_objects','public_test_objects','support_objects','files','parent_images','workloads','public_object','role_inputs','native_alternatives','rom','ramdisk','elf','blob','object'}
GRAPHICS=['graphics-workloads','frame-boundaries','dma','mgba']
# 这些头描述课程自己的检查表、用户结果或driver内部状态，不是学生API。
# 源码仍公开；只是不把不同组的同名内部类型平铺到公共include目录。
INTERNAL_HEADERS={'course-checks.h','result.h','direct.h','guest_graphics_log.h'}

def save(path,data):
    path.parent.mkdir(parents=True,exist_ok=True);path.write_text(json.dumps(data,ensure_ascii=False,indent=2)+'\n')

def build_rom(raw):
    """ARM 对象仅用于生产 GBA 镜像；labs 只接收最终 ROM。"""
    stage=raw/'rom'
    cmd=['make','-C',str(ROOT/'labs/lab12-graphics/rom'),'all','BUILD_DIR='+str(stage)]
    cp=subprocess.run(cmd,capture_output=True)
    (raw/'rom.stdout').write_bytes(cp.stdout);(raw/'rom.stderr').write_bytes(cp.stderr)
    save(raw/'rom.process.json',{'argv':cmd,'exit_code':cp.returncode});cp.check_returncode()
    public=ROOT/'labs/lab12-graphics/graphics-workloads/artifacts/rom'
    public.mkdir(parents=True,exist_ok=True)
    shutil.copy2(stage/'course-test.gba',public/'course-test.gba')
    # 清理旧 producer 曾放在这里的编译中间对象，它不属于任何公开输入登记。
    (public/'course-test.o').unlink(missing_ok=True)

def files(data,active=False):
    if isinstance(data,dict):
        for k,v in data.items():yield from files(v,active or k in FIELDS)
    elif isinstance(data,list):
        for v in data:yield from files(v,active)
    elif active and isinstance(data,str):yield Path(data)

def public_document(data,base,source,top=True):
    if isinstance(data,dict):
        return {k:public_document(v,base,source,False) for k,v in data.items() if k != 'commands' and (not top or k not in {'producer','runtime'})}
    if isinstance(data,list):return [public_document(v,base,source,False)for v in data]
    if isinstance(data,str):
        p=Path(data)
        if p.is_absolute():
            if p.is_relative_to(source):return str(p.relative_to(source))
            if p.is_relative_to(ROOT):return os.path.relpath(p,base)
    return data

def copy_actual(source,destination):
    destination.parent.mkdir(parents=True,exist_ok=True)
    if source.resolve()!=destination.resolve():shutil.copy2(source,destination)

def publish(key,stage):
    group=module_path(key);out=group/'artifacts';out.mkdir(parents=True,exist_ok=True)
    manifest=stage/('artifact.json'if key=='lab1-uart/uart'else'inputs.json')
    data=read_document(manifest)
    selected={p.resolve()for p in files(data)}
    for path in selected:
        if not path.is_file():raise FileNotFoundError(path)
    # Actual user ELF inputs are also public even when their bytes are installed in a MiniFS image.
    selected.update(p for p in stage.rglob('*.elf')if not any(x in {'target','apps','base-apps'}for x in p.relative_to(stage).parts))
    # inputs是本次producer的成品集合。旧配方遗留的二进制不能继续进入固定索引，
    # 否则学生拿到无登记旧负载，且有限启动页表被无用资源占满。
    current = {out / p.relative_to(stage) for p in selected if p.is_relative_to(stage)}
    # ROM由共同producer先发布到out，组清单仍引用它；不能把这份活跃输入当旧文件删掉。
    current.update(p for p in selected if p.is_relative_to(out))
    for previous in out.rglob('*'):
        if previous.is_file() and previous.suffix in {'.img', '.elf', '.bin', '.gba', '.o', '.a'} and previous not in current:
            previous.unlink()
    for p in selected:
        if p.is_relative_to(stage):copy_actual(p,out/p.relative_to(stage))
        elif p.is_relative_to(ROOT/'labs'):
            pass # Single existing shared artifact; never duplicate it under each group.
        else:raise ValueError('input references source instead of a built artifact: '+str(p))
    published=public_document(json.loads(manifest.read_text()),out,stage)
    save(out/manifest.name,published)
    if (stage/'manifest.json').exists():save(out/'manifest.json',public_document(json.loads((stage/'manifest.json').read_text()),out,stage))
    publish_headers(key,out)
    return out

def source_headers(module):
    """模块源码与产物共处时只读取源码头，禁止把已发布include再次递归发布。"""
    for path in module.rglob('*.h'):
        if not any(part in {'artifacts','build','target'} for part in path.relative_to(module).parts):
            yield path

def publish_headers(key,out):
    # Source API headers are actual build outputs for linking; no target implementation is copied.
    for p in (out/'include').rglob('*'):
        if p.is_file():p.unlink()
    for p in source_headers(module_path(key)):
        if p.name in INTERNAL_HEADERS:
            continue
        copy_actual(p,out/'include'/p.relative_to(module_path(key)))
    if key=='lab1-uart/uart':
        (out/'include').mkdir(exist_ok=True)
        copy_actual(ROOT/'labs/lab1-uart/workload.h',out/'include/uart-workload.h')
    if key=='lab4-memory/sv39':
        # 源码树使用相邻实验的正常U结果声明；交付头完整保存在本组include中。
        header=out/'include/memory.h'
        header.write_text(header.read_text().replace('../../lab3-traps/include/user-entry.h','user-entry.h'))
        copy_actual(ROOT/'labs/lab3-traps/include/user-entry.h',out/'include/user-entry.h')
    if key.startswith('lab12-graphics/'):
        # 旧DMA监控声明不再分发；普通HAL由框架已提供驱动头定义。
        (out/'include/oslab/dma_test.h').unlink(missing_ok=True)

def links(key,out,prefix="riscv64-unknown-elf-"):
    group=module_path(key);objects={'c':[],'rust':[]};resources={};entry=[];required=[]
    data=read_document(ROOT/'labs/lab12-graphics/graphics-workloads/artifacts/inputs.json') if key.startswith('lab12-graphics/') else read_document(out/('artifact.json'if key=='lab1-uart/uart'else'inputs.json'))
    def rel(p):return os.path.relpath(p,out)
    def native(paths):
        for language in objects:objects[language]=[rel(Path(p))for p in paths]
    def resource(kind,path):
        if path is not None:
            p=Path(path);resources[kind]={'path':rel(p),'load_address':{'ramdisk':0x83023000,'testcase_api':0x85423000,'testcase_elf':0x85823000}[kind],'bytes':p.stat().st_size,'used_end':{'ramdisk':'__ramdisk_used_end','testcase_api':'__testcase_api_used_end','testcase_elf':'__testcase_elf_used_end'}[kind]}
    if key in ['lab2-foundations/practice', 'lab2-foundations/platform']:
        native(data['objects'].values())
        entry=data['entry_symbols']
        required=data.get('required_symbols', [])
    elif key=='lab1-uart/uart':
        native([data['object']]);entry=['oslab_judge_lab_1_testcase'];required=['oslab_uart_put','oslab_uart_try_get','oslab_uart_flush']
    elif key=='lab3-traps/trap':
        objects={lang:[rel(Path(data['native_alternatives'][lang]))]for lang in objects}
        required=data['required_symbols'];entry=data['entry_symbols']
        for p in (module_path(key)/'include').glob('*.h'):copy_actual(p,out/'include'/p.name)
    elif key.startswith('lab12-graphics/'):
        for p in source_headers(module_path(key)):
            if p.name not in INTERNAL_HEADERS:copy_actual(p,out/'include'/p.relative_to(module_path(key)))
        (out/'include/oslab/dma_test.h').unlink(missing_ok=True)
    if key in ('lab8-message-queue/message-queue', 'lab10-spawn/completion'):
        required = ['oslab_mq_create', 'oslab_mq_destroy', 'oslab_mq_send',
                    'oslab_task_create', 'oslab_task_run', 'oslab_task_run_once',
                    'oslab_task_join', 'oslab_task_address_space',
                    'oslab_space_copy_in', 'oslab_space_copy_out']
        if key == 'lab10-spawn/completion':
            required.append('oslab_task_bind_completion')
    elif key == 'lab9-minifs/extensions':
        required = ['oslab_minifs_mount', 'oslab_minifs_unmount', 'oslab_task_create_args',
                    'oslab_task_run', 'oslab_task_join', 'oslab_task_address_space', 'oslab_space_copy_in']
    elif key == 'lab9-minifs/mount':
        required = ['oslab_minifs_mount', 'oslab_minifs_unmount', 'oslab_minifs_lookup']
    elif key in ('lab9-minifs/minifs', 'lab9-minifs/minifs-interop'):
        required = ['oslab_minifs_mount', 'oslab_minifs_unmount', 'oslab_minifs_lookup',
                    'oslab_task_create', 'oslab_task_join']
    if key=='lab4-memory/physical-pages':
        native(data['objects'].values());resource('ramdisk',data['image']);entry=['oslab_phys_course_run_c','oslab_phys_course_run_rust']
    elif key in ('lab6-user-heap/brk','lab7-scheduler/scheduler'):
        # U自有结果与普通task返回构成真实事实，不加载marker或调度观察corpus。
        native(data['support_objects']);entry=data['entry_symbols']
        required=['oslab_task_create','oslab_task_run','oslab_task_run_once','oslab_task_join',
                  'oslab_task_address_space','oslab_space_copy_in','oslab_page_alloc','oslab_page_free']
    elif key in ('lab5-elf/loader','lab5-elf/recovery'):
        # 普通driver直接消费完整公开ELF索引，不再装载MiniFS请求或观察适配器。
        native(data['support_objects']);entry=data['entry_symbols']
        required=['oslab_task_create','oslab_task_run','oslab_task_join','oslab_task_address_space',
                  'oslab_space_lookup','oslab_page_alloc','oslab_page_free']
    elif key.startswith('lab12-graphics/'):
        shared_data=read_document(ROOT/'labs/lab12-graphics/graphics-workloads/artifacts/inputs.json')
        native(shared_data['objects'].values())
        entry=['oslab_judge_lab_12_group_'+group.name.replace('-','_')+'_testcase']
        required=['oslab_task_create_args','oslab_task_address_space','oslab_task_run','oslab_task_run_once','oslab_task_join','oslab_space_copy_in','oslab_space_copy_out','oslab_page_alloc','oslab_page_free','oslab_dma_ops','oslab_gpu_open','oslab_gpu_close','oslab_display_start','oslab_display_stop','oslab_uart_try_get']
        role='mgba' if group.name == 'mgba' else 'direct'
        resource('testcase_elf',shared_data['images'][role])
    else:
        if 'public_object'in data:native([data['public_object']])
        if 'support_objects'in data:native(data['support_objects'])
        if 'image'in data:resource('ramdisk',data['image'])
        elif 'images'in data:
            image=data['images'][sorted(data['images'])[0]]
            resource('testcase_elf'if key=='lab6-user-heap/brk'else'ramdisk',image)
        elif 'parent_images'in data:resource('ramdisk',data['parent_images']['c'])
    if key=='lab9-minifs/minifs-interop':
        # 互操作组复用MiniFS的正常驱动实现，显式登记其对象依赖，不复制源码/对象。
        native([ROOT/'labs/lab9-minifs/minifs/artifacts/minifs-driver.o'])
    if (key.startswith('lab10-spawn/') and key != 'lab10-spawn/completion') or key.startswith('lab11-integration/'):
        entry=data['entry_symbols']
        required=['oslab_task_create_args','oslab_task_address_space','oslab_task_run','oslab_task_join',
                  'oslab_task_set_stdin_owner','oslab_minifs_mount','oslab_minifs_lookup','oslab_minifs_unmount',
                  'oslab_page_alloc','oslab_page_free','oslab_space_map','oslab_space_copy_in','oslab_space_copy_out']
        if key.startswith('lab11-integration/'):
            required += ['oslab_task_run_once','oslab_mq_create','oslab_mq_destroy','oslab_mq_send']
    if key.startswith('lab12-graphics/'):
        for p in source_headers(module_path(key)):
            if p.name not in INTERNAL_HEADERS:copy_actual(p,out/'include'/p.relative_to(module_path(key)))
        (out/'include/oslab/dma_test.h').unlink(missing_ok=True)
    if key=='lab4-memory/physical-pages':
        objects['reference']=list(objects['rust'])
    # Git归档不保留空目录；只有实际交付头文件时才登记搜索路径。
    includes=['include'] if any(p.is_file() for p in (out/'include').rglob('*')) else []
    # 分组、单个测试用例和阶段调用均来自公开登记，不再把旧监控导出名当作课程入口。
    # producer的额外入口用于实验总函数；固定完整资源会提供其跨组调用依赖。
    catalog = {**__import__('course_catalog').descriptor(group), 'cases': __import__('course_catalog').catalog(group)}
    if catalog.get('execution_scope') == 'direct':
        entries = set(data.get('entry_symbols', []))
        for node in [catalog, *catalog['cases']]:
            if node.get('entry'):
                entries.add(node['entry'])
            for field in ('phase_entry_symbols', 'variant_entry_symbols'):
                entries.update(node.get(field, {}).values())
        entry = sorted(entries)
    if key == 'lab11-integration/soak':
        # 实验总入口只生产一份。固定完整链接会提供其余四组普通入口；
        # 单组或单个测试用例仍由内核主动调用，宿主筛选不改变这里的调用顺序。
        source = ROOT/'labs/lab11-integration/judge.c'
        target = out/'course-lab11.o'
        subprocess.run([prefix+'gcc', '-O2', '-ffreestanding', '-fno-builtin',
            '-fno-pic', '-fno-pie', '-fno-stack-protector', '-ffunction-sections',
            '-fdata-sections', '-mcmodel=medany', '-mno-relax',
            '-march=rv64imac_zicsr_zifencei', '-mabi=lp64',
            '-Wall', '-Wextra', '-Werror', '-c', str(source), '-o', str(target)], check=True)
        for language in objects:
            objects[language].append(rel(target))
        entry = sorted(set(entry) | {'oslab_judge_lab_11_testcase'})
    save(out/'link.json',{'schema_version':1,'group':key,'objects':objects,'resources':resources,'include_dirs':includes,'entry_symbols':entry,'required_symbols':required})

def main():
    parser = argparse.ArgumentParser(description="生产全部公开用例与固定课程输入")
    parser.add_argument('--build-dir', type=Path, default=ROOT/'labs/build')
    args = parser.parse_args()
    prefix = 'riscv64-unknown-elf-'
    from native_catalog import platform_header
    platform_header(ROOT/'labs/support/judge/catalog-platform.h')
    # 中间目录独立保存普通编译日志；重新生产不需要清除既有成品。
    stage_root = args.build_dir.resolve()/f'run-{time.time_ns()}'
    stage_root.mkdir(parents=True, exist_ok=True)
    built = set()

    def build(key):
        if key in built:
            return
        # 挂载组的旧根取自 create-delete.img。Rust 用户程序复用文件操作组的驱动。
        if key in ('lab9-minifs/minifs-interop', 'lab9-minifs/mount'):
            build('lab9-minifs/minifs')
        source = 'lab12-graphics/graphics-workloads' if key.startswith('lab12-graphics/') else key
        if source not in built:
            if source == 'lab12-graphics/graphics-workloads':
                build_rom(stage_root)
            stage = stage_root/source
            subprocess.run([sys.executable, '-B', str(ROOT/'labs/tools/build_group.py'),
                            '--group', source, '--out', str(stage)], check=True)
            publish(source, stage)
            links(source, module_path(source)/'artifacts', prefix)
            built.add(source)
        if key != source:
            out = module_path(key)/'artifacts'
            out.mkdir(parents=True, exist_ok=True)
            links(key, out, prefix)
        built.add(key)
        print(key+': inputs ready; runtime NOT_RUN', flush=True)

    for module in modules():
        build(module['key'])
    subprocess.run([sys.executable, '-B', '-m', 'tools.minifs.build_base_ramdisk',
                    '--output', str(stage_root/'base-ramdisk'), '--publish-course'],
                   cwd=ROOT, check=True)
    subprocess.run([sys.executable, '-B', str(ROOT/'labs/support/teaching/build.py'),
                    '--output', str(ROOT/'labs/support/teaching/artifacts')], check=True)
    subprocess.run([sys.executable, '-B', str(ROOT/'labs/tools/course_resources.py'),
                    '--testcase', str(ROOT/'labs')], check=True)
    print('all public artifacts ready; runtime NOT_RUN')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
