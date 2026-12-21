"""读取完整校验后的 MiniFS 镜像，列出文件、查看元数据或提取内容。

用 --course 按清单读取课程镜像，或用 --image 和容量参数读取自己的镜像。"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import sys

from tools.minifs import Capacity, FileRecord, MiniFSError, MiniFSImage, parse_image
from tools.minifs.cli import add_image_arguments, image_input


def _record_metadata(record: FileRecord) -> dict[str, int | str]:
    return {
        "index": record.index,
        "name": record.text_name,
        "file_length": record.file_length,
        "slot_offset": record.slot_offset,
        "slot_capacity": record.slot_capacity,
    }


def print_slots(image: MiniFSImage, capacity: Capacity) -> None:
    """完整校验之后，按目录下标列出每个槽。空文件有名字，空槽没有。"""
    files = {entry.index: entry for entry in image.records}
    offset = image.header.data_offset
    print(" 槽   起点(字节)    容量(字节)    长度(字节)  文件名")
    for slot, size in enumerate(capacity.sizes):
        entry = files.get(slot)
        length = str(entry.file_length) if entry else "-"
        name = entry.text_name if entry else "空闲"
        print(f"{slot:3} {offset:12}  {size:12}  {length:>12}  {name}")
        offset += size


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    add_image_arguments(parser)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("table", help="查看全部槽，区分空文件和空闲槽")
    commands.add_parser("list", help="列出镜像信息及所有已用目录项")
    stat = commands.add_parser("stat", help="查看指定文件的元数据")
    stat.add_argument("name")
    extract = commands.add_parser("extract", help="将指定文件提取到尚不存在的路径")
    extract.add_argument("name")
    extract.add_argument("--output", required=True, type=Path)
    args = parser.parse_args(argv)

    try:
        path, capacity = image_input(args)
        image = parse_image(path.read_bytes(), capacity=capacity)
        if args.command == "table":
            print_slots(image, capacity)
            return 0
        if args.command == "list":
            result = {
                "entry_count": image.header.entry_count,
                "slot_size": image.header.slot_size,
                "data_offset": image.header.data_offset,
                "image_size": image.header.image_size,
                "files": [_record_metadata(record) for record in image.records],
            }
        else:
            record = image.lookup(args.name)
            if record is None:
                raise ValueError(f"file not found: {args.name}")
            result = _record_metadata(record)
            if args.command == "extract":
                # Exclusive creation also refuses the image path, an existing
                # hard link, and a symlink to it: no output can overwrite input.
                with args.output.open("xb") as stream:
                    stream.write(image.read_file(record.name))
                result["output"] = str(args.output)
    except (MiniFSError, ValueError, OSError) as error:
        print(f"minifs-view: {error}", file=sys.stderr)
        return 2

    print(json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
