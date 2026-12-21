"""读取已经编译的公开输入；判定路径不导入或调用编译器。"""
from pathlib import Path
import importlib.util
import json
import sys

_FILE_FIELDS = {'image', 'images', 'elves', 'objects', 'public_objects', 'public_test_objects',
                'support_objects', 'files', 'parent_images', 'workloads', 'public_object',
                'role_inputs', 'native_alternatives', 'rom', 'ramdisk', 'elf', 'blob', 'object',
                'probes'}


def read_document(path):
    path = Path(path).resolve(strict=True)
    def expand(value, field='', file=False):
        file = file or field in _FILE_FIELDS
        if isinstance(value, dict):
            return {k: expand(v, k, file) for k, v in value.items()}
        if isinstance(value, list):
            return [expand(v, field, file) for v in value]
        if file and isinstance(value, str):
            p = Path(value)
            return str((path.parent / p).resolve()) if not p.is_absolute() else str(p)
        return value
    return expand(json.loads(path.read_text()))


def default_manifest(group):
    group = Path(group)
    if group.parent.name == 'lab12-graphics':
        return group.parent / 'graphics-workloads/artifacts/inputs.json'
    return group / 'artifacts' / ('artifact.json' if group.name == 'lab1-uart' else 'inputs.json')


def artifact_paths(value, field='', active=False):
    """遍历清单明确登记的成品路径；不把场景参数或源码身份当作文件。"""
    active = active or field in _FILE_FIELDS
    if isinstance(value, dict):
        for key, item in value.items():
            yield from artifact_paths(item, key, active)
    elif isinstance(value, list):
        for item in value:
            yield from artifact_paths(item, field, active)
    elif active:
        if not isinstance(value, str) or not value:
            raise ValueError('成品路径必须是非空字符串')
        yield Path(value)


def load_group(group, manifest=None):
    group = Path(group).resolve()
    path = Path(manifest).resolve() if manifest is not None else default_manifest(group)
    module_path = group / 'inputs.py'
    if group.parent.name == 'lab12-graphics':
        module_path = group.parent / 'graphics-workloads/inputs.py'
    data = read_document(path)
    if not isinstance(data, dict):
        raise ValueError('公开输入清单必须是对象')
    for artifact in artifact_paths(data):
        if not artifact.is_file():
            raise FileNotFoundError(artifact)
    # 新普通组直接登记实际成品，不要求恢复已退休的监控输入适配器。
    # 仍存在的组校验器继续检查 C/R 名称等专有约束。
    if not module_path.is_file():
        return data
    name = '_public_inputs_' + group.parent.name.replace('-', '_') + '_' + group.name.replace('-', '_')
    spec = importlib.util.spec_from_file_location(name, module_path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module.load_inputs(path)


def validate_group(group):
    group = Path(group).resolve()
    # 此处只验证成品闭包，不将故意损坏的 ELF/MiniFS 测试输入当作生产错误。
    # 是否应被内核接受由公开课程用例决定。
    load_group(group)
    link = group / 'artifacts/link.json'
    data = json.loads(link.read_text())
    if data.get('schema_version') != 1 or data.get('group') != __import__('course_catalog').descriptor(group)['id']:
        raise ValueError('链接说明不属于当前公开组')
    for paths in data['objects'].values():
        for value in paths:
            if not (link.parent / value).is_file():
                raise FileNotFoundError(value)
    for value in data['resources'].values():
        path = link.parent / value['path']
        if not path.is_file() or path.stat().st_size != value['bytes']:
            raise ValueError('预编译资源缺失或实际长度改变')
    for value in data['include_dirs']:
        if not (link.parent / value).is_dir():
            raise FileNotFoundError(value)
    return 0
