"""读取普通 Sv39 课程对象与独立 ABI 阶段的两个真实 ELF。"""
from pathlib import Path
from input_artifacts import read_document


def load_inputs(manifest):
    data = read_document(manifest)
    if (data.get('schema_version') != 2
            or set(data.get('files', {})) != {'sv39-abi-c.elf', 'sv39-abi-rust.elf'}):
        raise ValueError('Sv39 输入必须登记 C/R 两个普通 ABI ELF')
    for value in [*data['files'].values(), data['public_object']]:
        if not Path(value).is_file():
            raise FileNotFoundError(value)
    return data
