#!/usr/bin/env python3
"""启动前选择要评判的结果。实际运行哪些测试仍由内核决定。"""
from __future__ import annotations

from dataclasses import dataclass
import os
from pathlib import Path
import select
import shutil
import sys
import termios
import tty
import unicodedata

# 支持维护工具按文件导入，也支持直接执行本工程入口。
sys.path.insert(0, str(Path(__file__).resolve().parent))
from course_paths_bootstrap import paths


@dataclass(frozen=True)
class Selection:
    labs: tuple[str, ...]
    cases: tuple[str, ...] = ()
    phases: tuple[str, ...] = ()
    groups: tuple[str, ...] = ()


@dataclass(frozen=True)
class Row:
    key: tuple
    title: str
    depth: int
    parent: tuple | None
    choice: Selection | None
    branch: bool = False


class Menu:
    """方向键只管显示，回车确认当前行所对应的范围。"""
    def __init__(self, entries):
        self.entries = entries
        self.expanded = set()
        self.focus = ('all',)

    def rows(self):
        visible = []
        open_parents = {None}
        for row in self.entries:
            if row.parent in open_parents:
                visible.append(row)
                if row.key in self.expanded:
                    open_parents.add(row.key)
        return visible

    def move(self, key):
        rows = self.rows()
        position = next(i for i, row in enumerate(rows) if row.key == self.focus)
        row = rows[position]
        if key == 'up':
            self.focus = rows[max(0, position - 1)].key
        elif key == 'down':
            self.focus = rows[min(len(rows) - 1, position + 1)].key
        elif key == 'right' and row.branch:
            self.expanded.add(row.key)
        elif key == 'left':
            if row.key in self.expanded:
                self.expanded.remove(row.key)
            elif row.parent is not None:
                self.focus = row.parent

    def selection(self):
        return next(row.choice for row in self.entries if row.key == self.focus)


def case_rows(row, parent, depth):
    case_id = row['id']
    lab = (str(row['lab']),)
    key = ('case', case_id)
    label = f"{row['display']}  {row['name']}"
    if row['display'] != case_id:
        label += f" ({case_id})"
    branch = len(row.get('phases', ())) > 1
    yield Row(key, label, depth, parent, Selection(lab, (case_id,)), branch)
    if branch:
        titles = row.get('phase_titles', {})
        for phase in row['phases']:
            title = f"{phase}  {titles[phase]}" if phase in titles else phase
            yield Row(('phase', case_id, phase), title, depth + 1, key,
                      Selection(lab, (case_id,), (phase,)))


def load_menu(testcase: Path) -> Menu:
    """有多个组的实验才显示组名。只有一个用例的组直接列出该用例。"""
    testcase = testcase.resolve()
    paths.add_test_imports(testcase)
    from course_catalog import inventory, load
    data = load(tests_root=testcase)
    by_group = {}
    for row in inventory(testcase, set(), set(), tests_root=testcase):
        by_group.setdefault(row['group_name'], []).append(row)
    groups = {}
    for group in data['groups']:
        if group['id'] in by_group:
            groups.setdefault(group['lab'], []).append(group)
    experiments = sorted(data['experiments'], key=lambda row: row['id'])
    if not groups or {row['id'] for row in experiments} != set(groups):
        raise ValueError('实验登记未完整覆盖公开用例')
    labs = tuple(str(row['id']) for row in experiments)
    entries = [Row(('all',), 'all — 全部用例', 0, None, Selection(labs), True)]
    for experiment in experiments:
        number = experiment['id']
        title = experiment['title'] + ('（选做）' if experiment.get('optional') else '')
        key = ('lab', number)
        lab = (str(number),)
        entries.append(Row(key, f'实验{number}：{title}', 1, ('all',), Selection(lab), True))
        for group in groups[number]:
            name = group['id']
            members = by_group[name]
            parent, depth = key, 2
            if len(groups[number]) > 1 and len(members) > 1:
                parent, depth = ('group', name), 3
                label = f"{group['title']}  {len(members)} 项"
                entries.append(Row(parent, label, 2, key, Selection(lab, groups=(name,)), True))
            for row in members:
                entries.extend(case_rows(row, parent, depth))
    entries.append(Row(('cancel',), 'cancel — 取消', 0, None, None))
    return Menu(entries)


def _fit(text, width):
    """按终端列数截断中文行，避免长名称折行改变焦点显示。"""
    result, used = [], 0
    for character in text:
        size = 0 if unicodedata.combining(character) else 2 if unicodedata.east_asian_width(character) in 'WF' else 1
        if used + size > width:
            break
        result.append(character)
        used += size
    return ''.join(result)


def _render(menu):
    columns, height = shutil.get_terminal_size((80, 24))
    rows = menu.rows()
    position = next(i for i, row in enumerate(rows) if row.key == menu.focus)
    visible = max(1, height - 5)
    start = max(0, min(position - visible + 1, len(rows) - visible))
    lines = ['选择要看的结果。内核运行哪些测试由代码决定。',
             '↑↓ 移动  → 展开  ← 收起或返回  Enter 确认当前行  Esc/Ctrl-C 取消', '']
    for row in rows[start:start + visible]:
        marker = ('▾' if row.key in menu.expanded else '▸') if row.branch else ' '
        label = _fit(('> ' if row.key == menu.focus else '  ') + '  ' * row.depth + marker + ' ' + row.title, max(1, columns - 1))
        lines.append('\x1b[7m' + label + '\x1b[0m' if row.key == menu.focus else label)
    if len(rows) > visible:
        lines.append(f'可见 {start + 1}–{min(len(rows), start + visible)} / {len(rows)}')
    sys.stdout.write('\x1b[H\x1b[2J' + '\r\n'.join(_fit(line, columns - 1) if '\x1b' not in line else line for line in lines))
    sys.stdout.flush()


def _key(fd):
    byte = os.read(fd, 1)
    if byte in (b'', b'\x03'):
        return 'cancel'
    if byte in (b'\r', b'\n'):
        return 'enter'
    if byte != b'\x1b':
        return ''
    # 独立Esc取消；方向键的CSI/SS3序列完整消费，绝不留给后续串口。
    sequence = byte
    for _ in range(8):
        if not select.select([fd], [], [], .08)[0]:
            return 'cancel'
        sequence += os.read(fd, 1)
        if len(sequence) == 2 and sequence[-1:] not in (b'[', b'O'):
            return 'cancel'
        if len(sequence) > 2 and 0x40 <= sequence[-1] <= 0x7e:
            return {b'A': 'up', b'B': 'down', b'C': 'right', b'D': 'left'}.get(sequence[-1:], '')
    return ''


def choose(testcase: Path) -> Selection | None:
    menu = load_menu(testcase)
    # 自动化和管道缺省全部评判；连一次read也不对非TTY输入执行。
    if not (sys.stdin.isatty() and sys.stdout.isatty()):
        return menu.selection()
    fd = sys.stdin.fileno()
    state = termios.tcgetattr(fd)
    try:
        tty.setraw(fd, termios.TCSANOW)
        sys.stdout.write('\x1b[?1049h\x1b[?25l')
        while True:
            _render(menu)
            key = _key(fd)
            if key == 'cancel':
                return None
            if key == 'enter':
                return menu.selection()
            menu.move(key)
    except KeyboardInterrupt:
        return None
    finally:
        # 丢弃尚未处理的菜单按键，然后恢复原终端；正常启动再接收新的串口输入。
        termios.tcflush(fd, termios.TCIFLUSH)
        termios.tcsetattr(fd, termios.TCSANOW, state)
        sys.stdout.write('\x1b[?25h\x1b[?1049l')
        sys.stdout.flush()
