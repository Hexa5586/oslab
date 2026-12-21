"""课程资料路径的统一定义；工程自身的源码、启动与链接文件仍由各工程持有。"""
from pathlib import Path
import sys


class CoursePaths:
    def __init__(self, root: Path):
        self.root = root.resolve()
        if not (self.root / "labs/catalog.toml").is_file():
            raise ValueError(f"课程根缺少 labs/catalog.toml：{self.root}")
        self.tests = self.root / "labs"
        self.resources = self.tests / "support/course-resources/artifacts"
        self.teaching = self.tests / "support/teaching"
        self.opensbi_firmware = self.root / "firmware/opensbi/fw_dynamic.bin"

    def add_test_imports(self, tests: Path | None = None) -> None:
        """菜单和评判器使用同一份公开测试；显式 --tests 仍可指定维护资料。"""
        directory = (tests if tests is not None else self.tests).resolve()
        sys.path[:0] = [str(directory / "tools"), str(directory / "support/judge/host")]


paths = CoursePaths(Path(__file__).resolve().parents[1])
