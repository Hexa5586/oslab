"""view 和 fsck 读取同一份镜像，按镜像以外的资料核对各槽容量。"""

import argparse
import json
from pathlib import Path

from tools.minifs import Capacity
from tools.minifs.mkfs import read_layout


COURSE_LAYOUT = Path(__file__).with_name("manifests") / "base-production.toml"


def add_image_arguments(parser: argparse.ArgumentParser) -> None:
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument("--course", action="store_true", help="按课程清单查看构建内核时链接的磁盘镜像")
    choice.add_argument("--image", type=Path, help="指定自己的镜像，同时给出目录项数和槽容量")
    parser.add_argument("--entry-count", type=int, help="目录项数")
    parser.add_argument("--slot-size", type=int, help="普通槽的字节数")
    parser.add_argument("--slot-sizes", help="各槽的字节数，用逗号隔开。容量不全相同时需指定")


def image_input(args: argparse.Namespace) -> tuple[Path, Capacity]:
    if args.course:
        if any(x is not None for x in (args.entry_count, args.slot_size, args.slot_sizes)):
            raise ValueError("--course 已经指定了槽数和容量。要另选容量，请用 --image 指定镜像。")
        from tools.course_paths import paths

        resources = paths.resources
        link = json.loads((resources / "link.json").read_text(encoding="utf-8"))
        if not isinstance(link, dict) or not isinstance(link.get("ramdisk"), str):
            raise ValueError("课程资源 link.json 中没有可用的 ramdisk 路径")
        capacity, _ = read_layout(COURSE_LAYOUT)
        return resources / link["ramdisk"], capacity

    if args.entry_count is None or args.slot_size is None:
        raise ValueError("--image 还需要 --entry-count 和 --slot-size")
    sizes = tuple(map(int, args.slot_sizes.split(","))) if args.slot_sizes is not None else None
    return args.image, Capacity(args.entry_count, args.slot_size, sizes)
