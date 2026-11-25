"""Tester mode's remaining branches: files that cannot be written, a log that
is full, a recorder callback that fails, a checklist with warnings, and a
window page with nested layouts."""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QHBoxLayout, QLabel, QVBoxLayout, QWidget

from mo2_revamped_tester import checklist, dialog, events

from test_tester_recorder import RecorderCase


class EventGaps(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Tester ñ "))
        self.log = events.EventLog(self.root / "Tester", lambda: True)

    def test_plain_append_to_a_name_windows_refuses(self):
        with mock.patch.object(sys, "platform", "linux"):
            self.assertFalse(events._append(self.root / "bad|name.jsonl", b"x\n"))

    def test_a_full_log_takes_no_more_events(self):
        with mock.patch.object(events, "MaxTotal", 2):
            self.assertTrue(self.log.record("f", "ok"))
            self.assertTrue(self.log.record("g", "ok"))
            self.assertFalse(self.log.admit("h", "ok"))
            self.assertFalse(self.log.record("h", "ok"))

    def test_clear_with_a_file_that_cannot_be_removed_and_no_previous_file(self):
        self.log.record("f", "ok")
        with mock.patch.object(Path, "unlink", side_effect=OSError("busy")):
            self.log.clear()
        self.assertTrue(self.log.path.exists())
        self.log.clear()
        self.assertFalse(self.log.path.exists())
        # a log with no folder has no previous file either
        events.EventLog(None, lambda: True).clear()


class RecorderGaps(RecorderCase):
    def test_a_failing_state_never_stops_a_program(self):
        self.log.active = mock.Mock(side_effect=RuntimeError("broken"))
        self.assertTrue(self.rec._about_to_run("C:/x.exe"))

    def test_a_finished_run_of_an_inactive_session_records_nothing(self):
        self.active = False
        self.rec._finished_run("C:/x.exe", 0)
        self.assertEqual(self.events(), [])

    def test_a_dump_that_cannot_be_read_is_skipped(self):
        folder = self.root / "data"
        (folder / "crashDumps").mkdir(parents=True)
        (folder / "crashDumps" / "a.dmp").write_bytes(b"x")
        real = Path.stat

        def stat(path, *args, **kwargs):
            if path.suffix == ".dmp":
                raise OSError("gone")
            return real(path, *args, **kwargs)

        with mock.patch.object(self.rec, "_data_dirs", return_value=[folder]), \
                mock.patch.object(Path, "stat", stat):
            self.assertEqual(self.rec._new_crash_dumps(0), [])


class ChecklistGaps(unittest.TestCase):
    def test_warnings_are_counted(self):
        item = mock.Mock(features=("f",))
        result = checklist._tally(item, [{"feature": "f", "result": "warning", "detail": "d"},
                                         {"feature": "f", "result": "ok"}])
        self.assertEqual((result.ok, result.warning, result.failed), (1, 1, 0))
        self.assertEqual(result.last_problem, "d")


class DialogGaps(unittest.TestCase):
    def test_clear_goes_into_nested_layouts(self):
        parent = QWidget()
        outer = QVBoxLayout(parent)
        inner = QHBoxLayout()
        label = QLabel("x", parent)
        inner.addWidget(label)
        outer.addLayout(inner)
        dialog.TesterDialog._clear(outer)
        self.assertEqual(outer.count(), 0)
        self.assertEqual(inner.count(), 0)
