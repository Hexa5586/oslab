#!/usr/bin/env python3
"""读取内核 ELF，为 boot/start.S 写一张启动映射表。

第一次链接先给表留出等长的空间。知道各段地址后，再把描述符填进去重新链接。
两个 ELF 的装载范围和权限应该相同。页表项由启动汇编在开机时填写。
"""
from __future__ import annotations

from dataclasses import dataclass
from mmap import ACCESS_READ, mmap
from pathlib import Path
import struct
import tomllib


PAGE_SIZE = 4096
DESCRIPTOR_BYTES = 5 * 8
DESCRIPTOR_STORAGE_BYTES = 1280

# 左边是 ELF 的 p_flags，右边是 Sv39 的叶子权限。提前置 A，可写页还要置 D。
PTE_R_ONLY, PTE_RX, PTE_RW = 0x043, 0x04B, 0x0C7
LEAF_FLAGS = {4: PTE_R_ONLY, 5: PTE_RX, 6: PTE_RW}


class PageTableError(ValueError):
    """保留错误编号，方便在构建记录中查找失败的一步。"""

    def __init__(self, code: str, message: str):
        super().__init__(f"{code}: {message}")
        self.code = code


@dataclass(frozen=True)
class KernelImage:
    """构造映射只用到链接符号和可装载段的范围、权限。"""

    symbols: dict[str, int]
    loads: list[dict[str, int]]


@dataclass(frozen=True)
class Mapping:
    """一条描述符把 [vstart, vend) 映射到从 pstart 开始的物理地址。"""

    name: str
    vstart: int
    pstart: int
    vend: int
    flags: int
    max_leaf_shift: int


def _symbol(elf: KernelImage, name: str) -> int:
    try:
        return elf.symbols[name]
    except KeyError as error:
        raise PageTableError("E_SYMBOL", f"missing linker symbol {name}") from error


def _page_end(address: int) -> int:
    """把区间右端点向上对齐。若已在页边界上，不额外加一页。"""
    return (address + PAGE_SIZE - 1) & -PAGE_SIZE


def _image_pt_load_range(
    virtual: int,
    physical: int,
    memory_size: int,
    image_virtual: tuple[int, int],
    image_physical: tuple[int, int],
    direct_offset: int,
) -> tuple[int, int]:
    """映射覆盖整个 PT_LOAD，包括 BSS。扩展到页边界后还要落在镜像区内。"""
    physical_start = physical & -PAGE_SIZE
    physical_end = _page_end(physical + memory_size)
    if (
        virtual - physical != direct_offset
        or virtual < image_virtual[0]
        or virtual + memory_size > image_virtual[1]
        or physical_start < image_physical[0]
        or physical_end > image_physical[1]
    ):
        raise PageTableError(
            "E_IMAGE_LOAD",
            "image PT_LOAD or its rounded 4 KiB coverage escapes the kernel image reservation",
        )
    return physical_start, physical_end


def _read_tables(raw: mmap) -> KernelImage:
    """直接在文件映射上查表。这里不复制代码段、ramdisk 和测试输入。"""
    if raw[:6] != b"\x7fELF\x02\x01":
        raise PageTableError("E_ELF", "expected little-endian ELF64 input")
    header = struct.unpack_from("<HHIQQQIHHHHHH", raw, 16)
    e_phoff, e_shoff = header[4:6]
    e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx = header[8:]
    sections = [
        struct.unpack_from("<IIQQQQIIQQ", raw, e_shoff + index * e_shentsize)
        for index in range(e_shnum)
    ]

    def strings(section_index: int) -> bytes:
        offset, size = sections[section_index][4:6]
        return raw[offset : offset + size]

    def string(blob: bytes, offset: int) -> str:
        end = blob.find(b"\0", offset)
        if end < 0:
            raise PageTableError("E_ELF", "unterminated ELF string")
        return blob[offset:end].decode("utf-8", errors="strict")

    names = strings(e_shstrndx)
    symbols: dict[str, int] = {}
    for section in sections:
        if section[0]:
            string(names, section[0])  # 也检查节名在字符串表中完整结束。
        if section[1] != 2 or not section[9]:  # 只遍历 SHT_SYMTAB。
            continue
        string_table = strings(section[6])
        start, size = section[4:6]
        for offset in range(start, start + size, section[9]):
            name, _, _, _, value, _ = struct.unpack_from("<IBBHQQ", raw, offset)
            if name:
                symbols[string(string_table, name)] = value

    loads = []
    for index in range(e_phnum):
        kind, flags, _, virtual, physical, file_size, memory_size, _ = struct.unpack_from(
            "<IIQQQQQQ", raw, e_phoff + index * e_phentsize
        )
        if kind == 1:  # PT_LOAD
            loads.append({
                "virtual": virtual,
                "physical": physical,
                "file_size": file_size,
                "memory_size": memory_size,
                "flags": flags,
            })
    return KernelImage(symbols, loads)


def read_elf(path: Path) -> KernelImage:
    """读取本工程链接的内核。用户 ELF 由学生在实验五单独装载。"""
    if path.stat().st_size < 64:
        raise PageTableError("E_ELF", "expected little-endian ELF64 input")
    with path.open("rb") as source, mmap(source.fileno(), 0, access=ACCESS_READ) as raw:
        return _read_tables(raw)


def mappings(elf: KernelImage, layout: dict) -> list[Mapping]:
    """按启动汇编处理各段的顺序，列出虚拟地址、物理地址和权限。"""
    offset = layout["direct_offset"]
    image_v = (_symbol(elf, "__kernel_image_start"), _symbol(elf, "__kernel_image_end"))
    image_p = (_symbol(elf, "__kernel_image_phys_start"), _symbol(elf, "__kernel_image_phys_end"))
    result: list[Mapping] = []

    def add_pair(name, vstart, pstart, vend, flags, shift=12, identity=True):
        # 启动代码先建高半区映射，再让部分恒等映射复用刚建好的 L0 表。
        if (vstart | pstart | vend) & (PAGE_SIZE - 1) or vend <= vstart or vstart - pstart != offset:
            raise PageTableError("E_MAPPING_RANGE", f"invalid {name} range")
        pend = pstart + (vend - vstart)
        if not layout["ram_start"] <= pstart < pend <= layout["ram_end"]:
            raise PageTableError("E_RAM_RANGE", f"{name} escapes course RAM")
        result.append(Mapping(name + "-high", vstart, pstart, vend, flags, shift))
        if identity:
            result.append(Mapping(name + "-identity", pstart, pstart, pend, flags, shift))

    for name in ("rtc", "uart"):
        start = layout[name + "_start"] & -PAGE_SIZE
        end = _page_end(layout[name + "_end"])
        result.append(Mapping(name + "-mmio", start, start, end, PTE_RW, 12))

    # 同一幅内核镜像里，代码、常量、可写数据和临时栈各有各的权限。
    image_loads = [
        p for p in elf.loads
        if p["memory_size"] and image_p[0] <= p["physical"] < image_p[1]
    ]
    if not any(p["physical"] == image_p[0] and p["flags"] & 7 == 5 for p in image_loads):
        raise PageTableError("E_TEXT_LOAD", "physical kernel entry must have an executable PT_LOAD")
    for index, p in enumerate(image_loads):
        start, end = _image_pt_load_range(
            p["virtual"], p["physical"], p["memory_size"], image_v, image_p, offset
        )
        try:
            flags = LEAF_FLAGS[p["flags"] & 7]
        except KeyError:
            raise PageTableError("E_PERMISSIONS", "kernel PT_LOAD must be RX, R or RW") from None
        add_pair(f"image-{index}", start + offset, start, end + offset, flags, shift=21)

    # 栈、堆和启动页表都需要可写的空间，这些空间不必逐字节存入 ELF 文件。
    for name, end_symbol, shift in (
        ("kernel_stack", "__kernel_stack_end", 12),
        ("kernel_heap", "__kernel_heap_reserved_end", 21),
        ("boot_page_tables", "__boot_page_tables_end", 12),
    ):
        vstart = _symbol(elf, "__" + name + "_start")
        vend = _symbol(elf, end_symbol)
        pstart = _symbol(elf, "__" + name + "_phys_start")
        if name == "boot_page_tables" and (pstart, pstart + vend - vstart) != (
            layout["table_start"], layout["table_end"]
        ):
            raise PageTableError("E_TABLE_RESERVATION", "boot tables disagree with the fixed layout")
        add_pair(name, vstart, pstart, vend, PTE_RW, shift)

    # 从 PT_LOAD 算出需要映射的页。预留了 36 MiB，并不意味着 ramdisk 用满了 36 MiB。
    for name, flags in (("ramdisk", 6), ("testcase_api", 5), ("testcase_elf", 4)):
        vstart = _symbol(elf, "__" + name + "_start")
        pstart = _symbol(elf, "__" + name + "_phys_start")
        limit = _symbol(elf, "__" + name + "_end")
        loads = [
            p for p in elf.loads
            if p["virtual"] == vstart and p["physical"] == pstart and p["file_size"]
        ]
        if not loads:
            continue
        if len(loads) != 1:
            raise PageTableError("E_RESOURCE_LOAD", f"expected one {name} PT_LOAD")
        p = loads[0]
        end = _page_end(vstart + p["memory_size"])
        if p["flags"] & 7 != flags or end > limit or p["file_size"] > p["memory_size"]:
            raise PageTableError("E_RESOURCE_LOAD", f"{name} exceeds its slot or has wrong permissions")
        # 测试代码和输入只映射到高半区。ramdisk 还保留恒等映射。
        add_pair(name, vstart, pstart, end, LEAF_FLAGS[flags], shift=21, identity=name == "ramdisk")

    # 按虚拟地址检查交叠，返回时仍按原来的建表顺序排列。
    intervals = sorted((m.vstart, m.vend) for m in result)
    if any(a[1] > b[0] for a, b in zip(intervals, intervals[1:])):
        raise PageTableError("E_OVERLAP", "boot mapping ranges overlap")
    return result


def generate_placeholder(output: Path) -> None:
    """先留足描述符的空间，避免第二次链接时把后面的代码往后挤。"""
    lines = [
        "/* 第一次链接暂时留空。各段地址确定后，填入 page_table_map.S。 */",
        '    .section .text.physical_entry,"ax",@progbits',
        "    .balign 8",
        "    .globl __oslab_boot_map_begin",
        "__oslab_boot_map_begin:",
        f"    .space {DESCRIPTOR_STORAGE_BYTES}",
        "    .globl __oslab_boot_map_end",
        "__oslab_boot_map_end:",
        '    .section .note.GNU-stack,"",@progbits',
        "",
    ]
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text("\n".join(lines))


def _describe(m: Mapping, image: KernelImage) -> str:
    """给汇编里的每行数字配上区域名和读写权限。"""
    region, alias = m.name.rsplit("-", 1)
    mode = {"mmio": "设备恒等映射", "high": "高半区", "identity": "恒等映射"}[alias]
    access = {PTE_R_ONLY: "R", PTE_RX: "RX", PTE_RW: "RW"}[m.flags]
    names = {
        "uart": "串口",
        "rtc": "实时时钟",
        "kernel_stack": "正式内核栈",
        "kernel_heap": "固定内核堆",
        "boot_page_tables": "启动页表",
        "ramdisk": "MiniFS 镜像",
        "testcase_api": "测试代码",
        "testcase_elf": "课程输入目录",
    }
    if m.pstart == image.symbols.get("__boot_temp_stack_phys_start"):
        name = "临时栈"
    elif region.startswith("image-"):
        name = {"RX": "内核代码", "R": "内核只读数据", "RW": "内核可写数据"}[access]
    else:
        name = names.get(region, region)
    return f"    /* {m.name}  {name}，{mode}，{access}，共 {(m.vend - m.vstart) // 1024} KiB */"


def generate(elf_path: Path, layout_path: Path, output: Path) -> list[Mapping]:
    """把这一轮的描述符交给链接器，保留同一份内容供最终链接后逐项核对。"""
    image = read_elf(elf_path)
    result = mappings(image, tomllib.loads(layout_path.read_text()))
    used = len(result) * DESCRIPTOR_BYTES
    if used > DESCRIPTOR_STORAGE_BYTES:
        raise PageTableError("E_DESCRIPTOR_STORAGE", "too many boot descriptors")

    lines = [
        "/* boot/start.S 从每行 .quad 读取五个数，依次放进 s4 到 s8。 */",
        "/* 虚拟起址、物理起址、虚拟结束地址（不含）、叶子权限、允许的最大页内偏移位数。 */",
        "/* 12 只用 4 KiB 页。21 允许在地址对齐且剩余长度足够时用 2 MiB 页。 */",
        '    .section .text.physical_entry,"ax",@progbits',
        "    .balign 8",
        "    .globl __oslab_boot_map_begin",
        "__oslab_boot_map_begin:",
    ]
    for m in result:
        lines.append(_describe(m, image))
        lines.append(
            f"    .quad 0x{m.vstart:016x}, 0x{m.pstart:016x}, 0x{m.vend:016x}, "
            f"0x{m.flags:03x}, {m.max_leaf_shift}"
        )
    lines += [
        "    .globl __oslab_boot_map_end",
        "__oslab_boot_map_end:",
        f"    .space {DESCRIPTOR_STORAGE_BYTES - used}",
        '    .section .note.GNU-stack,"",@progbits',
        "",
    ]
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text("\n".join(lines))
    return result
