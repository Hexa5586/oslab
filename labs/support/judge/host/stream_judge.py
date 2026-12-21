"""从串口记录判定本次启动的测试结果。内核选择执行哪些函数，菜单选择报告哪些结果。"""
from __future__ import annotations

import json
import os
import time
from fractions import Fraction
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))

from judge_results import STATUSES, aggregate_status, atomic_json, failure_detail, persist_record, plain
from judge_terminal import JudgeTerminal

PREFIX = b"@@OSLAB-JUDGE "
WIRE_VERSION = 2
END_STATUSES = {"PASS", "FAIL", "UNIMPLEMENTED", "PREREQUISITE", "INVALID"}
DEFAULT_WAIT_SECONDS = 180


def completion(results):
    """基础含必做与提供组件；只有显式纯选做范围才按选做决定成功。"""
    groups = {}
    for key, optional in (("base", False), ("optional", True)):
        values = [row for row in results if (row["requirement"] == "optional") == optional]
        counts = {status: sum(row["status"] == status for row in values) for status in STATUSES}
        passed = bool(values) and counts["PASS"] == len(values)
        complete = bool(values) and all(row["complete"] for row in values)
        status = ("NOT_SELECTED" if not values else "PASS" if passed else "NOT_RUN" if counts["NOT_RUN"] == len(values)
                  else "INCOMPLETE" if not complete else "FAIL")
        groups[key] = {"selected": len(values), "counts": counts, "complete": complete, "passed": passed, "status": status}
    basis = "base" if groups["base"]["selected"] else "optional"
    return {**groups, "basis": basis, "passed": groups[basis]["passed"]}


def progress_hint(row):
    """把已经通过的阶段和仍缺的阶段列在同一个用例下。"""
    missing = row["coverage_missing"]
    blocked = row["coverage_failed"]
    if not missing and not blocked:
        return ""
    if row["case_id"] == "vm.bad-pointer" and missing:
        if "default/main" in missing:
            return "缺少 default/main。请先调用 oslab_judge_lab_4_case_vm_bad_pointer_testcase()。"
        if "default/main" in row["coverage_passed"] and not blocked:
            return ("主阶段已通过。还缺 " + "、".join(missing)
                    + "，整个用例暂不计分。完成实验七的输入等待后，再调用 oslab_judge_lab_4_testcase()。")
    parts = []
    if row["coverage_passed"] and missing:
        parts.append("已通过 " + "、".join(row["coverage_passed"]))
    if missing:
        parts.append("还缺 " + "、".join(missing))
    if blocked and (missing or row["status"] == "PASS"):
        parts.append("未通过 " + "、".join(blocked))
    if row["status"] == "PASS" and parts:
        parts.append("所选阶段通过，整个用例暂不计分")
    return "。".join(parts) + "。" if parts else ""


def print_summary(results, *, color="auto", scope_complete=False, run_complete=True):
    summary = completion(results)
    use_color = color == "always" or color == "auto" and sys.stdout.isatty() and "NO_COLOR" not in os.environ
    labels = {"PASS": "通过", "NOT_RUN": "未运行", "INCOMPLETE": "未完成", "FAIL": "未通过"}
    print()
    labs = sorted({row["lab"] for row in results})
    phases = results[0].get("selected_phases") if len(results) == 1 else None
    if phases:
        print(f"[JUDGE] 实验 {labs[0]}  {results[0]['case_id']}  只看 {'、'.join(phases)} 阶段")
    elif len(labs) == 1:
        selection = results[0]["case_id"] if len(results) == 1 else f"{len(results)} 个用例"
        print(f"[JUDGE] 本次只评判实验 {labs[0]} 的 {selection}")
    elif labs:
        print("[JUDGE] 本次评判实验 " + "、".join(map(str, labs)) + f" 的 {len(results)} 个用例")
    for key, name in (("base", "基础"), ("optional", "选做")):
        group = summary[key]
        if not group["selected"]:
            continue
        selected = [r for r in results if (r["requirement"] == "optional") == (key == "optional")]
        counts = "，".join(f"{status} {n}" for status, n in group["counts"].items() if n)
        seen = sum(r["selected_seen"] for r in selected)
        needed = sum(r["selected_required"] for r in selected)
        points = sum((Fraction(r["points"]) for r in selected), Fraction())
        earned = sum((Fraction(r["earned_points"]) for r in selected), Fraction())
        title = f"{name}验收" if points else "组件自检"
        score = f"  得 {earned} 分（满分 {points}）" if points else "  不计自动分"
        if phases:
            title = "所选阶段"
            if points and selected[0]["coverage_missing"]:
                score = f"  整项 {points} 分，记录未齐"
            elif points:
                score = f"  整项得 {earned} 分（满分 {points}）"
        print(f"[JUDGE] {title}{labels[group['status']]}  {counts}  记录 {seen}/{needed}{score}")
    if not run_complete:
        print("[JUDGE] 这是阶段汇总。内核结束后会给出最终结果。")
    for row in results:
        # 临时汇总不重复刷出整张通过名单，让随后出现的 shell 提示符仍然可见。
        if not run_complete:
            if row["status"] == "PASS" and not progress_hint(row):
                continue
            if not scope_complete and row["status"] == "NOT_RUN" and not row["selected_seen"]:
                continue
        status = row["status"]
        if use_color and status in ("PASS", "FAIL"):
            status = ("\x1b[32m" if status == "PASS" else "\x1b[31m") + status + "\x1b[0m"
        padding = " " * max(1, 9 - len(row["status"]))
        print(f"{status}{padding}LAB{row['lab']} {row['case_id']}  {row['name']}")
        if row["detail"]:
            print("  " + row["detail"])
        hint = progress_hint(row)
        if hint:
            print("  " + hint)
    sys.stdout.flush()


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("机器记录JSON字段重复：" + key)
        result[key] = value
    return result


def decode_event(line):
    """JSON数字保留整数；重复键与非标准NaN不能掩盖事实。"""
    event = json.loads(line[len(PREFIX):].decode("utf-8"), object_pairs_hook=unique_object,
                       parse_constant=lambda value: (_ for _ in ()).throw(ValueError("非法JSON数值")))
    if not isinstance(event, dict) or type(event.get("schema_version")) is not int or event["schema_version"] != WIRE_VERSION:
        raise ValueError("机器记录必须使用schema_version=2对象")
    return event


def hex_bytes(value):
    if len(value) % 2 or any(c not in "0123456789abcdefABCDEF" for c in value):
        raise ValueError("窗口或input的hex不是成对十六进制字节")
    return bytes.fromhex(value)


def phase_variants(row, phase):
    values = row.get("variants_by_phase", {}).get(phase, row["variants"])
    return [value or "default" for value in values]


def required_checks(row, phase, variant=None):
    """逐阶段集合优先，缺登记不会把少数检查当成完整课程测试用例。"""
    if variant is not None and row.get('required_checks_by_context'):
        return set(row['required_checks_by_context'][phase+'/'+variant])
    phases = row.get("required_checks_by_phase")
    values = phases.get(phase) if isinstance(phases, dict) else row.get("required_checks")
    if not isinstance(values, list) or not values or any(not isinstance(v, str) or not v for v in values) or len(values) != len(set(values)):
        return None
    return set(values)


from pixel_evidence import verify_pixels


class StreamJudge:
    """每次测试单独记录，最后再与进程退出状态一起汇总。"""
    def __init__(self, rows, selected, *, explicit, directory, run_id, color="auto", terminal=None):
        self.terminal = terminal
        self.rows = {row["id"]: row for row in rows}
        self.selected = selected
        self.explicit = explicit
        self.directory = Path(directory)
        self.directory.mkdir(parents=True, exist_ok=True)
        self.run_id, self.color = run_id, color
        self.buffer = bytearray()
        self.offset = 0
        self.line_offset = 0
        self.attempts = {}
        self.active = None
        self.records = []
        self.errors = []
        self.events = self.directory / "stream-events.jsonl"
        self.journal = self.directory / "records.jsonl"
        self.window = None
        self.output_window = None
        self.observed_rows = {}
        self.process_finished = False
        self.scope_reported = False
        self.base_reported = False
        self.waiting_since = time.monotonic()

    def append_event(self, event):
        with self.events.open("a", encoding="utf-8") as stream:
            stream.write(json.dumps({"offset": self.line_offset, **event}, ensure_ascii=False) + "\n")
            stream.flush()

    def invalid(self, message):
        """身份已知时只判该attempt无效；孤立/不可解码记录单独保留运行错误。"""
        if self.active is not None:
            self.active["invalid"].append(message)
        else:
            self.errors.append({"status": "INVALID", "detail": plain(message), "offset": self.line_offset})

    def feed(self, data):
        if self.window is not None:
            self.window.extend(data)
            self.offset += len(data)
            return
        self.buffer.extend(data)
        self.offset += len(data)
        while True:
            if self.output_window is not None:
                window = self.output_window
                position = self.buffer.find(window["end_marker"])
                if position < 0:
                    break
                actual = bytes(self.buffer[:position])
                consumed = position + len(window["end_marker"])
                del self.buffer[:consumed]
                self.output_window = None
                if self.terminal:
                    self.terminal.window(actual, application="oracle" in window)
                if "oracle" in window:
                    from uart_observations import verify
                    observed = "完整场景匹配"
                    try:
                        verify(self.directory, window["oracle"], window["variant"], actual,
                               window["start"], self.active["identity"]["case_id"],
                               window_index=window["index"])
                    except (OSError, ValueError, KeyError, TypeError) as error:
                        observed = str(error)
                    event = {"schema_version": 2, "event": "check",
                             "attempt": self.active["identity"]["attempt"],
                             "check_id": f"observe.uart.{window['index']}",
                             "label": "真实UART应用场景", "expected": "完整场景匹配",
                             "actual": observed, "source": "uart-observation-oracle"}
                else:
                    event = {"schema_version": 2, "event": "check",
                             "attempt": self.active["identity"]["attempt"],
                             "check_id": f"output.bytes.{window['index']}",
                             "label": "串口输出", "expected": window["expected"].hex(),
                             "actual": actual.hex(), "source": "output-window-oracle"}
                try:
                    self.handle(event)
                except ValueError as error:
                    self.invalid(str(error))
                self.append_event(event)
                self.append_event(decode_event(window["end_marker"]))
                self.line_offset += consumed
                continue
            if b"\n" not in self.buffer:
                # 行首还不能排除机器前缀时，只暂留这几个字节。普通提示符不必等下一行。
                if self.terminal and not (PREFIX.startswith(self.buffer) or self.buffer.startswith(PREFIX)):
                    self.terminal.ordinary(self.buffer, complete=False)
                break
            line, _, remainder = self.buffer.partition(b"\n")
            consumed = len(line) + 1
            self.buffer = bytearray(remainder)
            if line.startswith(PREFIX):
                try:
                    event = decode_event(line)
                    self.append_event(event)
                    self.handle(event)
                except (ValueError, KeyError, TypeError) as error:
                    self.invalid(str(error))
            else:
                if self.terminal:
                    self.terminal.ordinary(line + b"\n", complete=True)
                if self.active is not None and line.startswith(b"OSLAB_REFERENCE_KERNEL_PANIC"):
                    # 参考内核 panic 后可能通过 SRST 关机，仍需记录当时的诊断。
                    self.active["panic"] = line.decode("utf-8", "replace")
            self.line_offset += consumed
            if self.window is not None:
                self.window.extend(self.buffer)
                self.buffer.clear()
                break

    def begin(self, event):
        fields = ("group", "case_id", "name", "variant", "phase")
        if type(event.get("attempt")) is not int or event["attempt"] <= 0:
            raise ValueError("begin缺少正整数attempt")
        if type(event.get("lab")) is not int or not 1 <= event["lab"] <= 12 or any(not isinstance(event.get(k), str) or not event[k] for k in fields):
            raise ValueError("begin身份字段不完整")
        if self.active is not None:
            self.active["invalid"].append("此前测试用例未结束时收到下一begin")
            self.publish(self.active, "INVALID", "；".join(self.active["invalid"]))
        row = self.rows.get(event["case_id"])
        invalid = []
        if event["attempt"] in self.attempts:
            invalid.append("同次启动attempt重复")
        if self.attempts and event["attempt"] <= max(self.attempts):
            invalid.append("attempt未按本次启动单调递增")
        if row is None:
            invalid.append("case未在公开登记中找到")
            row = {"id": event["case_id"], "name": event["name"], "lab": event["lab"],
                   "group_name": event["group"], "category": "functional", "requirement": "required",
                   "variants": [event["variant"]], "phases": [event["phase"]]}
        elif (event["lab"] != row["lab"] or event["group"] != row["group_name"].rsplit("/", 1)[-1]
              or event["name"] != row["name"] or event["variant"] not in phase_variants(row, event["phase"])
              or event["phase"] not in row["phases"]):
            invalid.append("begin身份与公开登记冲突")
        self.observed_rows[row["id"]] = row
        self.active = {"identity": event, "row": row, "checks": {}, "invalid": invalid,
                       "offset": self.line_offset, "first_failure": None, "started_at": time.monotonic()}
        self.attempts[event["attempt"]] = self.active
        if self.terminal:
            self.terminal.begin(event)

    def handle(self, event):
        kind = event.get("event")
        if kind == "begin":
            self.begin(event)
            return
        if kind == "input":
            # 真正输入由正常run层处理；judge无发送接口，不因筛选改变刺激。
            if event.get("device") == "uart" and isinstance(event.get("hex"), str):
                hex_bytes(event["hex"])
                if "after_hex" in event:
                    if not isinstance(event["after_hex"], str) or not hex_bytes(event["after_hex"]):
                        raise ValueError("UART after_hex无有效marker")
            elif event.get("device") == "keyboard":
                if any(type(event.get(key)) is not int for key in ("code", "down", "pairs")):
                    raise ValueError("键盘input字段无效")
            else:
                raise ValueError("input不是已公开刺激")
            return
        if self.active is None or event.get("attempt") != self.active["identity"]["attempt"]:
            message = "机器事件没有对应活动begin"
            # 孤立end仍是运行错误，仅附上接口缺失等已有原因，不创建用例身份。
            if (self.active is None and kind == "end" and event.get("status") == "INVALID"
                    and type(event.get("attempt")) is int and event["attempt"] >= 0
                    and type(event.get("checks")) is int and event["checks"] >= 0
                    and isinstance(event.get("detail"), str) and event["detail"]):
                message += "；" + event["detail"]
            raise ValueError(message)
        if kind == "graphics_capture":
            index = event.get("index")
            identity = self.active["identity"]
            captures = self.active["row"].get("captures", [])
            if captures:
                frozen = next((c for c in captures if c["index"] == index and c["phase"] == identity["phase"] and c["variant"] == identity["variant"]), None)
                if frozen is None or any(event.get(k) != frozen[k] for k in ("pattern", "width", "height")):
                    raise ValueError("截图期望与公开目录冲突")
            if type(index) is not int or index != self.active.get("capture_index", 0) + 1:
                raise ValueError("截图index须从1连续递增")
            self.active["capture_index"] = index
            actual = "完整像素匹配"
            path = self.directory / "captures" / f"{event['attempt']}-{index}.ppm"
            try:
                verify_pixels(path, event)
            except (OSError, ValueError, KeyError, TypeError) as error:
                actual = str(error)
            fact = {"schema_version": 2, "event": "check", "attempt": event["attempt"],
                    "check_id": f"graphics.pixels.{index}", "label": "真实QMP截图完整像素",
                    "expected": "完整像素匹配", "actual": actual, "source": "qmp-capture-oracle", "path": str(path)}
            self.append_event(fact)
            self.handle(fact)
        elif kind == "check":
            check_id = event.get("check_id")
            if not isinstance(check_id, str) or not check_id or not isinstance(event.get("label"), str) or not event["label"]:
                raise ValueError("check缺稳定ID或事实说明")
            if check_id in self.active["checks"]:
                raise ValueError("check_id重复：" + check_id)
            expected, actual = event["expected"], event["actual"]
            definition = None
            definitions = self.active["row"].get("checks", [])
            if definitions:
                identity = self.active["identity"]
                definition = next((c for c in definitions if c["id"] == check_id and c["phase"] == identity["phase"] and c["variant"] == identity["variant"]), None)
                if definition is None:
                    raise ValueError("check未登记于本阶段/变体：" + check_id)
                if definition["kind"] == "value" and (type(expected) is not type(definition["expected"]) or expected != definition["expected"]):
                    raise ValueError("check预期与唯一公开目录冲突：" + check_id)

            if type(expected) not in (int, bool, str) or type(actual) is not type(expected):
                raise ValueError("check须同类型整数、布尔或字符串，不作隐式转换")
            self.active["checks"][check_id] = event
            if expected != actual and self.active["first_failure"] is None:
                self.active["first_failure"] = event
                # 数字的读法取自当前用例的登记。原始事件和记录中的数值都不改。
                if definition:
                    self.active["failure_format"] = definition.get("format", "")
        elif kind == "end":
            status = event.get("status")
            if status not in END_STATUSES or not isinstance(event.get("detail"), str):
                raise ValueError("end结果分类或detail无效")
            if type(event.get("checks")) is not int or event["checks"] != len(self.active["checks"]):
                self.active["invalid"].append("end.checks与实际check条数不符")
            expected_set = required_checks(self.active["row"], self.active["identity"]["phase"], self.active['identity']['variant'])
            if status == "PASS" and (expected_set is None or expected_set != set(self.active["checks"])):
                self.active["invalid"].append("PASS缺完整已登记必需check集合")
            detail = event["detail"]
            failure = self.active["first_failure"]
            if failure and status == "PASS":
                status = "FAIL"
            if failure:
                detail = failure_detail(failure, self.active.get("failure_format", ""))
            if self.active["invalid"]:
                status, detail = "INVALID", "；".join(self.active["invalid"])
            self.publish(self.active, status, detail)
            self.active = None
        elif kind == "uart_window":
            if event.get("terminal") is not True or not isinstance(event.get("expected_hex"), str):
                raise ValueError("本版只支持已冻结terminal UART窗口")
            self.active["expected_bytes"] = hex_bytes(event["expected_hex"])
            self.window = bytearray()
        elif kind == "observe_begin":
            index = event.get("index")
            if type(index) is not int or index != self.active.get("output_index", 0) + 1:
                raise ValueError("观察窗口index须从1连续递增")
            if not isinstance(event.get("oracle"), str) or not isinstance(event.get("variant"), str):
                raise ValueError("观察窗口缺少公开oracle与variant")
            if (event["oracle"] != self.active["identity"]["group"]
                    or event["variant"] != self.active["identity"]["variant"]):
                raise ValueError("观察规则与本测试用例分组/变体身份冲突")
            self.active["output_index"] = index
            marker = {"schema_version": 2, "event": "output_end", "attempt": event["attempt"], "index": index}
            self.output_window = {"index": index, "oracle": event["oracle"], "variant": event["variant"],
                                  "start": self.offset - len(self.buffer),
                                  "end_marker": PREFIX + json.dumps(marker, separators=(",", ":")).encode() + b"\n"}
        elif kind == "output_begin":
            index = event.get("index")
            if type(index) is not int or index != self.active.get("output_index", 0) + 1:
                raise ValueError("输出窗口index须从1连续递增")
            if not isinstance(event.get("expected_hex"), str):
                raise ValueError("输出窗口缺少预期字节")
            identity = self.active["identity"]
            outputs = self.active["row"].get("outputs", [])
            if outputs:
                frozen = next((c for c in outputs if c["index"] == index and c["phase"] == identity["phase"] and c["variant"] == identity["variant"]), None)
                if frozen is None or event["expected_hex"] != frozen["expected_hex"]:
                    raise ValueError("输出窗口预期与公开目录冲突")
            self.active["output_index"] = index
            marker = {"schema_version": 2, "event": "output_end", "attempt": event["attempt"], "index": index}
            self.output_window = {"index": index, "expected": hex_bytes(event["expected_hex"]),
                                  "end_marker": PREFIX + json.dumps(marker, separators=(",", ":")).encode() + b"\n"}
        else:
            raise ValueError("未知机器事件：" + str(kind))

    def publish(self, attempt, status, detail):
        identity, row = attempt["identity"], attempt["row"]
        record = {"schema_version": 1, "lab": row["lab"], "group": row["group_name"],
                  "case_id": row["id"], "name": row["name"], "category": row["category"],
                  "requirement": row["requirement"], "variant": identity["variant"], "phase": identity["phase"],
                  "run_id": self.run_id, "attempt": identity["attempt"], "status": status,
                  "detail": "" if status == "PASS" else plain(detail),
                  "evidence": f"{self.directory / 'uart.log'}:byte={attempt['offset']}"}
        if attempt["first_failure"]:
            check = attempt["first_failure"]
            record.update(step=check["check_id"], expected=check["expected"], actual=check["actual"])
        if "expected_bytes" in attempt:
            record["oracle_source"] = "terminal-window"
        self.records.append(record)
        self.waiting_since = time.monotonic()
        persist_record(self.journal, record)
        # 增量结果已落盘，后续崩溃不必再从完整stdout重建此前测试用例。
        atomic_json(self.directory / "results.partial.json", {"records": self.records, "errors": self.errors})
        self.report_if_complete()

    def result_rows(self):
        counted = self.selected if self.explicit else list(self.observed_rows.values())
        results = []
        for row in counted:
            full = self.rows.get(row["id"], row)
            required = {(v, p) for p in row["phases"] for v in phase_variants(row, p)}
            full_required = {(v, p) for p in full["phases"] for v in phase_variants(full, p)}
            attempts = {}
            records = []
            for record in self.records:
                if record["case_id"] != row["id"]:
                    continue
                pair = (record["variant"], record["phase"])
                attempts.setdefault(pair, []).append(record["status"])
                if pair in required:
                    records.append(record)
            missing = required - attempts.keys()
            statuses = [r["status"] for r in records] + (["NOT_RUN"] if missing else [])
            status = aggregate_status(statuses)
            # 筛选决定当前展示范围。只有整个用例的必要阶段均通过才能取得分值。
            passed = {pair for pair, states in attempts.items() if aggregate_status(states) == "PASS"}
            seen = full_required & attempts.keys()
            def names(items):
                return [f"{v}/{p}" for v, p in sorted(items)]

            details = [f"{r['variant']}/{r['phase']}  {r['detail']}"
                       for r in records if r["status"] != "PASS" and r["detail"]]
            points = Fraction(full.get("points", "0"))
            results.append({"case_id": row["id"], "name": row["name"], "lab": row["lab"],
                            "group": row["group_name"], "category": row["category"], "requirement": row["requirement"],
                            "status": status, "detail": "。".join(details), "records": records,
                            "selected_seen": len(required) - len(missing), "selected_required": len(required),
                            "selected_phases": row["phases"] if required != full_required else [],
                            "coverage_missing": names(full_required - seen),
                            "coverage_passed": names(full_required & passed),
                            "coverage_failed": names(seen - passed),
                            "points": str(points),
                            "earned_points": str(points if status == "PASS" and full_required <= passed else 0),
                            "complete": not missing and all(r["status"] not in ("INVALID", "CRASH", "TIMEOUT") for r in records)})
        return results

    def rows_observed(self, rows):
        if not rows:
            return False
        for row in rows:
            required = {(v,p) for p in row['phases'] for v in phase_variants(row,p)}
            seen = {(r['variant'],r['phase']) for r in self.records if r['case_id']==row['id']}
            if required - seen:
                return False
        return True

    def timeout_reason(self, now=None):
        """轮询只读期限；验收等待结束后不为普通shell设置期限。"""
        now = time.monotonic() if now is None else now
        if self.active is not None:
            identity = self.active["identity"]
            # 未选输出仍完整追踪；菜单只筛评判范围，不替未选测试用例施加期限。
            if not any(row["id"] == identity["case_id"] and identity["phase"] in row["phases"]
                       and identity["variant"] in phase_variants(row, identity["phase"])
                       for row in self.selected):
                return None
            seconds = self.active["row"].get("default_timeout_seconds", DEFAULT_WAIT_SECONDS)
            if now - self.active["started_at"] >= seconds:
                return f"用例 {identity['case_id']}（{identity['variant']}/{identity['phase']}）开始后超过 {seconds} 秒未结束"
            return None
        base = [row for row in self.selected if row["requirement"] != "optional"]
        target = base or self.selected
        if self.rows_observed(target):
            return None
        if now - self.waiting_since >= DEFAULT_WAIT_SECONDS:
            return f"等待所选验收用例开始超过 {DEFAULT_WAIT_SECONDS} 秒" if not self.records else f"验收尚未完成，等待下一用例超过 {DEFAULT_WAIT_SECONDS} 秒"
        return None

    def report_if_complete(self):
        scope_complete = self.rows_observed(self.selected)
        base = [row for row in self.selected if row["requirement"] != "optional"]
        base_complete = self.rows_observed(base)
        if not ((scope_complete and not self.scope_reported) or (base_complete and not self.base_reported)):
            return
        self.scope_reported |= scope_complete
        self.base_reported |= base_complete
        results = self.result_rows()
        atomic_json(self.directory/'scope-summary.json', {'results': results, 'completion': completion(results),
                                                        'scope_complete': scope_complete, 'process_complete': False})
        if not self.process_finished:
            print_summary(results, color=self.color, scope_complete=scope_complete, run_complete=False)

    def finish(self, process):
        self.process_finished = True
        if self.output_window is None and self.buffer.startswith(PREFIX):
            self.invalid("输出结束时机器记录仍为半行")
        elif self.terminal and self.output_window is None:
            self.terminal.ordinary(self.buffer, complete=True)
        if self.active is not None:
            active = self.active
            if self.window is not None:
                expected, actual = active["expected_bytes"], bytes(self.window)
                if self.terminal:
                    self.terminal.window(actual)
                normal = process.get("exit_code") == 0 and process.get("guest_shutdown") and not process.get("stop_reason")
                for check_id, value, observed in (("uart.bytes", expected.hex(), actual.hex()), ("uart.shutdown", True, bool(normal))):
                    event = {"schema_version": 2, "event": "check", "attempt": active["identity"]["attempt"],
                             "check_id": check_id, "label": "UART精确输出" if check_id == "uart.bytes" else "UART真实正常结束",
                             "expected": value, "actual": observed, "source": "terminal-window-oracle"}
                    try:
                        self.handle(event)
                    except ValueError as error:
                        self.invalid(str(error))
                    self.append_event(event)
                required = required_checks(active["row"], active["identity"]["phase"])
                if required is None or required != set(active["checks"]):
                    active["invalid"].append("terminal窗口缺完整已登记必需check集合")
                status = "PASS" if active["first_failure"] is None else "FAIL"
                detail = ""
                if active["first_failure"]:
                    failure = active["first_failure"]
                    detail = failure_detail(failure, active.get("failure_format", ""))
                if process.get("stop_reason") == "timeout":
                    status, detail = "TIMEOUT", (process.get("timeout_detail") or "等待UART真实正常结束超时") + "；" + detail
                elif not normal:
                    status, detail = "CRASH", "UART窗口没有真实guest SHUTDOWN/wait0；" + detail
                if active["invalid"]:
                    status, detail = "INVALID", "；".join(active["invalid"])
                # 这是公开terminal特例的独立实际字节/终态oracle，不伪造guest end。
                self.publish(active, status, detail)
                self.active = None
            else:
                reason = process.get("stop_reason")
                status = "TIMEOUT" if reason == "timeout" else "CRASH" if reason == "interrupted" or process.get("exit_code") else "INVALID"
                panic = active.get("panic")
                if not panic and self.output_window is not None:
                    # 应用窗口尚未闭合时，其字节留在buffer；仍只在用例未结束时
                    # 识别参考内核自己的明确panic行，不解析窗口内的评分请求。
                    panic = next((line.decode("utf-8", "replace") for line in self.buffer.splitlines()
                                  if line.startswith(b"OSLAB_REFERENCE_KERNEL_PANIC")), None)
                if active["invalid"]:
                    status = "INVALID"
                detail = "；".join(active["invalid"]) or "本测试用例已开始但缺完整end；" + (process.get("timeout_detail") or reason or "进程已退出")
                if panic:
                    status, detail = "CRASH", "参考内核发生panic，本测试用例未完成：" + panic
                self.publish(active, status, detail)
                self.active = None
        results = self.result_rows()
        completed = completion(results)
        process_complete = process.get("exit_code") == 0 and not process.get("stop_reason") and not self.errors and not process.get("input_errors") and not process.get("observer_errors")
        document = {"schema_version": 2, "wire_version": 2, "run_id": self.run_id, "process": process,
                    "explicit_selection": self.explicit, "actual_cases": list(dict.fromkeys(r["case_id"] for r in self.records)),
                    "counted_cases": [r["case_id"] for r in results], "results": results,
                    "records": self.records, "run_errors": self.errors, "completion": completed,
                    "earned_points": str(sum((Fraction(r["earned_points"]) for r in results), Fraction())),
                    "possible_points": str(sum((Fraction(r["points"]) for r in results), Fraction())),
                    "counts": {status: sum(r["status"] == status for r in results) for status in ("PASS", "FAIL", "UNIMPLEMENTED", "PREREQUISITE", "CRASH", "TIMEOUT", "INVALID", "NOT_RUN")},
                    "passed": completed["passed"] and process_complete}
        atomic_json(self.directory / "summary.json", document)
        print_summary(results, color=self.color, scope_complete=self.rows_observed(self.selected), run_complete=True)
        if not process_complete:
            print("[JUDGE] 本次运行异常结束或被中断。已取得的用例结果保留，整次运行未通过。", flush=True)
        if not results:
            print("[JUDGE] 没有收到用例记录。请检查 oslab_main 是否调用了测试函数。", flush=True)
        for error in self.errors:
            print("[JUDGE] INVALID：" + error["detail"], flush=True)
        print("[JUDGE] 运行记录保存在 " + str(self.directory), flush=True)
        return 0 if document["passed"] else 1


def selection(values):
    """筛选只取显式参数，菜单选择不改变guest执行。"""
    return {value.strip() for raw in values for value in raw.split(",") if value.strip()}


def observer(args, directory, run_id, scope=None):
    """读登记和筛选建立评判视图；绝不把筛选写入输入或启动参数。"""
    from course_catalog import TESTCASE as TESTS, inventory, load
    labs = selection(args.lab)
    groups = selection(args.group)
    cases = selection(args.case)
    phases = selection(args.phase)
    tests_root = Path(getattr(args, "tests", TESTS)).resolve()
    scope = Path(scope or tests_root).resolve()
    rows = inventory(tests_root, set(), set(), tests_root=tests_root)
    selected = inventory(scope, labs, cases, groups, phases, tests_root=tests_root)
    timeouts = {group["id"]: group.get("default_timeout_seconds", DEFAULT_WAIT_SECONDS)
                for group in load(tests_root=tests_root)["groups"]}
    for row in rows + selected:
        row.setdefault("default_timeout_seconds", timeouts[row["group_name"]])
    terminal = None
    if sys.stdin.isatty() and sys.stdout.isatty() and os.environ.get("V") != "1":
        terminal = JudgeTerminal(sys.stdout.buffer)
        print("[JUDGE] 完整串口输出保存在 uart.log。要在终端看每一条记录，用 make judge V=1。", flush=True)
    return StreamJudge(rows, selected, explicit=True,
                       directory=directory, run_id=run_id, color=args.color, terminal=terminal)
