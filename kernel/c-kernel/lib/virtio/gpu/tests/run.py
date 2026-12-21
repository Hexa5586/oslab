#!/usr/bin/env python3
"""可选宿主自测：直接编译提供会话模块，不访问QEMU或课程判据。"""
from pathlib import Path
import subprocess
import tempfile

project = Path(__file__).resolve().parents[4]
gpu = project / "lib/virtio/gpu"
with tempfile.TemporaryDirectory(prefix="oslab-gpu-session-") as directory:
    executable = Path(directory) / "session-test"
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wconversion",
        "-Wshadow", "-Wstrict-prototypes", "-Wmissing-prototypes", "-pedantic",
        "-I" + str(project / "include"), "-I" + str(gpu / "include"),
        str(gpu / "src/session.c"), str(gpu / "tests/session_test.c"),
        "-o", str(executable),
    ], check=True)
    for scenario in ("normal", "stop-failure", "start-failure"):
        subprocess.run([str(executable), scenario], check=True)
