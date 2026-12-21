"""只读检查 MiniFS 镜像，报告损坏字段、字节偏移和稳定错误码。

用 --course 按清单检查课程镜像，或用 --image 和容量参数检查自己的镜像。"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import struct
import sys

from tools.minifs import Capacity, MiniFSError, MiniFSImage, parse_image
from tools.minifs import image as wire
from tools.minifs.cli import add_image_arguments, image_input


@dataclass(frozen=True, slots=True)
class Diagnostic:
    code: str
    offset: int
    field: str
    detail: str

    def __str__(self) -> str:
        return f"{self.code} at byte {self.offset} ({self.field}): {self.detail}"


def _first_difference(raw: bytes, start: int, expected: bytes) -> int:
    return next((start + i for i, byte in enumerate(expected) if raw[start + i] != byte), start)


def _first_nonzero(raw: bytes, start: int, end: int) -> int:
    return next((i for i in range(start, end) if raw[i]), start)


def _entry_label(offset: int) -> tuple[int, int]:
    index = (offset - wire.TABLE_OFFSET) // wire.ENTRY_SIZE
    return index, wire.TABLE_OFFSET + index * wire.ENTRY_SIZE


def _diagnostic(raw: bytes, capacity: Capacity, error: MiniFSError) -> Diagnostic:
    """将解析器的诊断细化到具体字段，复用原校验结果。"""

    code, offset, detail = error.code, error.offset, error.detail
    field = "image"
    if code == "TRUNCATED_HEADER":
        field = "header"
    elif code == "BAD_MAGIC":
        offset = _first_difference(raw, 0, wire.MAGIC)
        field = "header.magic"
        detail = f"expected {wire.MAGIC.hex()}, found {raw[:8].hex()}"
    elif code == "BAD_VERSION":
        field = "header.version"
    elif code == "BAD_FIXED_FIELD":
        for start, width, expected, name in (
            (10, 2, wire.HEADER_SIZE, "header_size"),
            (12, 2, wire.ENTRY_SIZE, "entry_size"),
            (14, 2, wire.NAME_BYTES, "name_bytes"),
            (24, 8, wire.TABLE_OFFSET, "entry_table_offset"),
        ):
            actual = int.from_bytes(raw[start : start + width], "little")
            if actual != expected:
                offset, field = start, f"header.{name}"
                detail = f"expected {expected}, found {actual}"
                break
    elif code == "HEADER_RESERVED":
        offset = _first_nonzero(raw, 48, wire.HEADER_SIZE)
        name = "flags" if offset < 52 else "reserved0" if offset < 56 else "reserved1"
        field = f"header.{name}"
        detail = "must be zero"
    elif code in ("BAD_CAPACITY", "PROFILE_MISMATCH"):
        count = struct.unpack_from("<I", raw, 16)[0]
        slot = struct.unpack_from("<I", raw, 20)[0]
        if code == "BAD_CAPACITY":
            bad_count = count == 0
        else:
            bad_count = count != capacity.entry_count
        offset = 16 if bad_count else 20
        field = "header.entry_count" if bad_count else "header.slot_size"
        if code == "PROFILE_MISMATCH":
            expected = capacity.entry_count if bad_count else capacity.slot_size
            detail = f"profile expects {expected}, found {count if bad_count else slot}"
    elif code == "BAD_DATA_OFFSET":
        field = "header.data_offset"
    elif code == "BAD_IMAGE_SIZE":
        field = "header.image_size"
    elif code == "IMAGE_LENGTH":
        field = "image.length"
        declared = struct.unpack_from("<Q", raw, 40)[0]
        detail = f"header declares {declared} bytes, file contains {len(raw)}"
    elif code == "PADDING_NONZERO":
        table_end = wire.TABLE_OFFSET + capacity.entry_count * wire.ENTRY_SIZE
        data_offset = (table_end + wire.ALIGNMENT - 1) // wire.ALIGNMENT * wire.ALIGNMENT
        offset = _first_nonzero(raw, table_end, data_offset)
        field = "table.padding"
        detail = "alignment padding must be zero"
    elif code in ("FREE_ENTRY_NONZERO", "BAD_ENTRY_STATE", "ENTRY_RESERVED", "BAD_NAME_LENGTH",
                  "BAD_NAME", "NAME_TAIL_NONZERO", "FILE_TOO_LARGE", "DUPLICATE_NAME"):
        index, base = _entry_label(offset)
        if code == "FREE_ENTRY_NONZERO":
            offset = _first_nonzero(raw, base, base + 56)
            suffix = "state" if offset == base else "metadata"
            field = f"entry[{index}].{suffix}"
            detail = "free entry metadata must be zero"
        elif code == "BAD_ENTRY_STATE":
            field = f"entry[{index}].state"
        elif code == "ENTRY_RESERVED":
            positions = range(base + 2, base + 4)
            offset = next((position for position in positions if raw[position]), offset)
            field = f"entry[{index}].reserved0" if offset < base + 4 else f"entry[{index}].reserved1"
            detail = "must be zero"
        elif code == "BAD_NAME_LENGTH":
            field = f"entry[{index}].name_length"
        elif code == "BAD_NAME":
            length = raw[base + 1]
            name = raw[base + 8 : base + 8 + length]
            invalid = next((i for i, byte in enumerate(name) if not (
                (48 <= byte <= 57 or 65 <= byte <= 90 or 97 <= byte <= 122)
                or (i > 0 and byte in (46, 95, 45))
            )), 0)
            offset = base + 8 + invalid
            field = f"entry[{index}].name"
            detail = "invalid flat ASCII name"
        elif code == "NAME_TAIL_NONZERO":
            length = raw[base + 1]
            offset = _first_nonzero(raw, base + 8 + length, base + 56)
            field = f"entry[{index}].name_tail"
            detail = "unused name bytes must be zero"
        elif code == "FILE_TOO_LARGE":
            field = f"entry[{index}].file_length"
        elif code == "DUPLICATE_NAME":
            length = raw[base + 1]
            name = raw[base + 8 : base + 8 + length]
            first = next((prior for prior in range(index) if
                          raw[wire.TABLE_OFFSET + prior * wire.ENTRY_SIZE] == wire.USED
                          and raw[wire.TABLE_OFFSET + prior * wire.ENTRY_SIZE + 1] == length
                          and raw[wire.TABLE_OFFSET + prior * wire.ENTRY_SIZE + 8 :
                                  wire.TABLE_OFFSET + prior * wire.ENTRY_SIZE + 8 + length] == name), None)
            field = f"entry[{index}].name"
            detail = f"duplicates entry[{first}].name {name!r}"
    if code in ("BAD_SLOT_CAPACITY", "BAD_SLOT_OFFSET", "SLOT_RANGE"):
        index, base = _entry_label(offset)
        field = f"entry[{index}]." + ("capacity" if offset == base + 60 else "data_offset")
    return Diagnostic(code, offset, field, detail)


def check_image(data: bytes, *, capacity: Capacity) -> tuple[MiniFSImage | None, Diagnostic | None]:
    """Return a validated image or one actionable first-error diagnostic."""

    try:
        return parse_image(data, capacity=capacity), None
    except MiniFSError as error:
        return None, _diagnostic(data, capacity, error)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    add_image_arguments(parser)
    args = parser.parse_args(argv)
    try:
        path, capacity = image_input(args)
        data = path.read_bytes()
        image, diagnostic = check_image(data, capacity=capacity)
    except (ValueError, OSError) as error:
        print(f"MINIFS_FSCK_ERROR input: {error}", file=sys.stderr)
        return 2
    if diagnostic is not None:
        print(f"MINIFS_FSCK_ERROR {diagnostic}", file=sys.stderr)
        return 1
    assert image is not None
    print(f"MINIFS_FSCK_OK files={len(image.records)} entries={capacity.entry_count} bytes={len(data)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
