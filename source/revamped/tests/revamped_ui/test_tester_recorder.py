"""Tester mode's recorder (mo2_revamped_tester/recorder.py): the callbacks
MO2 makes, the crash dumps and bridge lines it finds after a run, and that a
failure in any of them never reaches MO2."""

from __future__ import annotations

import os
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QCoreApplication

from mo2_revamped_tester import recorder
from mo2_revamped_tester.events import EventLog


class Signal:
    """What organizer.onX(callback) keeps."""

    def __init__(self):
        self.callbacks = []

    def __call__(self, callback):
        self.callbacks.append(callback)
        return True


class ModList:
    def __init__(self):
        self.onModStateChanged = Signal()
        self.onModMoved = Signal()


class PluginList:
    def __init__(self):
        self.onPluginStateChanged = Signal()
        self.onPluginMoved = Signal()


class Game:
    def __init__(self, short="SkyrimSE"):
        self.short = short

    def gameShortName(self):
        return self.short


class Features:
    def __init__(self, have=()):
        self.have = have

    def gameFeature(self, kind):
        return object() if kind in self.have else None


class Organizer:
    def __init__(self, game="SkyrimSE", base=None):
        self.mods = ModList()
        self.plugins = PluginList()
        self.onAboutToRun = Signal()
        self.onFinishedRun = Signal()
        self.onProfileChanged = Signal()
        self.game = Game(game) if game else None
        self.base = base
        self.have = (mobase.GamePlugins,)

    def modList(self):
        return self.mods

    def pluginList(self):
        return self.plugins

    def managedGame(self):
        return self.game

    def basePath(self):
        if self.base is None:
            raise RuntimeError("no instance")
        return str(self.base)

    def gameFeatures(self):
        return Features(self.have)


def set_session(on: bool, folder: Path | None = None, data: Path | None = None) -> None:
    app = QCoreApplication.instance()
    app.setProperty("revampedTesterMode", on or None)
    app.setProperty("revampedTesterDir", str(folder) if folder else None)
    app.setProperty("dataPath", str(data) if data else None)


class RecorderCase(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Tester ñ "))
        self.active = True
        self.log = EventLog(self.root / "Tester", lambda: self.active)
        self.org = Organizer(base=self.root / "base ü")
        self.rec = recorder.SessionRecorder(self.org, self.log)
        self.addCleanup(set_session, False)

    def events(self):
        return self.log.read()

    def features(self):
        return [e["feature"] for e in self.events()]


class Session(RecorderCase):
    def test_session_flags_come_from_the_application(self):
        set_session(False)
        self.assertFalse(recorder.session_active())
        self.assertIsNone(recorder.tester_directory())
        set_session(True, self.root)
        self.assertTrue(recorder.session_active())
        self.assertEqual(recorder.tester_directory(), self.root)

    def test_no_application_means_no_session(self):
        with mock.patch.object(QCoreApplication, "instance", return_value=None):
            self.assertFalse(recorder.session_active())
            self.assertIsNone(recorder.tester_directory())


class Hooks(RecorderCase):
    def test_hooks_every_signal_once(self):
        self.rec.hook()
        self.rec.hook()
        for signal in (self.org.mods.onModStateChanged, self.org.mods.onModMoved,
                       self.org.plugins.onPluginStateChanged, self.org.plugins.onPluginMoved,
                       self.org.onAboutToRun, self.org.onFinishedRun, self.org.onProfileChanged):
            self.assertEqual(len(signal.callbacks), 1)

    def test_an_older_mobase_without_one_signal_still_hooks_the_rest(self):
        class Old(Organizer):
            def modList(self):
                raise AttributeError("no mod list signals")

        org = Old()
        recorder.SessionRecorder(org, self.log).hook()
        self.assertEqual(len(org.onAboutToRun.callbacks), 1)
        self.assertEqual(len(org.onFinishedRun.callbacks), 1)

    def test_a_profile_change_asks_for_the_capabilities_again(self):
        self.rec.hook()
        self.rec.note_capabilities()
        self.org.game = Game("Fallout4")
        self.org.onProfileChanged.callbacks[0](None, None)
        caps = [e for e in self.events() if e["feature"] == "instance.capabilities"]
        self.assertEqual(len(caps), 2)
        self.assertEqual(caps[1]["game"], "Fallout4")


class Capabilities(RecorderCase):
    def test_once_per_game_and_set_unless_it_changes(self):
        self.rec.note_capabilities()
        self.rec.note_capabilities()
        self.assertEqual(self.features(), ["instance.capabilities"])
        self.assertEqual(self.events()[0]["detail"], "plugins")
        self.org.have = (mobase.GamePlugins, mobase.ScriptExtender)
        self.rec.note_capabilities()
        self.assertEqual(self.events()[-1]["detail"], "plugins,extender")
        # the same game under another capitalization is the same game
        self.org.game = Game("skyrimse")
        self.rec.note_capabilities()
        self.assertEqual(len(self.events()), 2)

    def test_nothing_while_off(self):
        self.active = False
        self.rec.note_capabilities()
        self.assertEqual(self.events(), [])

    def test_a_broken_organizer_is_left_alone(self):
        self.org.gameFeatures = mock.Mock(side_effect=RuntimeError("gone"))
        self.rec.note_capabilities()
        self.assertEqual(self.events(), [])

    def test_no_managed_game(self):
        self.org.game = None
        self.assertEqual(self.rec.game(), "")
        self.org.managedGame = mock.Mock(side_effect=RuntimeError)
        self.assertEqual(self.rec.game(), "")


class Lists(RecorderCase):
    def test_mod_and_plugin_counts(self):
        self.rec._mods_changed({"a": mobase.ModState.ACTIVE, "b": mobase.ModState.EXISTS,
                                "c": mobase.ModState.ACTIVE | mobase.ModState.ESSENTIAL})
        self.rec._plugins_changed({"a.esp": mobase.PluginState.ACTIVE,
                                   "b.esp": mobase.PluginState.INACTIVE})
        self.rec._mod_moved("x", 3, 1)
        self.rec._plugin_moved("a.esp", 0, 4)
        details = {e["feature"]: e["detail"] for e in self.events()}
        self.assertEqual(details["mod.toggle"], "2 enabled, 1 disabled")
        self.assertEqual(details["plugins.toggle"], "1 enabled, 1 disabled")
        self.assertEqual(details["mod.move"], "priority 3 -> 1")
        self.assertEqual(details["plugins.move"], "position 0 -> 4")

    def test_nothing_while_off_or_with_bad_input(self):
        self.rec._mods_changed(None)
        self.rec._plugins_changed(5)
        self.assertEqual(self.events(), [])
        self.active = False
        self.rec._mods_changed({"a": mobase.ModState.ACTIVE})
        self.rec._plugins_changed({})
        self.rec._mod_moved("a", 0, 1)
        self.rec._plugin_moved("a", 0, 1)
        self.assertEqual(self.events(), [])

    def test_a_log_that_cannot_write_never_raises(self):
        self.rec.log = mock.Mock()
        self.rec.log.record.side_effect = OSError("disk full")
        self.rec.record("a", "ok")
        self.rec._mod_moved("a", 0, 1)


class Runs(RecorderCase):
    def test_about_to_run_always_lets_the_program_start(self):
        self.assertTrue(self.rec._about_to_run("C:/g/game.exe"))
        self.log._is_active = mock.Mock(side_effect=RuntimeError)
        self.assertTrue(self.rec._about_to_run("C:/g/game.exe"))
        self.active = False
        self.assertTrue(self.rec._about_to_run(None))

    def test_a_run_nobody_saw_start_notes_nothing(self):
        self.rec._finished_run("C:/g/never.exe", 0)
        self.assertEqual(self.events(), [])

    def test_a_crash_dump_written_during_the_run(self):
        data = self.root / "data"
        dumps = data / "crashDumps"
        dumps.mkdir(parents=True)
        old = dumps / "old.dmp"
        old.write_bytes(b"x")
        stale = time.time() - 3600
        os.utime(old, (stale, stale))
        set_session(True, self.root / "Tester", data)
        self.rec._about_to_run("C:/Jeux é/Game.EXE")
        for number in range(7):
            (dumps / f"new{number}.dmp").write_bytes(b"x")
        # the same program under another capitalization finishes
        self.rec._finished_run("c:/jeux é/game.exe", 3)
        crashes = [e for e in self.events() if e["feature"] == "game.crash"]
        self.assertEqual(len(crashes), 5)
        self.assertTrue(all(e["result"] == "failed" for e in crashes))
        self.assertNotIn("old.dmp", " ".join(e["detail"] for e in crashes))
        self.assertIn("game.exe: a crash dump was written", crashes[0]["detail"])
        # finishing again notes nothing: the run was taken out
        self.rec._finished_run("c:/jeux é/game.exe", 3)
        self.assertEqual(len([e for e in self.events() if e["feature"] == "game.crash"]), 5)

    def test_dump_folders_that_do_not_exist_or_cannot_be_read(self):
        self.assertEqual(self.rec._new_crash_dumps(0), [])
        self.org.base = None  # basePath raises
        set_session(True, self.root, self.root / "nowhere")
        self.assertEqual(self.rec._data_dirs(), [self.root / "nowhere"])
        self.assertEqual(self.rec._new_crash_dumps(0), [])
        # a dump that goes away between the listing and its stat
        folder = self.root / "base ü" / "crashDumps"
        folder.mkdir(parents=True)
        (folder / "a.dmp").write_bytes(b"x")
        self.org.base = self.root / "base ü"
        with mock.patch.object(Path, "stat", side_effect=OSError):
            self.assertEqual(self.rec._new_crash_dumps(0), [])
        self.assertEqual(len(self.rec._new_crash_dumps(0)), 1)

    def test_the_base_folder_is_not_listed_twice(self):
        set_session(True, self.root, self.org.base)
        self.assertEqual(self.rec._data_dirs(), [self.org.base])

    def test_bridge_lines_for_elden_ring_and_nightreign(self):
        temp = Path(tempfile.mkdtemp(prefix="bridge é "))
        text = ("start\nCrash handled: access violation at 0x1\nguard on: crash filter\n"
                "other\nCRASH two\nCrash three\ncrash four\n")
        for game, name in (("EldenRing", "EldenRingMO2Bridge.log"),
                           ("Nightreign", "NightreignMO2Bridge.log")):
            (temp / name).write_text(text, encoding="utf-8")
            self.org.game = Game(game)
            with mock.patch.object(tempfile, "gettempdir", return_value=str(temp)):
                lines = self.rec._bridge_crash_lines(time.time() - 10)
            # the last three; "guard on" is not a crash
            self.assertEqual(lines, ["CRASH two", "Crash three", "crash four"])

    def test_bridge_log_of_an_earlier_run_or_missing_or_another_game(self):
        temp = Path(tempfile.mkdtemp(prefix="bridge "))
        log = temp / "EldenRingMO2Bridge.log"
        log.write_text("crash\n", encoding="utf-8")
        self.org.game = Game("EldenRing")
        with mock.patch.object(tempfile, "gettempdir", return_value=str(temp)):
            old = time.time() - 7200
            os.utime(log, (old, old))
            self.assertEqual(self.rec._bridge_crash_lines(time.time()), [])
            log.unlink()
            self.assertEqual(self.rec._bridge_crash_lines(0), [])
            self.org.game = Game("SkyrimSE")
            log.write_text("crash\n", encoding="utf-8")
            self.assertEqual(self.rec._bridge_crash_lines(0), [])

    def test_a_big_bridge_log_is_read_from_its_end_and_bad_bytes_are_replaced(self):
        temp = Path(tempfile.mkdtemp(prefix="bridge "))
        log = temp / "EldenRingMO2Bridge.log"
        log.write_bytes(b"crash early\n" + b"x\n" * 200000 + b"crash \xff\xfe late\n")
        self.org.game = Game("EldenRing")
        with mock.patch.object(tempfile, "gettempdir", return_value=str(temp)):
            lines = self.rec._bridge_crash_lines(0)
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].endswith("late"))

    def test_handled_crashes_are_warnings(self):
        temp = Path(tempfile.mkdtemp(prefix="bridge "))
        (temp / "EldenRingMO2Bridge.log").write_text("crash handled\n", encoding="utf-8")
        self.org.game = Game("EldenRing")
        set_session(True, self.root / "Tester", self.root / "nodata")
        with mock.patch.object(tempfile, "gettempdir", return_value=str(temp)):
            self.rec._about_to_run("er.exe")
            self.rec._finished_run("er.exe", 0)
        event = self.events()[-1]
        self.assertEqual((event["feature"], event["result"]), ("game.crash_handled", "warning"))
        self.assertEqual(event["detail"], "er.exe: crash handled")

    def test_finished_run_with_a_failing_lookup_never_raises(self):
        self.rec._about_to_run("a.exe")
        with mock.patch.object(self.rec, "_new_crash_dumps", side_effect=RuntimeError):
            self.rec._finished_run("a.exe", 1)


if __name__ == "__main__":
    unittest.main()
