"""Edge cases of Tester mode's event log (mo2_revamped_tester/events.py): a
folder that cannot be made, a full file, MO2's lines and other writers."""

from __future__ import annotations

import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path
from unittest import mock

from mo2_revamped_tester import events

T0 = datetime(2026, 11, 24, 12, 0, tzinfo=timezone.utc)


class Writing(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Tester ñ é "))
        self.log = events.EventLog(self.root / "Tester ü", lambda: True)

    def test_a_folder_that_cannot_be_made_loses_the_event_and_says_so(self):
        blocked = self.root / "file"
        blocked.write_text("not a folder", encoding="utf-8")
        log = events.EventLog(blocked / "Tester", lambda: True)
        # record() promises a bool: it must not raise for a disk problem
        self.assertFalse(log.record("mod.toggle", "ok"))
        self.assertEqual(log.read(), [])

    def test_unicode_folder_and_detail(self):
        self.assertTrue(self.log.record("mod.toggle", "ok", "Müller ñ 日本語 🙂", "SkyrimSE", 5,
                                        now=T0))
        read = self.log.read()
        self.assertEqual(read[0]["detail"], "Müller ñ 日本語 🙂")
        self.assertEqual(read[0]["ms"], 5)

    def test_a_full_file_moves_to_previous_and_a_busy_previous_does_not_stop_writing(self):
        with mock.patch.object(events, "MaxFileSize", 300):
            for number in range(8):
                self.log.record("f", "ok", f"event {number}", now=T0 + timedelta(seconds=number))
            self.assertTrue(self.log.previous_path.is_file())
            self.assertLess(self.log.path.stat().st_size, 600)
            with mock.patch("os.replace", side_effect=PermissionError):
                for number in range(8, 14):
                    self.assertTrue(self.log.record("f", "ok", f"event {number}",
                                                    now=T0 + timedelta(seconds=number)))
        self.assertEqual(self.log.read()[-1]["detail"], "event 13")

    def test_without_the_windows_call_the_line_is_still_appended(self):
        with mock.patch.object(sys, "platform", "linux"):
            self.assertTrue(events._append(self.root / "a" / "events.jsonl", b"x\n"))
            self.assertTrue(events._append(self.root / "a" / "events.jsonl", b"y\n"))
        self.assertEqual((self.root / "a" / "events.jsonl").read_bytes(), b"x\ny\n")

    @unittest.skipUnless(sys.platform == "win32", "Windows call")
    def test_when_the_windows_call_fails_the_plain_append_is_used(self):
        with mock.patch("ctypes.WinDLL", side_effect=OSError("no kernel32")):
            self.assertTrue(events._append(self.root / "b" / "events.jsonl", b"x\n"))
        self.assertEqual((self.root / "b" / "events.jsonl").read_bytes(), b"x\n")

    @unittest.skipUnless(sys.platform == "win32", "Windows call")
    def test_a_name_windows_refuses_is_a_failed_write_not_an_exception(self):
        self.assertFalse(events._append(self.root / "c" / "bad|name.jsonl", b"x\n"))

    def test_the_file_of_another_writer_is_read_with_its_own_lines(self):
        self.log.record("a", "ok", now=T0)
        with self.log.path.open("ab") as stream:
            stream.write(b'\xef\xbb\xbf{"feature":"bom","result":"ok","time":"2026-11-24T12:00:01.000Z"}\n')
            stream.write(b'{"feature":"cut","res')  # a crash mid-line, no newline
            stream.write(b"\xff\xfe junk\n")
            stream.write(b'{"feature":"after","result":"ok","time":"2026-11-24T12:00:02.000Z"}\n')
        names = [e["feature"] for e in self.log.read()]
        self.assertIn("a", names)
        self.assertIn("after", names)
        # a line cut by a crash is glued to the next write: only that line is lost
        self.assertNotIn("cut", names)

    def test_a_byte_order_mark_at_the_start_of_a_line_is_not_lost(self):
        # a writer that saves UTF-8 with a signature must not hide its first event
        line = '﻿{"feature":"bom","result":"ok","time":"2026-11-24T12:00:01.000Z"}'
        self.assertEqual([e["feature"] for e in events.parse_lines(line)], ["bom"])

    def test_caps_count_problems_and_ok_apart(self):
        for number in range(events.MaxOkPerFeature + 5):
            self.log.record("same", "ok")
        self.log.record("same", "failed")
        features = self.log.read()
        self.assertEqual(len(features), events.MaxOkPerFeature + 1)

    def test_a_sick_activity_check_means_off(self):
        def broken():
            raise RuntimeError("application gone")

        log = events.EventLog(self.root / "x", broken)
        self.assertFalse(log.active())
        self.assertFalse(log.record("a", "ok"))

    def test_the_time_of_a_naive_datetime_is_converted_not_rejected(self):
        event = events.make_event("a", "ok", now=datetime(2026, 11, 24, 12, 0))
        self.assertTrue(event["time"].endswith("Z"))

    def test_zero_ms_is_kept_and_negative_is_left_out(self):
        self.assertEqual(events.make_event("a", "ok", ms=0)["ms"], 0)
        self.assertNotIn("ms", events.make_event("a", "ok", ms=-1))


if __name__ == "__main__":
    unittest.main()
