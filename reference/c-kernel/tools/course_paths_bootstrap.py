"""仅定位课程共享路径脚本：完整 checkout 就地使用，移出的工程使用 ~/oslab。"""
import os
from pathlib import Path
import sys


project = Path(__file__).resolve().parents[1]
override = os.environ.get("OSLAB_ROOT")
candidates = [Path(override).expanduser()] if override else [*project.parents, Path.home() / "oslab"]
for root in candidates:
    if (root / "tools/course_paths.py").is_file() and (root / "labs/catalog.toml").is_file():
        sys.path.insert(0, str(root / "tools"))
        from course_paths import paths
        break
else:
    raise SystemExit("找不到课程资料；请将完整课程包安装到 ~/oslab。维护者可用 OSLAB_ROOT 指定课程根。")
