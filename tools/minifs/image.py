"""完整校验并只读查看 MiniFS v2 镜像。

镜像包含目录项和数据槽的几何。可仅按镜像声明校验格式，
也可传入清单中的实际容量，核对所需布局。"""

from __future__ import annotations

from dataclasses import dataclass
import struct


MAGIC = bytes.fromhex("4f534c4246533200")
VERSION = 2
HEADER_SIZE = 64
ENTRY_SIZE = 64
NAME_BYTES = 48
ALIGNMENT = 4096
TABLE_OFFSET = 64
FREE = 0
USED = 1
U32_MAX = (1 << 32) - 1
U64_MAX = (1 << 64) - 1

_HEADER = struct.Struct("<8sHHHHIIQQQIIQ")
_ENTRY = struct.Struct("<BBHI48sII")


class MiniFSError(ValueError):
    """Malformed image, with a stable diagnostic code and byte offset."""

    def __init__(self, code: str, offset: int, detail: str) -> None:
        super().__init__(f"{code} at byte {offset}: {detail}")
        self.code = code
        self.offset = offset
        self.detail = detail


@dataclass(frozen=True, slots=True)
class Capacity:
    """镜像的显式容量，由对应配置或测试输入给出。"""

    entry_count: int
    slot_size: int
    slot_sizes: tuple[int, ...] | None = None

    @property
    def sizes(self) -> tuple[int, ...]:
        return self.slot_sizes or (self.slot_size,) * self.entry_count

    def __post_init__(self) -> None:
        if type(self.entry_count) is not int or not 1 <= self.entry_count <= U32_MAX:
            raise ValueError("entry_count must be a nonzero u32")
        if type(self.slot_size) is not int or not ALIGNMENT <= self.slot_size <= U32_MAX:
            raise ValueError("slot_size must be a u32 of at least one page")
        if self.slot_size % ALIGNMENT:
            raise ValueError("slot_size must be page aligned")
        if self.slot_sizes is not None:
            if len(self.slot_sizes) != self.entry_count:
                raise ValueError("slot_sizes must contain one capacity per entry")
            for size in self.slot_sizes:
                if type(size) is not int or not ALIGNMENT <= size <= U32_MAX or size % ALIGNMENT:
                    raise ValueError("each slot capacity must be a page-aligned u32")


@dataclass(frozen=True, slots=True)
class Header:
    entry_count: int
    slot_size: int
    data_offset: int
    image_size: int


@dataclass(frozen=True, slots=True)
class FileRecord:
    index: int
    name: bytes
    file_length: int
    slot_offset: int
    slot_capacity: int

    @property
    def text_name(self) -> str:
        return self.name.decode("ascii")


@dataclass(frozen=True, slots=True)
class MiniFSImage:
    """Validated image snapshot; only each file's declared prefix is readable."""

    header: Header
    records: tuple[FileRecord, ...]
    _raw: bytes

    def lookup(self, name: str | bytes) -> FileRecord | None:
        key = _lookup_name(name)
        return next((record for record in self.records if record.name == key), None)

    def read_file(self, name: str | bytes) -> bytes:
        record = self.lookup(name)
        if record is None:
            raise KeyError(name)
        return self._raw[record.slot_offset : record.slot_offset + record.file_length]


def _fail(code: str, offset: int, detail: str) -> None:
    raise MiniFSError(code, offset, detail)


def _add_u64(a: int, b: int, offset: int) -> int:
    value = a + b
    if value > U64_MAX:
        _fail("RANGE_OVERFLOW", offset, "u64 addition overflow")
    return value


def _mul_u64(a: int, b: int, offset: int) -> int:
    value = a * b
    if value > U64_MAX:
        _fail("RANGE_OVERFLOW", offset, "u64 multiplication overflow")
    return value


def _valid_name(name: bytes) -> bool:
    if not 1 <= len(name) <= NAME_BYTES:
        return False
    first = name[0]
    if not (48 <= first <= 57 or 65 <= first <= 90 or 97 <= first <= 122):
        return False
    return all(
        48 <= byte <= 57
        or 65 <= byte <= 90
        or 97 <= byte <= 122
        or byte in (46, 95, 45)
        for byte in name[1:]
    )


def _lookup_name(name: str | bytes) -> bytes:
    if isinstance(name, str):
        try:
            raw = name.encode("ascii")
        except UnicodeEncodeError as error:
            raise ValueError("MiniFS names must be ASCII") from error
    elif isinstance(name, bytes):
        raw = name
    else:
        raise TypeError("name must be str or bytes")
    if not _valid_name(raw):
        raise ValueError("invalid flat MiniFS name")
    return raw


def parse_image(data: bytes | bytearray | memoryview, *, capacity: Capacity | None = None) -> MiniFSImage:
    """Reject a malformed image entirely, then expose an immutable file view.

    Without ``capacity``, validate only the wire format and its own geometry.
    Callers can pass the capacity from their input manifest to reject a
    different, otherwise valid layout.
    """

    if capacity is not None and not isinstance(capacity, Capacity):
        raise TypeError("capacity must be a Capacity or None")
    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise TypeError("data must be bytes-like")
    raw = bytes(data)
    if len(raw) < HEADER_SIZE:
        _fail("TRUNCATED_HEADER", len(raw), "header needs 64 bytes")

    (
        magic, version, header_size, entry_size, name_bytes,
        entry_count, slot_size, table_offset, data_offset, image_size,
        flags, reserved0, reserved1,
    ) = _HEADER.unpack_from(raw)
    if magic != MAGIC:
        _fail("BAD_MAGIC", 0, "magic mismatch")
    if version != VERSION:
        _fail("BAD_VERSION", 8, f"expected {VERSION}, found {version}")
    if (header_size, entry_size, name_bytes, table_offset) != (
        HEADER_SIZE, ENTRY_SIZE, NAME_BYTES, TABLE_OFFSET,
    ):
        _fail("BAD_FIXED_FIELD", 10, "fixed layout field mismatch")
    if flags or reserved0 or reserved1:
        _fail("HEADER_RESERVED", 48, "header flags/reserved fields must be zero")
    if entry_count == 0 or slot_size < ALIGNMENT or slot_size % ALIGNMENT:
        _fail("BAD_CAPACITY", 16, "invalid encoded capacity")
    if capacity is not None and (entry_count, slot_size) != (capacity.entry_count, capacity.slot_size):
        _fail("PROFILE_MISMATCH", 16, "image capacity differs from explicit profile")

    table_end = _add_u64(TABLE_OFFSET, _mul_u64(entry_count, ENTRY_SIZE, 16), 24)
    aligned_end = _add_u64(table_end, (-table_end) % ALIGNMENT, 32)
    if data_offset != aligned_end:
        _fail("BAD_DATA_OFFSET", 32, f"expected {aligned_end}, found {data_offset}")
    if data_offset > image_size or table_end > len(raw):
        _fail("BAD_IMAGE_SIZE", 40, "directory or data exceeds image")
    if len(raw) != image_size:
        _fail("IMAGE_LENGTH", min(len(raw), image_size), "exact image length required")
    if any(raw[table_end:data_offset]):
        _fail("PADDING_NONZERO", table_end, "alignment padding must be zero")

    records: list[FileRecord] = []
    seen: set[bytes] = set()
    next_slot = data_offset
    for index in range(entry_count):
        offset = TABLE_OFFSET + index * ENTRY_SIZE
        entry = raw[offset : offset + ENTRY_SIZE]
        state, name_length, entry_reserved, file_length, name_field, slot_offset, slot_capacity = _ENTRY.unpack(entry)
        if slot_capacity < ALIGNMENT or slot_capacity % ALIGNMENT:
            _fail("BAD_SLOT_CAPACITY", offset + 60, "slot capacity must be page aligned")
        if slot_offset != next_slot:
            _fail("BAD_SLOT_OFFSET", offset + 56, "slots must be contiguous in entry order")
        next_slot = _add_u64(slot_offset, slot_capacity, offset + 60)
        if next_slot > image_size:
            _fail("SLOT_RANGE", offset + 56, "slot exceeds image")
        if capacity is not None and capacity.slot_sizes is not None and slot_capacity != capacity.slot_sizes[index]:
            _fail("PROFILE_MISMATCH", offset + 60, "slot differs from explicit profile")
        if state == FREE:
            if any(entry[:56]):
                _fail("FREE_ENTRY_NONZERO", offset, "free entry metadata must be zero; geometry is retained")
            continue
        if state != USED:
            _fail("BAD_ENTRY_STATE", offset, "unsupported entry state")
        if entry_reserved:
            _fail("ENTRY_RESERVED", offset + 2, "entry reserved bytes must be zero")
        if not 1 <= name_length <= NAME_BYTES:
            _fail("BAD_NAME_LENGTH", offset + 1, "invalid name length")
        name = name_field[:name_length]
        if not _valid_name(name):
            _fail("BAD_NAME", offset + 8, "invalid flat ASCII name")
        if any(name_field[name_length:]):
            _fail("NAME_TAIL_NONZERO", offset + 8 + name_length, "unused name bytes must be zero")
        if file_length > slot_capacity:
            _fail("FILE_TOO_LARGE", offset + 4, "file length exceeds slot")
        if name in seen:
            _fail("DUPLICATE_NAME", offset + 8, "used names must be unique")
        seen.add(name)
        records.append(FileRecord(index, name, file_length, slot_offset, slot_capacity))

    if next_slot != image_size:
        _fail("BAD_IMAGE_SIZE", 40, "image must end exactly after its last slot")
    return MiniFSImage(Header(entry_count, slot_size, data_offset, image_size), tuple(records), raw)
