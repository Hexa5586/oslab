#!/usr/bin/env python3
"""本工程正常run/judge共用启动、输入与二进制输出；debug才暂停CPU。"""
from __future__ import annotations

import argparse
import contextlib
import hashlib
import json
import os
from pathlib import Path
import selectors
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import termios
import threading
import time
import tomllib
import tty

# 支持维护工具按文件导入，也支持直接执行本工程入口。
sys.path.insert(0, str(Path(__file__).resolve().parent))
from course_paths_bootstrap import paths

PROJECT = Path(__file__).resolve().parents[1]
PREFIX = b"@@OSLAB-JUDGE "
FIRMWARE = paths.opensbi_firmware
DEFAULT_KERNEL = Path("/tmp/oslab/kernel.elf")


def save(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def unique_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError("课程输入事件JSON字段重复")
        result[key] = value
    return result


class Inputs:
    """正常run也响应课程公开输入事件；过滤和judge结果不参与刺激决策。"""
    def __init__(self, output, log, control=None):
        self.output, self.log, self.control = output, log, control
        self.buffer = bytearray()
        self.history = bytearray()
        self.parsed_offset = 0
        self.matched_offset = 0
        self.pending = []
        self.silent = False
        self.output_end = None
        self.sent = []
        self.errors = []

    def send(self, data, source, **facts):
        self.output.write(data)
        self.output.flush()
        self.sent.append({"source": source, "hex": data.hex(), **facts})
        save(self.log, {"events": self.sent, "errors": self.errors})

    def drain_pending(self):
        while self.pending:
            request = self.pending[0]
            start = max(self.matched_offset, request["armed_offset"])
            position = self.history.find(request["marker"], start)
            if position < 0:
                return
            self.matched_offset = position + len(request["marker"])
            self.pending.pop(0)
            self.send(request["data"], "course-uart-after",
                      after_hex=request["marker"].hex(), matched_guest_offset=position,
                      host_observed_guest_offset=len(self.history))

    def feed(self, data):
        self.history.extend(data)
        # 已登记刺激持续观察真实字节，不受窗口和judge过滤控制。
        self.drain_pending()
        if self.silent:
            return
        self.buffer.extend(data)
        while True:
            if self.output_end is not None:
                position = self.buffer.find(self.output_end)
                if position < 0:
                    return
                self.parsed_offset += position + len(self.output_end)
                del self.buffer[:position + len(self.output_end)]
                self.output_end = None
            if b"\n" not in self.buffer:
                return
            line, _, self.buffer = self.buffer.partition(b"\n")
            self.parsed_offset += len(line) + 1
            if not line.startswith(PREFIX):
                continue
            try:
                event = json.loads(line[len(PREFIX):].decode("utf-8"), object_pairs_hook=unique_object)
                if not isinstance(event, dict) or type(event.get("schema_version")) is not int or event["schema_version"] != 2:
                    continue
                if event.get("event") == "uart_window" and event.get("terminal") is True:
                    self.silent = True
                    self.buffer.clear()
                    return
                if event.get("event") in ("output_begin", "observe_begin"):
                    if any(type(event.get(key)) is not int or event[key] <= 0 for key in ("attempt", "index")):
                        raise ValueError("输出窗口缺少正整数attempt/index")
                    marker = {"schema_version": 2, "event": "output_end",
                              "attempt": event["attempt"], "index": event["index"]}
                    self.output_end = PREFIX + json.dumps(marker, separators=(",", ":")).encode() + b"\n"
                if event.get("event") == "graphics_capture":
                    attempt, index = event.get("attempt"), event.get("index")
                    if type(attempt) is not int or attempt <= 0 or type(index) is not int or index <= 0:
                        raise ValueError("截图缺少正整数attempt/index")
                    directory = self.log.parent / "captures"
                    directory.mkdir(exist_ok=True)
                    path = directory / f"{attempt}-{index}.ppm"
                    # 只执行一次真实screendump，不按像素内容重试等待正确画面。
                    # 固定刷新窗口与截图均属于正常run流程，不读取judge结论。
                    time.sleep(.15)
                    error = None
                    try:
                        self.control.command("screendump", {"filename": str(path), "device": "virtio-gpu0", "head": 0})
                    except (OSError, RuntimeError) as problem:
                        error = str(problem)
                        self.errors.append(error)
                    save(directory / f"{attempt}-{index}.json", {"attempt": attempt, "index": index, "path": str(path), "error": error})
                    self.send(b"C", "course-capture-ack")
                if event.get("event") == "input" and event.get("device") == "keyboard":
                    code, down, pairs = event.get("code"), event.get("down"), event.get("pairs")
                    if type(code) is not int or not 0 <= code <= 255 or down not in (0, 1) or type(pairs) is not int or not 0 <= pairs <= 64:
                        raise ValueError("键盘输入的code/down/pairs无效")
                    states = [bool(down)] if not pairs else [state for _ in range(pairs) for state in (True, False)]
                    for state in states:
                        self.control.command("input-send-event", {"events": [{"type": "key", "data": {"down": state, "key": {"type": "number", "data": code}}}]})
                        time.sleep(.01)
                    self.sent.append({"source": "course-keyboard", "code": code, "down": down, "pairs": pairs})
                    self.send(b"K", "course-keyboard-ack")
                if event.get("event") == "input" and event.get("device") != "keyboard":
                    if event.get("device") != "uart" or not isinstance(event.get("hex"), str):
                        raise ValueError("未支持的课程input事件")
                    text = event["hex"]
                    if len(text) % 2 or any(c not in "0123456789abcdefABCDEF" for c in text):
                        raise ValueError("UART input.hex必须为成对十六进制字节")
                    if "after_hex" in event:
                        marker = event["after_hex"]
                        if not isinstance(marker, str) or not marker or len(marker) % 2 or any(c not in "0123456789abcdefABCDEF" for c in marker):
                            raise ValueError("UART after_hex必须是非空成对十六进制marker")
                        self.pending.append({"marker": bytes.fromhex(marker), "data": bytes.fromhex(text), "armed_offset": self.parsed_offset})
                        self.drain_pending()
                    else:
                        self.send(bytes.fromhex(text), "course-uart")
            except (UnicodeDecodeError, ValueError, OSError, RuntimeError) as error:
                # 相同错误两命令都保存；不会因评判器失败改变输入或重启guest。
                self.errors.append(str(error))
                save(self.log, {"events": self.sent, "errors": self.errors})


class Control:
    """启动器独占QMP，仅记录事件与正常清理；评判器只取得最终事实。"""
    def __init__(self, path):
        self.path = path
        self.events = []
        self.error = None
        self.connection = None
        self.thread = threading.Thread(target=self.read, daemon=True)
        self.responses = {}
        self.response_ready = threading.Condition()
        self.sequence = 0
        self.ready = threading.Event()
        self.closed = threading.Event()

    def read(self):
        try:
            deadline = time.monotonic() + 5
            while not self.path.is_socket() and not self.closed.is_set():
                if time.monotonic() >= deadline:
                    raise RuntimeError("QMP正常启动接口未就绪")
                self.closed.wait(.01)
            if self.closed.is_set():
                return
            self.connection = socket.socket(socket.AF_UNIX)
            self.connection.settimeout(.2)
            self.connection.connect(str(self.path))
            buffer = b""
            capabilities = False
            while not self.closed.is_set():
                try:
                    data = self.connection.recv(65536)
                except ConnectionResetError:
                    # 部分 QEMU 在确认 quit 并报告 host-qmp-quit 后以 RST 代替 EOF。
                    # 两条消息缺一、最后一行被截断或普通运行时断开，仍记录错误。
                    reply = self.responses.get("normal-cleanup", {})
                    stopped = any(e.get("event") == "SHUTDOWN"
                                  and e.get("data", {}).get("reason") == "host-qmp-quit"
                                  and e.get("data", {}).get("guest") is False
                                  for e in self.events)
                    if "return" in reply and "error" not in reply and stopped and not buffer:
                        break
                    raise
                except socket.timeout:
                    continue
                if not data:
                    break
                buffer += data
                while b"\n" in buffer:
                    line, buffer = buffer.split(b"\n", 1)
                    event = json.loads(line)
                    self.events.append(event)
                    if "id" in event:
                        with self.response_ready:
                            self.responses[event["id"]] = event
                            self.response_ready.notify_all()
                    if "QMP" in event:
                        self.connection.sendall(b'{"execute":"qmp_capabilities","id":"caps"}\n')
                        capabilities = True
                    if capabilities and event.get("id") == "caps":
                        if "return" not in event:
                            raise RuntimeError("QMP capabilities被拒绝")
                        self.ready.set()
        except (OSError, ValueError, RuntimeError) as error:
            if not self.closed.is_set():
                self.error = str(error)

    def command(self, name, arguments):
        if not self.ready.wait(5) or self.connection is None:
            raise RuntimeError(self.error or "QMP未能正常握手")
        self.sequence += 1
        identifier = "course-" + str(self.sequence)
        self.connection.sendall(json.dumps({"execute": name, "arguments": arguments, "id": identifier}).encode() + b"\n")
        with self.response_ready:
            if not self.response_ready.wait_for(lambda: identifier in self.responses, timeout=5):
                raise RuntimeError("QMP命令未返回：" + name)
            result = self.responses.pop(identifier)
        if "error" in result:
            raise RuntimeError("QMP命令失败：" + str(result["error"]))
        return result.get("return")

    def quit(self):
        if not self.ready.wait(5) or self.connection is None:
            raise RuntimeError(self.error or "QMP未能正常握手")
        self.connection.sendall(b'{"execute":"quit","id":"normal-cleanup"}\n')

    def close(self):
        # 让已退出QEMU的最后SHUTDOWN/EOF先进入持久事实，再关闭本次连接。
        self.thread.join(timeout=1)
        self.closed.set()
        if self.connection:
            self.connection.close()
        self.thread.join(timeout=1)


@contextlib.contextmanager
def terminal_input():
    """两个命令采用相同终端模式；保留ISIG让Ctrl-C进入正常QMP清理。"""
    state = None
    if sys.stdin.isatty():
        state = termios.tcgetattr(sys.stdin.fileno())
        tty.setcbreak(sys.stdin.fileno())
    try:
        yield
    finally:
        if state is not None:
            termios.tcsetattr(sys.stdin.fileno(), termios.TCSADRAIN, state)


def elf_digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def running_kernel(kernel, build_dir):
    """共用的运行文件必须与当前工程成功构建的 ELF 相同。"""
    if not kernel.is_file():
        raise ValueError(f"找不到内核文件 {kernel}。请在当前工程先执行 make build。")
    elf = kernel.resolve(strict=True)
    digest = elf_digest(elf)
    if kernel == DEFAULT_KERNEL:
        try:
            local = elf_digest(build_dir / "kernel.elf")
        except OSError as error:
            raise ValueError("没有可用的本地内核。请在当前工程先成功执行 make build。") from error
        if local != digest:
            raise ValueError("共用内核与本工程上次构建的文件不同。请确认当前目录，再执行 make build。")
    return elf, digest


def launch(args, mode, *, project=PROJECT, observer_factory=None):
    """运行已有内核，选择用例不改变 QEMU 参数或输入。"""
    elf, digest = running_kernel(args.kernel, args.build_dir)
    firmware_value = args.firmware or FIRMWARE
    firmware = Path(firmware_value).resolve(strict=True)
    executable = shutil.which(args.qemu)
    if not executable:
        raise ValueError("找不到QEMU：" + args.qemu)
    session = args.build_dir.resolve() / f"launch-{time.time_ns()}"
    session.mkdir(parents=True)
    raw_path = session / "uart.log"
    judge = observer_factory(args, session, session.name) if observer_factory else None
    tokens = tomllib.loads((project / "config/qemu.toml").read_text())["argv"]
    base_argv = [executable, *[v.replace("@OPENSBI_FW_DYNAMIC@", str(firmware)).replace("@KERNEL_ELF@", str(elf)) for v in tokens]]
    # 只换显示后端。即使不打开窗口，显卡、输入设备和评测截屏仍要可用。
    if args.display == "1":
        base_argv[base_argv.index("-display") + 1] = "gtk"
    record = {"mode": mode, "kernel": str(elf), "kernel_sha256": digest,
              "firmware": str(firmware), "platform_argv": base_argv,
              "raw": str(raw_path), "launcher_pid": os.getpid()}
    observer_errors = []
    with tempfile.TemporaryDirectory(prefix="oslab-qmp-") as temporary:
        qmp = Path(temporary) / "control.sock"
        argv = [*base_argv, "-qmp", f"unix:{qmp},server=on,wait=off"]
        if mode == "debug":
            with socket.socket() as reserve:
                reserve.bind(("127.0.0.1", 0))
                port = reserve.getsockname()[1]
            argv += ["-S", "-gdb", f"tcp:127.0.0.1:{port}"]
            script = session / "debug.gdb"
            # 按源码行下断点可能已经越过了调整 sp 的函数序言。
            # 只在解析入口符号时用 C 表达式，到断点后仍按源码选择 C 或 Rust。
            script.write_text("set pagination off\nset confirm off\nfile " + json.dumps(str(elf)) +
                              f"\ntarget remote 127.0.0.1:{port}\n"
                              "set language c\nhbreak *oslab_main\nset language auto\ncontinue\n")
            record.update(gdb_port=port, gdb_script=str(script))
            print("GDB " + shlex.join([args.gdb, "-x", str(script)]), flush=True)
        record["argv"] = argv
        save(session / "launch.json", record)
        if os.environ.get("V") == "1":
            print("QEMU " + shlex.join(argv), flush=True)
        else:
            print(f"QEMU 启动内核：{elf}", flush=True)
        print("原始输出：" + str(raw_path), flush=True)
        with raw_path.open("wb", buffering=0) as raw, (session / "stderr.log").open("wb", buffering=0) as err:
            process = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE, start_new_session=True, bufsize=0)
            record["qemu_pid"] = process.pid
            save(session / "launch.json", record)
            control = Control(qmp)
            control.thread.start()
            inputs = Inputs(process.stdin, session / "input-events.json", control)
            save(inputs.log, {"events": [], "errors": []})
            selector = selectors.DefaultSelector()
            selector.register(process.stdout, selectors.EVENT_READ, "stdout")
            selector.register(process.stderr, selectors.EVENT_READ, "stderr")
            try:
                selector.register(sys.stdin, selectors.EVENT_READ, "stdin")
            except (OSError, ValueError):
                pass  # /dev/null等不能epoll的输入没有终端字节，课程input仍可用。
            stop_reason, forced = None, False
            deadline = time.monotonic() + args.timeout if args.timeout else None

            def stop(reason):
                nonlocal stop_reason, forced
                stop_reason = reason
                if process.poll() is not None:
                    return
                try:
                    control.quit()
                    process.wait(timeout=5)
                except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
                    record["cleanup_error"] = str(error)
                    forced = True
                    process.terminate()
                    try:
                        process.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()

            def consume(data, channel):
                if channel == "stdout":
                    raw.write(data)
                    # 交互式 judge 跟随记录边界显示进度。原始日志和输入处理始终使用完整字节。
                    if not getattr(judge, "terminal", None):
                        sys.stdout.buffer.write(data)
                        sys.stdout.buffer.flush()
                    inputs.feed(data)
                    if judge is not None:
                        try:
                            judge.feed(data)
                        except Exception as error:
                            observer_errors.append(str(error))
                else:
                    err.write(data)
                    sys.stderr.buffer.write(data)
                    sys.stderr.buffer.flush()

            try:
                with terminal_input():
                    while any(key.data != "stdin" for key in selector.get_map().values()):
                        try:
                            ready = selector.select(.05)
                        except KeyboardInterrupt:
                            stop("interrupted")
                            continue
                        for key, _ in ready:
                            data = os.read(key.fd, 65536)
                            if not data:
                                selector.unregister(key.fileobj)
                                continue
                            if key.data == "stdin":
                                if process.poll() is None:
                                    try:
                                        inputs.send(data, "terminal")
                                    except BrokenPipeError:
                                        pass
                            else:
                                # 先处理共同刺激，再交只读observer；判题错误不会停止guest。
                                consume(data, key.data)
                        if stop_reason is None:
                            detail = None
                            if deadline and time.monotonic() >= deadline:
                                detail = f"超过显式指定的整体运行期限（{args.timeout:g}秒）"
                            elif judge is not None:
                                detail = judge.timeout_reason()
                            if detail:
                                record["timeout_detail"] = detail
                                print("运行超时：" + detail, flush=True)
                                stop("timeout")
                    process.wait()
            except KeyboardInterrupt:
                stop("interrupted")
                # 信号可能落在读写阶段；QMP结束后仍排空管道，保存最后一个已完成测试用例的输出。
                for stream, channel in ((process.stdout, "stdout"), (process.stderr, "stderr")):
                    while True:
                        data = os.read(stream.fileno(), 65536)
                        if not data:
                            break
                        consume(data, channel)
            finally:
                if process.poll() is None:
                    stop("launcher-error")
                selector.close()
                for stream in (process.stdin, process.stdout, process.stderr):
                    stream.close()
                control.close()
            record.update(exit_code=process.returncode, stop_reason=stop_reason, forced_stop=forced,
                          guest_shutdown=any(e.get("event") == "SHUTDOWN" and e.get("data", {}).get("guest") is True for e in control.events),
                          qmp_quit=bool(stop_reason) and not forced, qmp_error=control.error,
                          input_errors=inputs.errors, pending_inputs=len(inputs.pending), observer_errors=observer_errors)
            save(session / "qmp.json", control.events)
            save(session / "launch.json", record)
    print(f"QEMU终态：rc={process.returncode}；原因={stop_reason or 'guest自然结束'}", flush=True)
    if judge is not None:
        return judge.finish(record)
    return 124 if stop_reason == "timeout" else 130 if stop_reason == "interrupted" else process.returncode or (2 if inputs.errors else 0)


def main(mode, *, project=PROJECT):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kernel", type=Path, default=DEFAULT_KERNEL)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--firmware", default=None)
    parser.add_argument("--qemu", default="qemu-system-riscv64")
    parser.add_argument("--gdb", default="gdb-multiarch")
    parser.add_argument("--display", metavar="{0,1}", default=os.environ.get("OSLAB_DISPLAY", "0"),
                        help="0 只用终端（默认），1 同时打开 QEMU 图形窗口")
    parser.add_argument("--timeout", type=float, default=0,
                        help="显式设置整体运行期限（秒）；默认run不限时，judge按用例期限等待")
    observer_factory = None
    if mode == "judge":
        parser.add_argument("--tests", type=Path, default=paths.tests)
        parser.add_argument("--color", choices=("auto", "always", "never"), default=os.environ.get("COLOR", "auto"))
        for name in ("lab", "group", "case", "phase"):
            parser.add_argument("--" + name, action="append", default=[], help="只过滤输出评判，不控制guest执行")
    args = parser.parse_args()
    # 在打开评判菜单或创建运行记录之前检查设置。三个启动入口使用同一规则。
    if args.display not in ("0", "1"):
        parser.error("显示参数只接受 0（只用终端）或 1（同时打开图形窗口）")
    if args.display == "1" and not (os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
        parser.error("未找到桌面。请在 Ubuntu 桌面的终端中打开图形窗口，或去掉显示参数只用终端")
    if args.timeout < 0:
        parser.error("运行期限不能为负数；0表示不限时")
    if mode == "debug":
        args.timeout = None
    if mode == "judge":
        interactive = not any((args.lab, args.group, args.case, args.phase))
        # 先让学生看到构建错误。菜单可能停留很久，选择结束后 launch 还会重新核对。
        if interactive and args.kernel in (DEFAULT_KERNEL, args.build_dir / "kernel.elf"):
            try:
                running_kernel(args.kernel, args.build_dir)
            except (OSError, ValueError) as error:
                parser.exit(2, f"启动失败：{error}\n")
        try:
            if interactive:
                from judge_selector import choose
                selected = choose(args.tests)
                if selected is None:
                    print("已取消评判；未启动内核。", flush=True)
                    return 0
                args.lab = list(selected.labs)
                args.group = list(selected.groups)
                args.case = list(selected.cases)
                args.phase = list(selected.phases)
            # 公开判据与登记都属于testcase；没有从另一份课程树静默回退的路径。
            paths.add_test_imports(args.tests)
            from stream_judge import observer
        except (ImportError, OSError, ValueError) as error:
            parser.exit(2, f"无法读取课程评判信息：{error}\n")
        observer_factory = observer
    def interrupted(_signum, _frame):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupted)
    try:
        return launch(args, mode, project=project, observer_factory=observer_factory)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(2, f"启动失败：{error}\n")
