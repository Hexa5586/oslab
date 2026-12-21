"""用课程提供的系统调用库编译实验七、八、十的用户程序。"""
from workload_build import ROOT,ARCH,run,audit


def c_actor(source,name,out,prefix,*,start,anchor):
    out.mkdir(parents=True,exist_ok=True)
    lib=ROOT/'user/c/lib'
    sources=[start,anchor,source,lib/'syscall/src/syscall.c',lib/'mq/src/mq.c']
    objects=[]
    includes=['-I'+str(ROOT/'user/c/include'),*['-I'+str(p) for p in lib.glob('*/include')]]
    for index,item in enumerate(sources):
        obj=out/f'{name}-{index}.o'
        run([prefix+'gcc',*ARCH,'-O2','-ffreestanding','-fno-builtin','-fno-pic','-fno-pie',
             '-fno-stack-protector','-fno-asynchronous-unwind-tables','-fno-unwind-tables',
             '-ffunction-sections','-fdata-sections','-fno-ident','-g0','-Wall','-Wextra','-Werror',
             *includes,'-c',item,'-o',obj],out)
        objects.append(obj)
    return link(name,out,prefix,objects)


def rust_libraries(out):
    out.mkdir(parents=True,exist_ok=True)
    compiler=['rustup','run','nightly-2026-09-01','rustc','--edition=2024',
              '--target','riscv64imac-unknown-none-elf','-C','opt-level=2','-C','panic=abort',
              '-C','relocation-model=static']
    lib=ROOT/'user/rust/lib';abi=out/'liboslab_abi.rlib'
    run([*compiler,'--crate-type=rlib','--crate-name','oslab_abi',lib/'abi/src/lib.rs','-o',abi],out)
    objects=[]
    for name in ['syscall','mq']:
        obj=out/(name+'.o')
        run([*compiler,'--crate-type=lib','--emit=obj','--crate-name','oslab_'+name,
             '--extern','oslab_abi='+str(abi),lib/name/'src/lib.rs','-o',obj],out)
        objects.append(obj)
    return compiler,abi,objects


def rust_actor(source,name,out,prefix,*,start,anchor,libraries,cfg=()):
    out.mkdir(parents=True,exist_ok=True);compiler,abi,wrappers=libraries
    actor=out/(name+'.o')
    run([*compiler,'--crate-type=lib','--emit=obj','--crate-name','public_user_actor',
         '--extern','oslab_abi='+str(abi),*cfg,source,'-o',actor],out)
    objects=[actor,*wrappers]
    for source,label in [(start,'start'),(anchor,'anchor')]:
        obj=out/(label+'.o')
        run([prefix+'gcc',*ARCH,'-O2','-ffreestanding','-fno-builtin','-ffunction-sections',
             '-fdata-sections','-c',source,'-o',obj],out);objects.append(obj)
    return link(name,out,prefix,objects)


def link(name,out,prefix,objects):
    elf=out/(name+'.elf')
    run([prefix+'gcc',*ARCH,'-nostdlib','-nostartfiles','-nodefaultlibs','-static','-no-pie',
         '-Wl,-T,'+str(ROOT/'labs/tools/user-input.ld'),'-Wl,--build-id=none','-Wl,--no-relax',
         '-Wl,--gc-sections','-Wl,--fatal-warnings','-o',elf,*objects],out)
    audit(elf);return elf
