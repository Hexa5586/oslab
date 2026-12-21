"""Build a deterministic minifs-v2 MiniFS image from an explicit TOML manifest.

The manifest supplies capacity; no fixture or production profile is implicit.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import os
from pathlib import Path
import re
import sys
import tempfile
import tomllib

from tools.minifs import Capacity, parse_image
from tools.minifs import image as wire


MANIFEST_FORMAT = "oslab.minifs.mkfs-input.v2"
_NAME = re.compile(rb"[A-Za-z0-9][A-Za-z0-9._-]{0,47}\Z")


class MkfsError(ValueError):
    """Invalid input manifest or source file."""


@dataclass(frozen=True, slots=True)
class InputFile:
    name: bytes
    data: bytes
    slot: int | None = None


@dataclass(frozen=True, slots=True)
class MkfsPlan:
    capacity: Capacity
    files: tuple[InputFile, ...]


def _table(value: object, expected: set[str], label: str) -> dict:
    if not isinstance(value, dict) or set(value) != expected:
        raise MkfsError(f"{label}: expected exactly {sorted(expected)}")
    return value


def _source(base: Path, value: object, label: str, slot_size: int) -> bytes:
    if not isinstance(value, str) or "\\" in value or value.startswith("/"):
        raise MkfsError(f"{label}: source must be a relative POSIX path")
    parts = value.split("/")
    if any(part in ("", ".", "..") for part in parts):
        raise MkfsError(f"{label}: source must not contain empty or dot components")
    path = base.joinpath(*parts)
    try:
        resolved = path.resolve(strict=True)
        if not resolved.is_relative_to(base) or not resolved.is_file():
            raise MkfsError(f"{label}: source must be a file inside manifest directory")
        if resolved.stat().st_size > slot_size:
            raise MkfsError(f"{label}: file exceeds slot_size")
        data = resolved.read_bytes()
        if len(data) > slot_size:
            raise MkfsError(f"{label}: file exceeds slot_size")
        return data
    except OSError as error:
        raise MkfsError(f"{label}: cannot read source: {error}") from error


def read_layout(path: str | os.PathLike[str]) -> tuple[Capacity, list]:
    """只读清单。检查镜像时不需要重新编译、打开清单里的源文件。"""

    manifest = Path(path)
    try:
        document = tomllib.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, tomllib.TOMLDecodeError) as error:
        raise MkfsError(f"manifest: {error}") from error
    sizes = document.pop("slot_sizes", None)
    if sizes is not None and not isinstance(sizes, list):
        raise MkfsError("slot_sizes: expected an array of capacities")
    root = _table(document, {"schema_version", "format", "entry_count", "slot_size", "files"}, "manifest")
    if type(root["schema_version"]) is not int or root["schema_version"] != 1:
        raise MkfsError("schema_version: expected integer 1")
    if root["format"] != MANIFEST_FORMAT:
        raise MkfsError(f"format: expected {MANIFEST_FORMAT}")
    try:
        capacity = Capacity(root["entry_count"], root["slot_size"], tuple(sizes) if sizes is not None else None)
    except ValueError as error:
        raise MkfsError(f"capacity: {error}") from error
    entries = root["files"]
    if not isinstance(entries, list):
        raise MkfsError("files: expected an array of tables")
    if len(entries) > capacity.entry_count:
        raise MkfsError("files: too many files for entry_count")
    return capacity, entries


def load_manifest(path: str | os.PathLike[str]) -> MkfsPlan:
    """Read all inputs before any output is written."""

    capacity, entries = read_layout(path)
    base = Path(path).resolve().parent
    files: list[InputFile] = []
    seen: set[bytes] = set()
    used_slots: set[int] = set()
    for index, entry in enumerate(entries):
        label = f"files[{index}]"
        slot = entry.get("slot", index) if isinstance(entry, dict) else index
        if type(slot) is not int or not 0 <= slot < capacity.entry_count or slot in used_slots:
            raise MkfsError(f"{label}: invalid or duplicate slot")
        used_slots.add(slot)
        if isinstance(entry, dict):
            entry = {key: value for key, value in entry.items() if key != "slot"}
        item = _table(entry, {"name", "source"}, label)
        if not isinstance(item["name"], str):
            raise MkfsError(f"{label}.name: expected ASCII string")
        try:
            name = item["name"].encode("ascii")
        except UnicodeEncodeError as error:
            raise MkfsError(f"{label}.name: expected ASCII string") from error
        if _NAME.fullmatch(name) is None:
            raise MkfsError(f"{label}.name: invalid flat MiniFS name")
        if name in seen:
            raise MkfsError(f"{label}.name: duplicate name")
        seen.add(name)
        data = _source(base, item["source"], f"{label}.source", capacity.sizes[slot])
        files.append(InputFile(name, data, slot))
    return MkfsPlan(capacity, tuple(files))


def build_image(plan: MkfsPlan) -> bytes:
    """Place files in manifest order and zero all unused bytes."""

    if not isinstance(plan, MkfsPlan):
        raise TypeError("plan must be MkfsPlan")
    capacity = plan.capacity
    if len(plan.files) > capacity.entry_count:
        raise MkfsError("files: too many files for entry_count")
    table_end = wire.TABLE_OFFSET + capacity.entry_count * wire.ENTRY_SIZE
    data_offset = (table_end + wire.ALIGNMENT - 1) // wire.ALIGNMENT * wire.ALIGNMENT
    image_size = data_offset + sum(capacity.sizes)
    if image_size > wire.U64_MAX:
        raise MkfsError("capacity: image_size exceeds u64")
    try:
        raw = bytearray(image_size)
    except (MemoryError, OverflowError) as error:
        raise MkfsError("capacity: image allocation failed") from error
    wire._HEADER.pack_into(
        raw, 0, wire.MAGIC, wire.VERSION, wire.HEADER_SIZE, wire.ENTRY_SIZE,
        wire.NAME_BYTES, capacity.entry_count, capacity.slot_size,
        wire.TABLE_OFFSET, data_offset, image_size, 0, 0, 0,
    )
    starts = []
    cursor = data_offset
    for index, size in enumerate(capacity.sizes):
        if cursor > wire.U32_MAX:
            raise MkfsError("slot offset exceeds u32")
        starts.append(cursor)
        wire._ENTRY.pack_into(raw, wire.TABLE_OFFSET + index * wire.ENTRY_SIZE,
                              wire.FREE, 0, 0, 0, bytes(48), cursor, size)
        cursor += size
    used_slots = set()
    for ordinal, item in enumerate(plan.files):
        index = ordinal if item.slot is None else item.slot
        if index in used_slots or not 0 <= index < capacity.entry_count:
            raise MkfsError("invalid or duplicate file slot")
        used_slots.add(index)
        if len(item.data) > capacity.sizes[index] or _NAME.fullmatch(item.name) is None:
            raise MkfsError(f"files[{index}]: invalid input")
        wire._ENTRY.pack_into(
            raw, wire.TABLE_OFFSET + index * wire.ENTRY_SIZE,
            wire.USED, len(item.name), 0, len(item.data),
            item.name.ljust(wire.NAME_BYTES, b"\0"), starts[index], capacity.sizes[index],
        )
        start = starts[index]
        raw[start : start + len(item.data)] = item.data
    result = bytes(raw)
    parse_image(result, capacity=capacity)
    return result


def build_from_manifest(path: str | os.PathLike[str]) -> bytes:
    return build_image(load_manifest(path))


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args(argv)
    try:
        plan = load_manifest(args.manifest)
        data = build_image(plan)
        output = args.output
        if not output.parent.is_dir():
            raise MkfsError("output: parent directory does not exist")
        descriptor, temporary = tempfile.mkstemp(prefix=f".{output.name}.", dir=output.parent)
        try:
            with os.fdopen(descriptor, "wb") as stream:
                stream.write(data)
            os.replace(temporary, output)
        finally:
            if os.path.exists(temporary):
                os.unlink(temporary)
    except (MkfsError, OSError) as error:
        print(f"mkfs: {error}", file=sys.stderr)
        return 2
    print(f"MINIFS_MKFS_OK files={len(plan.files)} bytes={len(data)} output={args.output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
