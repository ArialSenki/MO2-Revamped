"""GideonRun against a real pseudoconsole, with Python standing in for Gideon:
its text read without the escape codes, the key it waits for, the stop, a
character split between two reads, and the start that fails."""

from __future__ import annotations

import ctypes
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import reforged_ui
from test_reforged_ui import RealRun

TALKER = (
    "import sys\n"
    "sys.stdout.write('\\x1b[32mhello\\x1b[0m world\\r\\n'); sys.stdout.flush()\n"
    "sys.stdin.readline()\n"
    "sys.stdout.write('got the key\\r\\n'); sys.stdout.flush()\n"
    "sys.exit(3)\n"
)
SLEEPER = "import time\ntime.sleep(60)\n"


class Standin(RealRun):
    """The run of a script in place of Gideon.exe."""

    script = TALKER

    def command(self, silent: bool = False) -> list[str]:
        return [sys.executable, "-I", "-c", self.script]


def wait_for(condition, seconds: float = 20.0) -> bool:
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if condition():
            return True
        time.sleep(0.05)
    return False


class PseudoconsoleRun(unittest.TestCase):
    def setUp(self) -> None:
        self.tool = Path(tempfile.mkdtemp(prefix="gideon-run-"))

    def tearDown(self) -> None:
        import shutil

        shutil.rmtree(self.tool, ignore_errors=True)

    def test_text_key_and_exit_code(self) -> None:
        run = Standin(self.tool)
        run.start()
        self.assertTrue(wait_for(lambda: "hello world" in run.poll()[0]))
        text, quiet = run.poll()
        self.assertNotIn("\x1b", text)
        self.assertNotIn("\r", text)
        self.assertGreaterEqual(quiet, 0)
        self.assertFalse(run.finished)
        run.answer()
        self.assertTrue(wait_for(lambda: run.finished))
        self.assertIn("got the key", run.poll()[0])
        self.assertEqual(run.exit_code, 3)
        # after the end nothing is written, and the handles close once
        run.answer()
        run.stop()
        run.close()
        self.assertEqual(run._handles, [])
        run.close()

    def test_stop_ends_a_process_that_does_not(self) -> None:
        run = Standin(self.tool)
        run.script = SLEEPER
        run.start()
        run.stop()
        self.assertTrue(wait_for(lambda: run.finished))
        self.assertEqual(run.exit_code, 1)
        run.close()

    def test_stop_and_answer_before_a_start_do_nothing(self) -> None:
        run = RealRun(self.tool)
        run.stop()
        run.answer()
        run.close()
        self.assertFalse(run.finished)

    def test_a_program_that_cannot_start_raises_and_closes_its_handles(self) -> None:
        class Missing(RealRun):
            def command(self, silent: bool = False) -> list[str]:
                return [str(self.tool / "missing" / "Gideon.exe")]

        run = Missing(self.tool)
        with self.assertRaises(OSError):
            run._start_pseudoconsole()
        # start() tries the pseudoconsole, warns, and then the hidden console
        with mock.patch.object(reforged_ui, "qWarning") as warning, self.assertRaises(OSError):
            run.start()
        self.assertIn("no pseudoconsole", warning.call_args[0][0])

    def test_a_pseudoconsole_that_cannot_be_created_falls_back(self) -> None:
        real = reforged_ui._k32

        class Kernel:
            def __getattr__(self, name):
                if name == "CreatePseudoConsole":
                    return Refusing()
                return getattr(real, name)

        class Refusing:
            argtypes = None
            restype = None

            def __call__(self, *args):
                return 0x80070057

        run = Standin(self.tool)
        run.script = "pass\n"
        with mock.patch.object(reforged_ui, "_k32", Kernel()), mock.patch.object(
            reforged_ui, "qWarning"
        ) as warning:
            run.start()
        self.assertIn("no pseudoconsole", warning.call_args[0][0])
        self.assertIn("CreatePseudoConsole failed", warning.call_args[0][0])
        # the hidden console: poll notices the end, with the command's own code
        self.assertTrue(wait_for(lambda: run.poll() and run.finished))
        self.assertEqual(run.exit_code, 0)
        run.close()

    def test_hidden_console_stop_and_command(self) -> None:
        run = Standin(self.tool)
        run.script = SLEEPER
        with mock.patch.object(reforged_ui, "_k32", None):
            run.start()
        run.stop()
        self.assertTrue(wait_for(lambda: run.poll() and run.finished))
        self.assertNotEqual(run.exit_code, 0)
        run.stop()
        silent = RealRun(self.tool).command(silent=True)
        self.assertIn("--silent", silent)
        self.assertNotIn("--silent", RealRun(self.tool).command())

    def test_stop_ignores_a_process_that_is_already_gone(self) -> None:
        run = RealRun(self.tool)
        process = mock.Mock(spec=reforged_ui.subprocess.Popen)
        process.kill.side_effect = OSError
        run._process = process
        run.stop()
        process.kill.assert_called_once()


class ReadingTest(unittest.TestCase):
    def feed(self, chunks: list[bytes]) -> str:
        queue = list(chunks)

        class Kernel:
            @staticmethod
            def ReadFile(handle, buffer, size, count_ref, overlapped):
                if not queue:
                    count_ref._obj.value = 0
                    return 0
                data = queue.pop(0)
                ctypes.memmove(buffer, data, len(data))
                count_ref._obj.value = len(data)
                return 1

        run = RealRun(Path("."))
        with mock.patch.object(reforged_ui, "_k32", Kernel()):
            run._read(None)
        return run.text

    def test_a_character_split_between_two_reads(self) -> None:
        data = "café ok\r\n".encode("utf-8")
        cut = data.index(b"\xc3") + 1
        self.assertEqual(self.feed([data[:cut], data[cut:]]), "café ok\n")

    def test_bytes_that_never_become_a_character(self) -> None:
        text = self.feed([b"ab" + b"\xff" * 12 + b"cd"])
        self.assertTrue(text.startswith("ab"))
        self.assertTrue(text.endswith("cd"))
        self.assertIn("�", text)

    def test_the_escape_codes_are_dropped(self) -> None:
        self.assertEqual(self.feed([b"\x1b[2J\x1b[1;1Hone\x1b]0;title\x07 two\r\n"]), "one two\n")


if __name__ == "__main__":
    unittest.main()
