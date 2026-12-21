from __future__ import annotations
from pathlib import Path
ROOT=Path(__file__).resolve().parents[3]
HERE=Path(__file__).resolve().parent
from input_artifacts import read_document

SCHEMA = "oslab.graphics.inputs.v1"

IMAGES = {"direct", "mgba"}

OBJECTS = {"graphics-direct", "dma-direct", "virtio-gpu-direct"}

def load_inputs(manifest: Path):
    """显式复用已有真实输入，不调用构建器、不要求参考源码。"""
    manifest = manifest.resolve(strict=True)
    data = read_document(manifest)
    if data.get("schema") != SCHEMA or set(data.get("images", {})) != IMAGES:
        raise ValueError("图形输入清单必须登记 direct 与 mGBA 两个普通用户 ELF")
    if set(data.get("objects", {})) != OBJECTS:
        raise ValueError("图形输入清单必须登记三个普通课程调用/驱动对象")
    def path(value):
        p = Path(value)
        p = (manifest.parent / p).resolve(strict=True) if not p.is_absolute() else p.resolve(strict=True)
        if not p.is_file():
            raise ValueError(f"输入不是普通文件：{p}")
        return p
    return {"images": {key: path(value) for key, value in data["images"].items()},
            "objects": {key: path(value) for key, value in data["objects"].items()},
            "rom": path(data["rom"]),
            "manifest": manifest, "source": data.get("source", {})}
