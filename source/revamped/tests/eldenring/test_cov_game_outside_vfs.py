"""A launcher started outside the VFS (swap.py): a console program gets a
window of its own, any other one starts detached, and the folder it starts in
comes from what MO2 gave or from the program."""

from __future__ import annotations

import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.eldenring import swap

from fake_organizer import FakeOrganizer, appdata_folder, game_for

PYTHON = Path(sys.executable)
PYTHONW = PYTHON.with_name("pythonw.exe")


class Folder:
    def __init__(self, path: str):
        self.path = path

    def absolutePath(self) -> str:
        return self.path


class OutsideVfs(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.game = game_for(FakeOrganizer())
        self.tmp = Path(tempfile.mkdtemp(prefix="er-outside-"))
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)

    def test_which_programs_ask_for_a_console(self):
        check = self.game._is_console_program
        self.assertTrue(check(str(PYTHON)))
        self.assertTrue(PYTHONW.is_file() and not check(str(PYTHONW)))
        self.assertFalse(check(str(self.tmp / "missing.exe")))
        for name, data in (("text.exe", b"hello"), ("short.exe", b"MZ"), ("empty.exe", b"")):
            (self.tmp / name).write_bytes(data)
            self.assertFalse(check(str(self.tmp / name)), name)
        # a header whose PE offset points past what was read
        bad = bytearray(PYTHON.read_bytes()[:4096])
        bad[0x3C:0x40] = (60000).to_bytes(4, "little")
        (self.tmp / "bad.exe").write_bytes(bytes(bad))
        self.assertFalse(check(str(self.tmp / "bad.exe")))

    def test_a_console_program_gets_its_own_console_window(self):
        process = mock.Mock(pid=77)
        with mock.patch.object(swap.subprocess, "Popen", return_value=process) as popen:
            started = self.game._start_outside_vfs(str(PYTHON), Folder(str(self.tmp)), "--a 'b c'")
        self.assertTrue(started)
        arguments, options = popen.call_args
        self.assertEqual(arguments[0][0], str(PYTHON))
        self.assertEqual(options["cwd"], str(self.tmp))
        self.assertEqual(options["creationflags"], swap.subprocess.CREATE_NEW_CONSOLE)
        self.assertEqual(options["startupinfo"].wShowWindow, 1)

    def test_a_console_program_that_cannot_start(self):
        with mock.patch.object(swap.subprocess, "Popen", side_effect=OSError("denied")), \
                mock.patch.object(swap, "qCritical") as critical:
            started = self.game._start_outside_vfs(str(PYTHON), None, "")
        self.assertFalse(started)
        self.assertIn("could not start", critical.call_args_list[0][0][0])
        self.assertEqual(len(critical.call_args_list), 2)

    def test_other_programs_start_detached_in_the_folder_of_the_program(self):
        with mock.patch.object(swap.QProcess, "startDetached", return_value=(True, 5)) as start:
            self.assertTrue(self.game._start_outside_vfs(str(PYTHONW), "", ""))
        self.assertEqual(start.call_args[0][2], str(PYTHONW.parent))
        with mock.patch.object(swap.QProcess, "startDetached", return_value=(True, 5)) as start:
            self.game._start_outside_vfs(str(PYTHONW), str(self.tmp), "")
        self.assertEqual(start.call_args[0][2], str(self.tmp))
        with mock.patch.object(swap.QProcess, "startDetached", return_value=(False, 0)):
            self.assertFalse(self.game._start_outside_vfs(str(PYTHONW), None, ""))

    def test_a_folder_object_that_fails_is_replaced_by_the_program_folder(self):
        class Broken:
            def absolutePath(self):
                raise RuntimeError("wrapped C++ object deleted")

        with mock.patch.object(swap.QProcess, "startDetached", return_value=(True, 1)) as start:
            self.game._start_outside_vfs(str(PYTHONW), Broken(), "")
        self.assertEqual(start.call_args[0][2], str(PYTHONW.parent))


if __name__ == "__main__":
    unittest.main()
