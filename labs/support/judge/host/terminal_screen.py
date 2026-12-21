"""真实 mini-vi UART 所需的 ANSI 子集；没有目标端 hook 或外部依赖。"""
import re

CSI = re.compile(rb"\x1b\[([0-9;?]*)([@-~])")


def frames(raw: bytes) -> list[dict]:
    """只采纳 alternate screen 内以 show-cursor 完成的可见画面。"""
    cells = [list(' ' * 30) for _ in range(30)]
    row = column = 0
    alternate = False
    painted = set()
    snapshots = []
    at = 0
    while at < len(raw):
        byte = raw[at]
        if byte == 27:
            match = CSI.match(raw, at)
            if match is None:
                raise ValueError('不完整或不支持的终端转义序列')
            parameters, command = match.groups()
            if parameters == b'?1049' and command in (b'h', b'l'):
                alternate = command == b'h'
                painted = set()
                if alternate:
                    cells = [list(' ' * 30) for _ in range(30)]
                    row = column = 0
            elif command in (b'H', b'f'):
                parts = [int(x or b'1') for x in parameters.split(b';')]
                row, column = (parts + [1])[:2]
                row -= 1; column -= 1
                if alternate and not (0 <= row < 30 and 0 <= column < 30):
                    raise ValueError('光标超过固定30×30屏幕')
            elif command == b'J' and parameters == b'2':
                cells = [list(' ' * 30) for _ in range(30)]
            elif command == b'm':
                pass  # SGR影响属性，不改变字符或位置。
            elif parameters == b'?25' and command in (b'h', b'l'):
                if command == b'l':
                    painted = set()
                elif alternate and len(painted) == 900:
                    snapshots.append({'rows': [''.join(line) for line in cells],
                                      'cursor': [row + 1, column + 1], 'offset': match.end()})
                    painted = set()
            else:
                raise ValueError('不支持的ANSI命令')
            at = match.end()
            continue
        if alternate:
            if 32 <= byte <= 126:
                if not (0 <= row < 30 and 0 <= column < 30):
                    raise ValueError('正文写出固定30×30屏幕')
                cells[row][column] = chr(byte)
                painted.add((row, column))
                # 最后一列后的自动换行推迟到下个可见字符；本应用先发送CUP。
                column += 1
            elif byte == 13:
                column = 0
            elif byte == 10:
                row += 1
            else:
                raise ValueError('alternate screen含未解释的控制字节')
        at += 1
    return snapshots


def matches(frame: dict, want: dict) -> bool:
    if not frame['rows'][28].startswith(want['mode'] + ' '):
        return False
    if want.get('cursor', frame['cursor']) != frame['cursor']:
        return False
    if any(frame['rows'][int(row) - 1] != text.ljust(30) for row, text in want['rows'].items()):
        return False
    return 'message' not in want or frame['rows'][29] == want['message'].ljust(30)
