"""ELF课程真实输入闭包：正常U程序、权限探针、定向变异与指令复用。"""
import json,re,struct
from pathlib import Path
from workload_build import ROOT,ARCH,c_input,rust_inputs,audit,run
from json_output import save
LOADER=ROOT/'labs/lab5-elf/loader'
PROBES={'text-write':1,'rodata-write':2,'data-exec':3,'guard':4,'stack-exec':5}

def loads(data):
    offset=struct.unpack_from('<Q',data,32)[0]
    size,count=struct.unpack_from('<HH',data,54)
    if size!=56 or count!=3:raise ValueError('需要三个ELF64 program headers')
    rows=[struct.unpack_from('<IIQQQQQQ',data,offset+i*size) for i in range(count)]
    if [r[0] for r in rows]!=[1,1,1] or [r[1] for r in rows]!=[5,4,6] or [r[3] for r in rows]!=[0x10000,0x11000,0x12000]:
        raise ValueError('ELF必须固定RX/R/RW、0x10000/11000/12000布局')
    if rows[2][6]-rows[2][5]<4096:raise ValueError('缺少至少4096字节BSS尾部')
    return rows

def exit_number():
    # The production SDK declaration is also the assembly probe's public ABI.
    header=(ROOT/'user/c/lib/syscall/include/oslab/syscall_contract.h').read_text()
    match=re.search(r'^#define OSLAB_CONTRACT_SYS_EXIT UINT64_C\((\d+)\)$',header,re.M)
    if match is None:raise ValueError('本地公开 syscall 声明缺少 SYS_EXIT')
    return int(match[1])

def raw_input(source,name,out,prefix,defines):
    out.mkdir(parents=True,exist_ok=True);obj=out/(name+'.o');elf=out/(name+'.elf')
    run([prefix+'gcc',*ARCH,'-x','assembler-with-cpp','-g0',*defines,'-c',source,'-o',obj],out)
    run([prefix+'gcc',*ARCH,'-nostdlib','-nostartfiles','-nodefaultlibs','-static','-no-pie',
         '-Wl,-T,'+str(LOADER/'input/user.ld'),'-Wl,--build-id=none','-Wl,--no-relax','-o',elf,obj],out)
    audit(elf);loads(elf.read_bytes());return elf

def positive(out,prefix,languages=('c','rust')):
    out.mkdir(parents=True,exist_ok=True)
    result={}
    if 'c' in languages:
        result['c']=c_input(LOADER/'input/program.c','oslab-c-user',out/'c',prefix,linker=LOADER/'input/user.ld')
    if 'rust' in languages:
        result['rust']=rust_inputs(LOADER/'input/rust/Cargo.toml',['oslab-rust-user'],out/'rust',prefix,linker=LOADER/'input/user.ld')['oslab-rust-user']
    for name,path in result.items():loads(path.read_bytes())
    save(out/'positive-inputs.json',{'runtime':'NOT_RUN','languages':{k:str(v) for k,v in result.items()}})
    return result

def permissions(out,prefix):
    return {name:raw_input(LOADER/'input/permission.S','probe-'+name,out,prefix,
            [f'-DELF_PROBE_KIND={kind}',f'-DELF_EXIT_CALL={exit_number()}']) for name,kind in PROBES.items()}

def recovery(out,prefix):
    source=ROOT/'labs/lab5-elf/recovery/variant.S'
    paths={name:raw_input(source,'variant-'+name,out,prefix,
            [f'-DOSLAB_EXIT_STATUS={status}',f'-DOSLAB_SYS_EXIT={exit_number()}']) for name,status in [('a',33),('b',66)]}
    a,b=[paths[n].read_bytes() for n in ('a','b')];ar,br=loads(a),loads(b)
    if ar!=br:raise ValueError('指令复用A/B的program headers不同')
    chunks=lambda data,rows:[data[r[2]:r[2]+r[5]] for r in rows]
    ac,bc=chunks(a,ar),chunks(b,br)
    if ac[0]==bc[0] or ac[1:]!=bc[1:]:raise ValueError('A/B必须只改变实际RX指令、保留其余load字节')
    return paths
