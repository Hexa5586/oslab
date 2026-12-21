"""Validate the static user ELF subset and the course RV64 ISA profile."""

from __future__ import annotations

from dataclasses import dataclass
import json
from pathlib import Path
import re
import struct


_EHDR = struct.Struct("<16sHHIQQQIHHHHHH")
_PHDR = struct.Struct("<IIQQQQQQ")
_SHDR = struct.Struct("<IIQQQQIIQQ")
_SHT_RISCV_ATTRIBUTES = 0x70000003
_PAGE = 4096
_FIRST_USER_PAGE = 0x10000
_STACK_GUARD = 0x3FFFFDF000
_DEVICE_PAGES = (0x101000, 0x10000000)  # RTC、UART
_PT_LOAD = 1
_PT_DYNAMIC = 2
_PT_INTERP = 3
_ET_EXEC = 2
_EM_RISCV = 243
_EF_RISCV_FLOAT_ABI = 0x6
_EF_RISCV_VECTOR_ABI = 0x700


@dataclass(frozen=True)
class ElfCheckResult:
    ok: bool
    code: str
    message: str


def _failure(code: str, message: str) -> ElfCheckResult:
    return ElfCheckResult(False, code, message)


def _allowed_program_headers() -> set[int]:
    root = Path(__file__).resolve().parents[4]
    contract = root / "labs/lab5-elf/assets/user-elf.json"
    try:
        names = json.loads(contract.read_text(encoding="utf-8"))["elf64"]["allowed_program_header_types"]
    except (OSError, KeyError, TypeError, json.JSONDecodeError) as exc:
        raise RuntimeError(f"cannot load public user ELF contract at {contract}") from exc
    values = {"PT_NULL": 0, "PT_LOAD": 1, "PT_PHDR": 6, "PT_GNU_STACK": 0x6474E551}
    return {values[name] for name in names}


def _sections(image: bytes, offset: int, size: int, count: int):
    """构建时的指令检查可以借助节表。普通装载只用程序头。"""
    if not offset or size != _SHDR.size or offset + size * count > len(image):
        return
    for index in range(count):
        section = _SHDR.unpack_from(image, offset + size * index)
        pos, length = section[4:6]
        if length and pos + length <= len(image):
            yield section


def _arch_string(image: bytes, sections) -> str | None:
    # 用户数据里也可能恰好有 rv32 或 rv64 字样。只从属性节里读编译器留下的名字。
    for section in sections:
        if section[1] == _SHT_RISCV_ATTRIBUTES:
            start, length = section[4:6]
            match = re.search(rb"rv(?:32|64)[a-z0-9_]+(?=\0)", image[start:start + length])
            if match:
                return match[0].decode("ascii")
    return None


def _code_parts(image: bytes, sections, start: int, va: int, length: int):
    # 实验三的常量和指令在同一个 PT_LOAD 中。只反汇编属于这个段的代码节。
    found = False
    for section in sections:
        kind, flags, address, offset, size = section[1:6]
        if (kind == 1 and flags & 6 == 6  # PROGBITS，ALLOC 和 EXECINSTR
                and start <= offset and offset + size <= start + length
                and address - va == offset - start):
            found = True
            yield image[offset:offset + size]
    if not found:
        # 没有可用节表时，保留对程序头所指可执行区间的检查。
        yield image[start:start + length]


def _unsupported_arch(arch: str) -> tuple[str, str] | None:
    base = arch.split("_", 1)[0]
    if not base.startswith("rv64"):
        return "E_FORMAT", "architecture attribute is not RV64"
    letters = base[4:]
    if any(ext in letters for ext in "fdq") or "g" in letters:
        return "E_FLOAT", "architecture attribute enables floating-point extensions"
    if "v" in letters:
        return "E_VECTOR", "architecture attribute enables vector extensions"
    extensions = arch.split("_")[1:]
    for ext in extensions:
        if ext.startswith(("v", "zv")):
            return "E_VECTOR", f"unsupported ISA extension {ext}"
        if ext.startswith(("f", "d", "q", "zfh", "zfa")):
            return "E_FLOAT", f"unsupported ISA extension {ext}"
    return None


def _instruction_issue(payload: bytes) -> tuple[str, str] | None:
    """Recognize scalar FP and vector instruction encodings in executable bytes."""
    cursor = 0
    while cursor + 2 <= len(payload):
        half = int.from_bytes(payload[cursor:cursor + 2], "little")
        if half & 0x3 != 0x3:
            quadrant, funct3 = half & 0x3, (half >> 13) & 0x7
            if quadrant in (0, 2) and funct3 in (1, 5):
                return "E_FLOAT", "compressed floating-point load/store instruction"
            cursor += 2
            continue
        if cursor + 4 > len(payload):
            return None
        insn = int.from_bytes(payload[cursor:cursor + 4], "little")
        opcode, funct3 = insn & 0x7f, (insn >> 12) & 0x7
        if opcode in (0x43, 0x47, 0x4b, 0x4f, 0x53):
            return "E_FLOAT", "floating-point instruction in executable segment"
        if opcode == 0x57:
            return "E_VECTOR", "vector instruction in executable segment"
        if opcode in (0x07, 0x27):
            if funct3 in (2, 3, 4):
                return "E_FLOAT", "floating-point memory instruction in executable segment"
            if funct3 in (0, 5, 6, 7):
                return "E_VECTOR", "vector memory instruction in executable segment"
        cursor += 4
    return None


def inspect_elf(image: bytes) -> ElfCheckResult:
    """Return a stable, single-category diagnosis for a static RV64 executable."""
    if not isinstance(image, bytes) or len(image) < _EHDR.size:
        return _failure("E_FORMAT", "truncated ELF header")
    try:
        (ident, e_type, e_machine, version, entry, phoff, shoff, flags,
         ehsize, phentsize, phnum, shentsize, shnum, shstrndx) = _EHDR.unpack_from(image)
    except struct.error:
        return _failure("E_FORMAT", "malformed ELF header")
    if (ident[:7] != b"\x7fELF\x02\x01\x01" or e_type != _ET_EXEC
            or e_machine != _EM_RISCV or version != 1 or ehsize != _EHDR.size):
        return _failure("E_FORMAT", "expected ELF64 little-endian RISC-V ET_EXEC")
    if phentsize != _PHDR.size or not 1 <= phnum <= 16:
        return _failure("E_PHDR", "program-header entry size/count is outside the course profile limits")
    ph_end = phoff + phnum * phentsize
    if phoff < _EHDR.size or ph_end > len(image):
        return _failure("E_PHDR", "program-header table is outside the ELF file")
    try:
        headers = [_PHDR.unpack_from(image, phoff + index * phentsize) for index in range(phnum)]
    except struct.error:
        return _failure("E_PHDR", "malformed program-header table")
    allowed = _allowed_program_headers()
    for p_type, *_ in headers:
        if p_type in (_PT_INTERP, _PT_DYNAMIC):
            return _failure("E_DYNAMIC", "interpreter or dynamic-linking program header is forbidden")
        if p_type not in allowed:
            return _failure("E_PHDR", f"program-header type {p_type:#x} is not permitted by the course ELF profile")
    loads = [header for header in headers if header[0] == _PT_LOAD]
    if not loads:
        return _failure("E_PHDR", "at least one PT_LOAD is required")
    if flags & _EF_RISCV_FLOAT_ABI:
        return _failure("E_FLOAT", "ELF declares a floating-point calling convention")
    if flags & _EF_RISCV_VECTOR_ABI:
        return _failure("E_VECTOR", "ELF declares a vector calling convention")
    executable_segments = []
    previous_end = _FIRST_USER_PAGE
    for _, p_flags, p_offset, p_vaddr, _p_paddr, p_filesz, p_memsz, p_align in loads:
        if p_filesz > p_memsz or p_memsz == 0 or p_offset + p_filesz > len(image):
            return _failure("E_PHDR", "PT_LOAD file/memory extent is invalid")
        if p_align not in (0, 1) and (p_align & (p_align - 1) or p_vaddr % p_align != p_offset % p_align):
            return _failure("E_PHDR", "PT_LOAD alignment is invalid")
        if p_flags not in (4, 5, 6):
            return _failure("E_PHDR", "PT_LOAD permissions must be R, RX, or RW")
        if p_vaddr % _PAGE or p_vaddr < previous_end:
            return _failure("E_PHDR", "PT_LOAD start is unaligned, too low, or overlaps an earlier page")
        end = p_vaddr + p_memsz
        if end > _STACK_GUARD:
            return _failure("E_PHDR", "PT_LOAD extends beyond the user image range")
        if any(p_vaddr <= base < end for base in _DEVICE_PAGES):
            return _failure("E_PHDR", "PT_LOAD overlaps the RTC or UART page")
        previous_end = (end + _PAGE - 1) & -_PAGE
        if p_flags & 1:
            executable_segments.append((p_offset, p_vaddr, p_filesz))
    if entry % 2:
        return _failure("E_PHDR", "entry must be aligned to two bytes")
    if not any(start <= entry < start + filesz
               for _, pflags, _, start, _, filesz, _, _ in loads if pflags & 1):
        return _failure("E_PHDR", "entry is outside executable PT_LOAD file bytes")
    sections = list(_sections(image, shoff, shentsize, shnum))
    arch = _arch_string(image, sections)
    if arch is not None:
        issue = _unsupported_arch(arch)
        if issue:
            return _failure(*issue)
    for segment in executable_segments:
        for payload in _code_parts(image, sections, *segment):
            issue = _instruction_issue(payload)
            if issue:
                return _failure(*issue)
    return ElfCheckResult(True, "OK", "ELF satisfies the static RV64 user profile")
