"""One-factor ELF metadata mutations; actual C input is supplied by build."""
import struct
U64_MAX=(1<<64)-1

def layout(seed: bytes) -> tuple[int, list[tuple[int, ...]]]:
    phoff = struct.unpack_from("<Q", seed, 32)[0]
    phnum = struct.unpack_from("<H", seed, 56)[0]
    phentsize = struct.unpack_from("<H", seed, 54)[0]
    if phentsize != 56 or phnum != 3:
        raise ValueError("C seed no longer has three ELF64 program headers")
    phdrs = [struct.unpack_from("<IIQQQQQQ", seed, phoff + i * phentsize)
             for i in range(phnum)]
    if [item[0] for item in phdrs] != [1, 1, 1]:
        raise ValueError("C seed no longer has three PT_LOAD headers")
    return phoff, phdrs


def mutate(seed: bytes, mutation: str) -> bytes:
    phoff, phdrs = layout(seed)
    result = bytearray(seed)
    if mutation == "truncate_header":
        return seed[:63]
    if mutation == "truncate_phdr":
        return seed[:phoff + 56 - 1]
    if mutation == "truncate_segment":
        return seed[:phdrs[2][2] + phdrs[2][5] - 1]
    if mutation == "overflow_memsz":
        struct.pack_into("<Q", result, phoff + 2 * 56 + 40, U64_MAX)
    elif mutation == "overlap_memsz":
        struct.pack_into("<Q", result, phoff + 56 + 40, 0x1001)
    elif mutation in ("reserved.rtc", "reserved.uart"):
        # 第三段原有 0x1009 字节。只移动段起点，分别让首字节和末尾九个字节碰到设备页。
        if phdrs[2][6] != 0x1009:
            raise ValueError("设备页检查需要长度为 0x1009 的数据段")
        start = 0x101000 if mutation == "reserved.rtc" else 0x0FFFF000
        struct.pack_into("<Q", result, phoff + 2 * 56 + 16, start)
    elif mutation == "entry_rodata":
        struct.pack_into("<Q", result, 24, phdrs[1][3])
    elif mutation == "entry.odd":
        # 同一份 RX 段，入口从第一字节移到第二字节，只有对齐不合要求。
        struct.pack_into("<Q", result, 24, phdrs[0][3] + 1)
    elif mutation == "entry.zero":
        # 保留入口、段长和访问权限，但整个代码段都要补零。
        struct.pack_into("<Q", result, phoff + 32, 0)
    elif mutation == "entry.padding":
        # 入口仍在同一个 RX 页内，却在 p_memsz 所指的范围外。
        if phdrs[0][6] > 0x800:
            raise ValueError("第一段必须在页内偏移 0x800 以前结束")
        struct.pack_into("<Q", result, 24, phdrs[0][3] + 0x800)
    elif mutation == "machine_x86_64":
        struct.pack_into("<H", result, 18, 62)
    elif mutation in ("phdr_interp", "phdr_dynamic", "phdr_tls", "phdr_unknown"):
        kinds = {"phdr_interp": 3, "phdr_dynamic": 2, "phdr_tls": 7,
                 "phdr_unknown": 0x70000001}
        struct.pack_into("<I", result, phoff + 56, kinds[mutation])
    else:
        raise ValueError(f"unknown corpus mutation {mutation}")
    return bytes(result)


def sectionless(seed: bytes) -> bytes:
    data = bytearray(seed)
    struct.pack_into("<Q", data, 40, 0)  # e_shoff
    struct.pack_into("<HHH", data, 58, 0, 0, 0)  # e_shentsize, e_shnum, e_shstrndx
    return bytes(data)


def section_poisoned(seed: bytes) -> bytes:
    data = bytearray(seed)
    struct.pack_into("<Q", data, 40, len(seed) + 4096)  # impossible section table
    struct.pack_into("<HHH", data, 58, 64, 1, 0)
    return bytes(data)


def assert_program_image_unchanged(seed: bytes, variant: bytes) -> None:
    if len(seed) != len(variant):
        raise ValueError("section variant changed ELF file length")
    allowed = set(range(40, 48)) | set(range(58, 64))
    if any(before != after and index not in allowed
           for index, (before, after) in enumerate(zip(seed, variant))):
        raise ValueError("section variant changed program header or load bytes")
    if seed[:40] != variant[:40] or seed[48:58] != variant[48:58]:
        raise ValueError("section variant changed ELF/program-header identity")
