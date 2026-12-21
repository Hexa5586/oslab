"""交互终端只显示用例进度和普通串口输出。原始字节由启动器另存。"""


class JudgeTerminal:
    def __init__(self, stream):
        self.stream = stream
        self.shown = 0

    def _write(self, data):
        if data:
            self.stream.write(data)
            self.stream.flush()

    def ordinary(self, line, *, complete):
        # shell 提示符和键盘回显没有换行。每次只写新到的部分，整行仍留给判定器。
        self._write(line[self.shown:])
        self.shown = 0 if complete else len(line)

    def begin(self, identity):
        variant, phase = identity["variant"], identity["phase"]
        part = "" if (variant, phase) == ("default", "main") else f"  {variant}/{phase}"
        message = f"[运行] {identity['case_id']}{part}  {identity['name']}\n"
        self._write(message.encode())

    def window(self, data, *, application=False):
        # 自动编辑会反复重绘整个终端。字节测试还可能含 NUL、转义序列或没有结尾 LF。
        # 短字节串以可打印形式显示，长输出、应用场景只显示本次实收长度。
        preview = f"  {data!r}" if not application and len(data) <= 48 else ""
        kind = "应用输出" if application else "串口输出"
        self._write(f"[{kind}] {len(data)} 字节{preview}\n".encode())
