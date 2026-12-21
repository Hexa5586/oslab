"""只构建课程自己的用户输入和S入口，不构建被测内核。"""
from pathlib import Path
import subprocess
from workload_build import ROOT, ARCH, run, audit
HERE=Path(__file__).resolve().parent

def shell(out,prefix):
    lib=ROOT/'user/c/lib'
    sources=[ROOT/'user/c/start.S',HERE/'shell.c',ROOT/'user/c/apps/shell/main.c',
      ROOT/'user/c/apps/shell/parser.c',lib/'app/src/app_syscall.c',lib/'app/src/spawn.c',
      lib/'app/src/string.c',lib/'syscall/src/syscall.c',lib/'mq/src/mq.c']
    objects=[]
    for i,source in enumerate(sources):
        obj=out/(str(i)+'.o')
        flags=[*ARCH,'-O2','-ffreestanding','-fno-builtin','-fno-pic','-fno-pie','-fno-stack-protector',
          '-ffunction-sections','-fdata-sections','-Wall','-Wextra','-Werror',
          '-I'+str(ROOT/'user/c/include'),'-I'+str(ROOT/'user/c/apps/shell/include'),*['-I'+str(p)for p in lib.glob('*/include')]]
        if source==ROOT/'user/c/apps/shell/main.c':flags+=['-Dmain=oslab_shell_main']
        run([prefix+'gcc',*flags,'-c',source,'-o',obj],out);objects.append(obj)
    elf=out/'shell.elf'
    run([prefix+'gcc',*ARCH,'-nostdlib','-nostartfiles','-nodefaultlibs','-static','-no-pie',
      '-Wl,--build-id=none','-Wl,--no-relax','-Wl,--gc-sections','-Wl,--fatal-warnings',
      '-Wl,--wrap=oslab_sys_mq_create','-Wl,--wrap=oslab_sys_read',
      '-Wl,--wrap=oslab_sys_spawn','-Wl,--wrap=oslab_sys_mq_recv',
      '-Wl,-T,'+str(ROOT/'labs/tools/user-input.ld'),'-o',elf,*objects],out)
    audit(elf)
    symbols=subprocess.check_output([prefix+'nm',str(elf)],text=True)
    address=next(int(line.split()[0],16)for line in symbols.splitlines()if line.split()[-1]=='oslab_course_shell_result')
    return elf,address

def driver(source,out,prefix):
    obj=out/(source.parent.name+'-driver.o')
    run([prefix+'gcc',*ARCH,'-O2','-std=c11','-ffreestanding','-fno-builtin','-fno-pic','-fno-pie',
      '-fno-stack-protector','-ffunction-sections','-fdata-sections','-Wall','-Wextra','-Werror',
      '-I'+str(out),'-I'+str(ROOT/'kernel/c-kernel/include'),
      '-c',source,'-o',obj],out)
    return obj
