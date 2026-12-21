"""生产本实验的消息角色及对应公开入口，不启动内核。"""
from pathlib import Path
import importlib.util
ROOT = next(parent for parent in Path(__file__).resolve().parents if (parent/'labs/catalog.toml').is_file())

def build(out, prefix):
    source = ROOT/'labs/support/mq-test/build.py'
    spec = importlib.util.spec_from_file_location('mq_test_build', source)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.build(Path(__file__).resolve().parent, out, prefix)
