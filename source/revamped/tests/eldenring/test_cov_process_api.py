"""The process-list calls (kernel32) of the game plugin and the save tool when
Windows answers badly: no snapshot, a walk cut short, a process that can't be
opened, a name too long."""

from __future__ import annotations

import ctypes
import unittest
from unittest import mock

from basic_games.games.eldenring import common
from eldenring_mo2_tools import save_isolation

MODULES = (common, save_isolation)


def kernel(snapshot=5, first=True, following=False, opened=5, queried=True, image=""):
    api = mock.MagicMock()
    api.CreateToolhelp32Snapshot.return_value = snapshot
    api.Process32FirstW.return_value = first
    api.Process32NextW.return_value = following
    api.OpenProcess.return_value = opened

    def query(handle, flags, buffer, size):
        if image:
            buffer.value = image
        return queried

    api.QueryFullProcessImageNameW.side_effect = query
    return api


def patched(api, last_error=18):
    return mock.patch("ctypes.WinDLL", return_value=api), mock.patch("ctypes.get_last_error", return_value=last_error)


class ProcessApi(unittest.TestCase):
    def run_both(self, api, last_error=18):
        results = []
        for module in MODULES:
            dll, error = patched(api, last_error)
            with dll, error:
                results.append((module._running_process_names(), module._running_processes()))
        return results

    def test_no_snapshot(self):
        for snapshot in (0, ctypes.c_void_p(-1).value):
            for names, processes in self.run_both(kernel(snapshot=snapshot)):
                self.assertIsNone(names)
                self.assertIsNone(processes)

    def test_walk_cut_short(self):
        for names, processes in self.run_both(kernel(), last_error=5):
            self.assertIsNone(names)
            self.assertIsNone(processes)

    def test_a_walk_that_ends_well(self):
        for names, processes in self.run_both(kernel(), last_error=18):
            self.assertEqual(names, {""})
            self.assertEqual(processes, [(0, "")])
        for names, processes in self.run_both(kernel(first=False), last_error=18):
            self.assertIsNone(names)
            self.assertIsNone(processes)

    def test_windows_not_there(self):
        for module in MODULES:
            with mock.patch("ctypes.WinDLL", side_effect=OSError("no kernel32")):
                self.assertIsNone(module._running_process_names())
                self.assertIsNone(module._running_processes())
                self.assertIsNone(module._process_image_path(4))

    def test_image_path(self):
        for module in MODULES:
            for api, expected in (
                (kernel(opened=0), None),
                (kernel(queried=False), None),
                (kernel(image=""), None),
                (kernel(image="C:/Games/eldenring.exe"), "C:/Games/eldenring.exe"),
            ):
                with mock.patch("ctypes.WinDLL", return_value=api):
                    self.assertEqual(module._process_image_path(4), expected)
