"""生产公开被动输出、中文辅助日志及维护侧仅TX对象，供完整资源链接。"""
from pathlib import Path
import importlib.util
import subprocess
import shutil
import sys
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
def build(output: Path,prefix: str):
    output.mkdir(parents=True,exist_ok=True)
    sys.path.insert(0, str(ROOT/'labs/tools'))
    from native_catalog import generate
    generate(output)
    objects=[]
    for name in ('judge','stream','resources'):
        obj=output/(name+'.o')
        subprocess.run([prefix+'gcc','-std=c11','-O2','-ffreestanding','-fno-builtin',
            '-fno-pic','-fno-pie','-fno-stack-protector','-ffunction-sections','-fdata-sections',
            '-mcmodel=medany','-mno-relax','-march=rv64imac_zicsr','-mabi=lp64',
            '-Wall','-Wextra','-Werror','-I'+str(output),'-c',str(HERE/(name+'.c')),'-o',str(obj)],check=True)
        objects.append(obj)
    path=ROOT/'labs/maintainer/diagnostic-uart/build.py'
    if path.is_file():
        spec=importlib.util.spec_from_file_location('diagnostic_uart_builder',path)
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        diagnostic=module.build(output,prefix)
    else:
        # 学生集合没有维护侧源码；公开case重编只复制随包独立提供的TX对象。
        supplied=ROOT/'kernel/c-kernel/lib/judge/diagnostic-uart.o'
        if not supplied.is_file(): raise FileNotFoundError('课程包缺少辅助UART对象：'+str(supplied))
        diagnostic=output/'diagnostic-uart.o';shutil.copyfile(supplied,diagnostic)
    return [*objects,diagnostic]
