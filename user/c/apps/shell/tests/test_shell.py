"""用管道观察 shell 的回显、命令提交和前台任务结束后的行为。"""
from pathlib import Path
import os
import selectors
import subprocess
import tempfile
import time
import unittest


SHELL = Path(__file__).resolve().parents[1]
USER = SHELL.parents[1]


class ShellInteraction(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix="oslab-shell-")
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.binary = Path(cls.temporary.name) / "shell"
        includes = [SHELL / "include", USER / "include"]
        includes += list((USER / "lib").glob("*/include"))
        subprocess.run([
            "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
            *["-I" + str(path) for path in includes],
            str(SHELL / "main.c"), str(SHELL / "parser.c"),
            str(USER / "lib/app/src/string.c"),
            str(SHELL / "tests/host_syscalls.c"), "-o", str(cls.binary),
        ], check=True)

    def run_shell(self, data):
        return subprocess.run([self.binary], input=data, capture_output=True,
                              check=True, timeout=5)

    def test_echo_arrives_before_enter_and_spawn_waits(self):
        with subprocess.Popen([self.binary], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE) as shell:
            try:
                with selectors.DefaultSelector() as selector:
                    selector.register(shell.stdout, selectors.EVENT_READ)
                    shell.stdin.write(b"cat note")
                    shell.stdin.flush()
                    output = bytearray()
                    deadline = time.monotonic() + 2
                    while b"oslab> cat note" not in output:
                        ready = selector.select(max(0, deadline - time.monotonic()))
                        self.assertTrue(ready, f"回车前没有逐字回显：{bytes(output)!r}")
                        chunk = os.read(shell.stdout.fileno(), 4096)
                        self.assertTrue(chunk, "shell在回显前已经退出")
                        output.extend(chunk)
                    # 尚未提交命令时，不能有spawn或额外的提示符。
                    selector.register(shell.stderr, selectors.EVENT_READ)
                    self.assertEqual(selector.select(0.05), [])
                    shell.stdin.write(b"\rexit\r")
                    shell.stdin.flush()
                    tail, spawned = shell.communicate(timeout=5)
                    self.assertEqual(shell.returncode, 0)
                    self.assertEqual(bytes(output) + tail,
                                     b"oslab> cat note\nshell: program not found (-2)\noslab> exit\n")
                    self.assertEqual(spawned, b"cat note\n")
            finally:
                if shell.poll() is None:
                    shell.kill()
                    shell.communicate()

    def test_enter_variants_submit_once(self):
        for end in (b"\n", b"\r", b"\r\n"):
            with self.subTest(end=end):
                run = self.run_shell(b"cat a" + end + b"cat b" + end + b"exit" + end)
                self.assertEqual(run.stdout,
                                 b"oslab> cat a\nshell: program not found (-2)\n"
                                 b"oslab> cat b\nshell: program not found (-2)\noslab> exit\n")
                self.assertEqual(run.stderr, b"cat a\ncat b\n")

    def test_backspace_and_delete_edit_the_command(self):
        run = self.run_shell(b"\x08\x7fcaxt\x08\x08t noteX\x7f\nexit\n")
        self.assertEqual(run.stderr, b"cat note\n")
        self.assertEqual(run.stdout,
                         b"oslab> caxt\b \b\b \bt noteX\b \b\n"
                         b"shell: program not found (-2)\noslab> exit\n")

    def test_separator_display_matches_backspace(self):
        run = self.run_shell(b"cat\t\x7f\v\x08\fnote\nexit\n")
        self.assertEqual(run.stderr, b"cat note\n")
        self.assertEqual(run.stdout,
                         b"oslab> cat \b \b \b \b note\n"
                         b"shell: program not found (-2)\noslab> exit\n")

    def test_spawn_errors_and_trap_are_distinct_and_recover(self):
        run = self.run_shell(b"none\nbadelf\nno-pages\nstub\nunexpected\ntrap\nok\nexit\n")
        self.assertEqual(run.stdout,
                         b"oslab> none\nshell: program not found (-2)\n"
                         b"oslab> badelf\nshell: invalid ELF (-8)\n"
                         b"oslab> no-pages\nshell: no memory or task slot (-12)\n"
                         b"oslab> stub\nshell: spawn not implemented (-38)\n"
                         b"oslab> unexpected\nshell: spawn failed (-9223372036854775808)\n"
                         b"oslab> trap\nshell: program stopped by a trap\n"
                         b"oslab> ok\noslab> exit\n")
        self.assertEqual(run.stderr, b"none\nbadelf\nno-pages\nstub\nunexpected\ntrap\nok\n")

    def test_invalid_completion_stops_before_reading_the_next_command(self):
        for name in (b"trap-zero", b"too-high", b"negative", b"other-child", b"zero-id"):
            with self.subTest(name=name):
                run = subprocess.run([self.binary], input=name + b"\nok\nexit\n",
                                     capture_output=True, timeout=5)
                self.assertEqual(run.returncode, 1)
                self.assertEqual(run.stdout, b"oslab> " + name + b"\nshell: invalid completion event\n")
                self.assertEqual(run.stderr, name + b"\n")

    def test_stdout_may_accept_only_part_of_a_line(self):
        for mode in ("short", "zero", "too-much"):
            with self.subTest(mode=mode):
                run = subprocess.run([self.binary], input=b"missing\nexit\n",
                                     env={**os.environ, "OSLAB_TEST_WRITE": mode},
                                     capture_output=True, timeout=5)
                if mode == "short":
                    self.assertEqual(run.returncode, 0)
                    self.assertEqual(run.stdout,
                                     b"oslab> missing\nshell: program not found (-2)\noslab> exit\n")
                else:
                    self.assertEqual(run.returncode, 1)
                    self.assertEqual(run.stdout, b"")
                    self.assertEqual(run.stderr, b"")

    def test_parse_error_does_not_submit_any_prefix(self):
        for command, message in (
                (b"exit now", b"invalid command syntax"),
                (b"cat a | cat", b"invalid command syntax"),
                (b"cat 'two words'", b"invalid command syntax"),
                (b"/cat notes", b"invalid program name"),
                (b"x" * 49, b"invalid program name"),
                (b"ok " + b"a" * 256, b"argument limit exceeded"),
                (b"ok" + b" a" * 32, b"argument limit exceeded")):
            with self.subTest(command=command):
                run = self.run_shell(command + b"\nok\nexit\n")
                self.assertEqual(run.stderr, b"ok\n")
                self.assertEqual(run.stdout, b"oslab> " + command + b"\nshell: " +
                                 message + b"\noslab> ok\noslab> exit\n")

    def test_last_legal_name_argument_count_and_line(self):
        longest_line = b"ok " + (b"a" * 255 + b" ") * 15 + b"z" * 252
        self.assertEqual(len(longest_line), 4095)
        commands = (b"x" * 48, b"ok" + b" a" * 31, longest_line)
        data = b"\n".join(commands) + b"\n"
        run = self.run_shell(data + b"exit\n")
        self.assertEqual(run.stderr, data)
        self.assertNotIn(b"limit exceeded", run.stdout)
        self.assertNotIn(b"too long", run.stdout)

    def test_empty_line_returns_to_prompt(self):
        run = self.run_shell(b"\r\nexit\n")
        self.assertEqual(run.stdout, b"oslab> \noslab> exit\n")
        self.assertEqual(run.stderr, b"")

    def test_unsubmitted_line_does_not_execute_at_end_of_input(self):
        run = self.run_shell(b"cat note")
        self.assertEqual(run.stdout, b"oslab> cat note")
        self.assertEqual(run.stderr, b"")

    def test_long_line_is_rejected_before_next_command(self):
        run = self.run_shell(b"cat " + b"a" * 4096 + b"\x08\ncat note\nexit\n")
        self.assertEqual(run.stderr, b"cat note\n")
        self.assertIn(b"shell: command line too long\n", run.stdout)
        self.assertTrue(run.stdout.endswith(
            b"oslab> cat note\nshell: program not found (-2)\noslab> exit\n"))


if __name__ == "__main__":
    unittest.main()
