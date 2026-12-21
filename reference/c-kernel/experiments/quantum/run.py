#!/usr/bin/env python3
"""在实验七的独立副本里测时间片。保存原始串口记录及逐次结果，不覆盖原工程的 ELF。"""
import csv
from pathlib import Path
import re
import shutil
from statistics import median
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]
TICKS_PER_MS = 10_000  # 课程 virt 平台的 time 频率为 10 MHz。
SLICES = (1, 2, 5, 10)


def read_samples(log):
    """从完整串口日志提取计时区间。预热、睡眠和后面的测试均不参与统计。"""
    start, done, _ = log.partition("[study done]")
    parts = start.split("[begin] ")[1:]
    if not done or len(parts) != 8 * len(SLICES):
        raise ValueError("测量未完成，请核对串口日志中最后一组任务。")
    for number, part in enumerate(parts):
        header, _, body = part.partition("\n")
        round_id, ms = map(int, header.split())
        # 每轮轮换起始位置，后四轮反向，防止某一档总在最前或最后。
        r, j = divmod(number, 4)
        if round_id != r + 1 or ms != SLICES[(r + (j if r < 4 else 3 - j)) % 4]:
            raise ValueError(f"第 {number + 1} 组的轮次或时间片顺序不符")
        # 先核对两人的工作量和退出结果。终值相同仍要检查中间的六步。
        for who in "AB":
            steps = re.findall(rf"\[任务 {who}\] timer step=(\d+) counter=(\d+)", body)
            if steps != [(str(i), str((i + 1) * 4_000_000)) for i in range(6)]:
                raise ValueError(f"第 {round_id} 轮 {ms} ms 任务 {who} 进度不全")
        if body.count("[timer] join=0 reason=1 status=0") != 2:
            raise ValueError(f"第 {round_id} 轮 {ms} ms 的退出记录不全")
        # 原始时刻均为绝对拍数。先做整数减法，最后一步才换成毫秒。
        ticks, trace = body.split("[slice] ")[1].strip().rsplit(" ", 1)
        q, ready, fa, fb, ea, eb = map(int, ticks.split())
        if (ms != q or not ready <= fa <= fb <= eb or fa > ea
                or not re.fullmatch(r"A[AB]*B[AB]*", trace)):
            raise ValueError(f"第 {round_id} 轮 {ms} ms 的时刻或分派记录有误")
        changes = sum(x != y for x, y in zip(trace, trace[1:]))
        yield dict(round=round_id, slice_ms=ms, ready=ready, first_a=fa, first_b=fb,
                   exit_a=ea, exit_b=eb, dispatch=trace, handoffs=changes,
                   wait_ms=(fb - ready) / TICKS_PER_MS,
                   total_ms=(max(ea, eb) - ready) / TICKS_PER_MS,
                   gap_ms=abs(ea - eb) / TICKS_PER_MS)


def summarize(rows):
    """按时间片分别取各列中位数，各列不必来自同一组任务。"""
    print("八轮中位数（时间单位为毫秒）")
    print("时间片   B首次等待    交接次数    总耗时    退出间隔")
    for ms in SLICES:
        group = [row for row in rows if row["slice_ms"] == ms]
        wait, changes, total, gap = (median(row[k] for row in group)
                                     for k in ("wait_ms", "handoffs", "total_ms", "gap_ms"))
        print(f"{ms:>4} {wait:>12.3f} {changes:>11g} {total:>10.3f} {gap:>11.3f}")


def measure(out):
    """在参考工程内部临时编译，使用课程自带的构建程序、运行程序和用户负载。"""
    with tempfile.TemporaryDirectory(dir=out) as folder:
        work = Path(folder)
        src = shutil.copytree(PROJECT / "stages/lab7/src", work / "src")
        for name in ("study.c", "study.h"):
            shutil.copy(HERE / name, src)
        # 严格匹配原始阶段。若副本改过、补丁不匹配，停止，不能沿用旧内核。
        subprocess.run(["patch", "-p1", "-F0", "--batch", "--forward", "-i", HERE / "hooks.patch"],
                       cwd=src, check=True, stdout=subprocess.DEVNULL)
        opts = ["--build-dir", work, "--kernel", work / "kernel.elf"]
        for target, extra in (("build", ["--source-dir", src]), ("run", [])):
            command = [sys.executable, "-B", PROJECT / "tools" / (target + ".py"), *opts, *extra]
            with (out / (target + ".log")).open("wb") as log:
                subprocess.run(command, check=True, stdout=log, stderr=subprocess.STDOUT)
        # 只留可复核的输出，临时源码和构建产物由上下文管理器移除。
        uart, = work.glob("launch-*/uart.log")
        shutil.copy(uart, out / "uart.log")
        shutil.copy(uart.with_name("launch.json"), out)


def main():
    """每次新建目录，若某一组不完整，保留日志并停止，不静默丢弃异常值。"""
    (HERE / "build").mkdir(exist_ok=True)
    out = Path(tempfile.mkdtemp(prefix="series-", dir=HERE / "build"))
    print("记录目录", out, flush=True)
    print("正在构建测量副本并运行 8 轮，请等待 QEMU 自动结束。", flush=True)
    measure(out)
    rows = list(read_samples((out / "uart.log").read_text(encoding="utf-8", errors="replace")))
    with (out / "results.csv").open("w", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    summarize(rows)
    print("逐次结果见 results.csv，原始记录见 uart.log。")


if __name__ == "__main__":
    main()
