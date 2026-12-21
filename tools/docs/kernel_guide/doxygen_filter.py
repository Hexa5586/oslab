"""让 Doxygen 只收录一份形参说明，源码浏览器仍显示原文件。"""
from pathlib import Path
import os
import re
import sys


# 只匹配紧贴函数签名的文档块。跳过行尾字段说明和普通实现注释。
FUNCTION = re.compile(
    r"^[ \t]*/\*\*(?!<)(?:(?!\*/).)*\*/\s*"
    r"(?:__attribute__\(\([^\n]*?\)\)\s*)?"
    r"(?:\w+[\s*]+)+(?P<name>\w+)\s*\(",
    re.MULTILINE | re.DOTALL,
)


def implementations(inputs: list[Path]) -> set[str]:
    """逐个实验收集本次会出版的实现。早期实验尚未实现的接口保留头文件说明。"""
    definition = re.compile(r"[^{};]*\{")
    names = set()
    for root in inputs:
        for path in root.rglob("*.c"):
            if "tests" in path.relative_to(root).parts:
                continue
            text = path.read_text()
            # 汇编入口在 C 文件中只有声明，分号后面的函数不属于它。
            names.update(m["name"] for m in FUNCTION.finditer(text)
                         if definition.match(text, m.end()))
    return names


def header(text: str, names: set[str]) -> str:
    # 声明与定义可以用不同形参名。保留定义处的说明，避免把两组 @param
    # 拼进同一个条目。只换一个字符，所有源文件链接仍指向原来的行号。
    return FUNCTION.sub(lambda m: m[0].replace("/**", "/* ", 1)
                        if m["name"] in names else m[0], text)


if __name__ == "__main__":
    source = Path(sys.argv[1]).read_text()
    sys.stdout.write(header(source, set(os.environ["OSLAB_DOXYGEN_DEFINITIONS"].split())))
