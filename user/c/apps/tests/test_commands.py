"""在宿主上检查十一个程序的参数、字节输出和错误路径，不改课程镜像。"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

APPS = Path(__file__).resolve().parents[1]
USER = APPS.parent


class Commands(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory(prefix="oslab-commands-")
        cls.addClassCleanup(temp.cleanup)
        cls.output = Path(temp.name)
        headers = [USER / "include", *(USER / "lib").glob("*/include")]
        for app in "echo touch cp wc hexdump grep head calc ls stat mv".split():
            subprocess.run([
                "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                *["-I" + str(path) for path in headers],
                APPS / app / "main.c", APPS / "command.c",
                USER / "lib/app/src/string.c", APPS / "tests/host_files.c",
                "-o", cls.output / app,
            ], check=True)

    def invoke(self, command, data=b"Hi", status=0, **env):
        name, *args = command.split()
        result = subprocess.run([self.output / name, *args], input=data, capture_output=True,
                                env={**os.environ, **env}, timeout=5)
        self.assertEqual(result.returncode, status, (command, result.stdout, result.stderr))
        return result

    def test_echo_and_signed_integers(self):
        self.assertEqual(self.invoke("echo").stdout, b"\n")
        self.assertEqual(self.invoke("echo hello kernel").stdout, b"hello kernel\n")
        for expression, expected in [
            ("1 + 2", 3), ("-2 - 4", -6), ("-7 / 3", -2), ("-7 % 3", -1),
            ("-2147483648 x -2147483648", 1 << 62), ("-2147483648 / -1", 1 << 31),
        ]:
            self.assertEqual(self.invoke("calc " + expression).stdout, f"{expected}\n".encode())
        for bad in ["2147483648 x 1", "-2147483649 + 2", "+ + 1", "3 xx 4", "3 / 4 5"]:
            self.invoke("calc " + bad, status=2)
        for op in ("/", "%"):
            self.assertIn(b"zero", self.invoke(f"calc 1 {op} 0", status=1).stdout)

    def test_create_and_copy(self):
        self.assertEqual(self.invoke("touch notes").stderr, b"")
        self.assertEqual(self.invoke("touch empty").stderr, b"create empty\n")
        self.assertIn(b"no free", self.invoke("touch full", status=1).stdout)
        for data in (b"", b"a\0b", bytes(range(256)) * 400):
            self.assertEqual(self.invoke("cp notes copy", data).stderr, b"create copy\n" + data)
        for bad in ("cp missing copy", "cp notes notes", "cp notes full", "cp notes ../x"):
            self.assertEqual(self.invoke(bad, status=1).stderr, b"")
        failed = self.invoke("cp notes copy", status=1, FAIL_COPY="1")
        self.assertEqual(failed.stderr, b"create copy\ndelete copy\n")
        too_big = self.invoke("cp notes copy", b"x" * 102401, status=1)
        self.assertEqual(too_big.stderr, b"")
        self.assertIn(b"too large", too_big.stdout)

    def test_file_end_and_whitespace(self):
        self.assertEqual(self.invoke("wc notes").stdout, b"0 1 2 notes\n")
        self.assertEqual(self.invoke("wc notes", b"").stdout, b"0 0 0 notes\n")
        sample = b"A\tB C\r\n\nHi"
        self.assertEqual(self.invoke("wc notes", sample).stdout, b"2 4 10 notes\n")
        self.assertEqual(self.invoke("head -n 1 notes", sample).stdout, b"A\tB C\r\n")
        self.assertEqual(self.invoke("head -n 0 notes", sample).stdout, b"")
        self.assertEqual(self.invoke("head notes", b"x\n" * 11).stdout, b"x\n" * 10)
        self.assertEqual(self.invoke("head notes", sample).stdout, sample)
        for n in ("-1", "no", "4294967296"):
            self.invoke(f"head -n {n} notes", status=2)
        lines = b"x x\nnone\na\0x"
        self.assertEqual(self.invoke("grep x notes", lines).stdout, b"x x\na\0x\n")
        self.assertEqual(self.invoke("grep X notes", lines, status=1).stdout, b"")

    def test_hex_rows_and_output_errors(self):
        data = b"0123456789abcdef\0\xff"
        rows = self.invoke("hexdump notes", data).stdout.splitlines()
        self.assertEqual(rows[0], b"00000000  30 31 32 33 34 35 36 37 38 39 61 62 63 64 65 66  |0123456789abcdef|")
        self.assertEqual(rows[1], b"00000010  00 ff" + b" " * 44 + b"|..|")
        self.assertEqual(self.invoke("hexdump -n 16 notes", data).stdout, rows[0] + b"\n")
        self.invoke("hexdump notes", status=1, FAIL_OUTPUT="1")

    def test_directory_information_and_rename(self):
        last = b"0123456789abcdef" * 3
        self.assertEqual(self.invoke("ls").stdout, b"notes\n" + last + b"\n")
        self.assertEqual(self.invoke("ls -l").stdout, b"2 notes\n0 " + last + b"\n")
        self.assertEqual(self.invoke("stat notes").stdout, b"2 notes\n")
        self.assertEqual(self.invoke("mv notes new").stderr, b"rename notes new\n")
        self.invoke("mv notes notes")
        self.assertEqual(self.invoke("mv notes taken", status=1).stderr, b"")
        self.invoke("stat missing", status=1)
        for command in ("ls", "stat notes", "mv notes new"):
            self.assertIn("选做", self.invoke(command, status=1, NO_EXT="1").stdout.decode())
