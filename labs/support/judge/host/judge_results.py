"""同一次开机中，每个用例一结束就落盘。汇总时保留先前失败的尝试。"""
from __future__ import annotations

import json
import os
from pathlib import Path
import re

SCHEMA_VERSION = 1
STATUSES = ("PASS", "FAIL", "UNIMPLEMENTED", "PREREQUISITE", "CRASH", "TIMEOUT", "INVALID", "NOT_RUN")
PRIORITY = ("INVALID", "CRASH", "TIMEOUT", "FAIL", "PREREQUISITE", "UNIMPLEMENTED", "NOT_RUN")
ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")


def plain(value) -> str:
    """剥去终端颜色，让记录在普通文本编辑器中也可读。"""
    return ANSI.sub("", str(value))


def machine_value(value):
    """递归清理文本里的 ANSI 颜色码，保留每个值原来的类型。"""
    if isinstance(value, str):
        return plain(value)
    if isinstance(value, list):
        return [machine_value(item) for item in value]
    if isinstance(value, dict):
        return {key: machine_value(item) for key, item in value.items()}
    return value


def aggregate_status(statuses) -> str:
    values = list(statuses)
    return next((status for status in PRIORITY if status in values), "PASS")


def atomic_json(path: Path, document) -> None:
    """写完再替换，避免读到半份汇总。逐条记录另存为 JSONL。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".new")
    temporary.write_text(json.dumps(document, ensure_ascii=False, indent=2) + "\n")
    temporary.replace(path)


def persist_record(path: Path, record: dict) -> None:
    """把完整记录追加进本次运行的日志，便于中断后查阅。"""
    if record.get("schema_version") != SCHEMA_VERSION or record.get("status") not in STATUSES:
        raise ValueError("测试用例执行记录必须使用schema_version=1及明确的status")
    required = {"lab", "group", "case_id", "name", "variant", "run_id", "phase", "status", "detail", "evidence"}
    if required - record.keys():
        raise ValueError(f"测试用例执行记录缺少字段：{sorted(required - record.keys())}")
    if not isinstance(record["lab"], int) or not 1 <= record["lab"] <= 12:
        raise ValueError("测试用例执行记录lab必须为1–12实验号")
    if not all(isinstance(record[key], str) and record[key] for key in ("group", "case_id", "name", "variant", "run_id", "phase")):
        raise ValueError("测试用例执行记录标识及阶段必须为非空文本")
    record = machine_value({**record, "detail": "" if record["status"] == "PASS" else plain(record["detail"])})
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a", encoding="utf-8") as stream:
        stream.write(json.dumps(record, ensure_ascii=False) + "\n")
        stream.flush()
        os.fsync(stream.fileno())


def byte_difference(expected: bytes, actual: bytes) -> str:
    """偏移从零起。标出第一个差异，长段内容仍可在原始日志中逐字节核对。"""
    if expected == actual:
        return ""
    offset = next((i for i, (a, b) in enumerate(zip(expected, actual)) if a != b),
                  min(len(expected), len(actual)))

    def describe(data):
        if offset == len(data):
            return "已结束"
        value = data[offset]
        label = {9: "TAB", 10: "LF", 13: "CR", 32: "空格"}.get(value)
        if 32 < value < 127:
            label = repr(chr(value))
        return f" 0x{value:02x}" + (f" ({label})" if label else "")

    return (f"偏移 {offset} 处首次不同，预期{describe(expected)}，实际{describe(actual)}"
            f"（预期 {len(expected)} 字节，收到 {len(actual)} 字节）")


def display_value(value, style: str) -> str:
    """按目录中的显示约定读整数。异常宽度和错误号原样显示，避免截断。"""
    if type(value) is int and value >= 0:
        if style == "hex":
            return hex(value)
        if style == "register" and value < 1 << 64:
            if value >= 1 << 63:
                return f"{value - (1 << 64)}（{value:#x}）"
            return hex(value)
        if style in ("le16", "le32"):
            size = 2 if style == "le16" else 4
            if value < 1 << (size * 8):
                data = value.to_bytes(size, "little")
                digits = data.hex(" ")
                if all(0x20 <= byte <= 0x7e for byte in data):
                    return f"{data.decode('ascii')!r}（{digits}）"
                return digits
    return repr(value)


def failure_detail(failure, style: str = "") -> str:
    """展示首个失败。记录里的 expected 和 actual 继续保存完整值。"""
    expected, actual = failure["expected"], failure["actual"]
    if failure["check_id"] == "uart.bytes" or failure["check_id"].startswith("output.bytes."):
        if isinstance(expected, str) and isinstance(actual, str):
            try:
                detail = byte_difference(bytes.fromhex(expected), bytes.fromhex(actual))
                if detail:
                    return f"{failure['label']}在{detail}"
            except ValueError:
                pass
    return f"{failure['label']}，预期 {display_value(expected, style)}，实际 {display_value(actual, style)}"
