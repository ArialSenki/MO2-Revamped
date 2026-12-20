"""The bug report's facts and files: game, instance, mods, plugins, crash dumps,
logs, the ZIP and the failure path (not shipped; nothing is shown, the dialogs
are replaced).

    py -3.12 -I source/revamped/tests/stability/test_report_facts.py

MO2_RUNTIME points to an MO2 Revamped folder (default D:\\mo2build\\complete-dev)
whose plugin_python has mobase.
"""

from __future__ import annotations

import os
import shutil
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
for folder in (RUNTIME, RUNTIME / "dlls", RUNTIME / "plugins/plugin_python/dlls"):
    if folder.is_dir():
        os.add_dll_directory(str(folder))
sys.path.insert(0, str(RUNTIME / "plugins/plugin_python/libs"))
sys.path.insert(0, str(REPO / "source/revamped/plugins"))

import mobase  # noqa: E402
from PyQt6.QtCore import QCoreApplication  # noqa: E402

import mo2_revamped_info as info  # noqa: E402

APP = QCoreApplication.instance() or QCoreApplication([])


class FakeQApplication:
    """What the tool asks of QApplication, for a folder of the test's own."""

    app_dir = "."
    calls: list[str] = []

    @staticmethod
    def applicationDirPath() -> str:
        return FakeQApplication.app_dir

    @staticmethod
    def instance():
        return APP

    @staticmethod
    def setOverrideCursor(cursor) -> None:
        FakeQApplication.calls.append("set")

    @staticmethod
    def restoreOverrideCursor() -> None:
        FakeQApplication.calls.append("restore")


class Directory:
    def __init__(self, path: str):
        self.path = path

    def absolutePath(self) -> str:
        return self.path


class Game:
    def __init__(self, short="skyrimse", variants=("Steam",), broken=()):
        self.short, self.variants, self.broken = short, variants, broken

    def _ask(self, name, value):
        if name in self.broken:
            raise RuntimeError(name)
        return value

    def gameName(self):
        return self._ask("gameName", "Skyrim Special Edition")

    def gameShortName(self):
        return self._ask("gameShortName", self.short)

    def gameVersion(self):
        return self._ask("gameVersion", "")

    def gameVariants(self):
        return self._ask("gameVariants", list(self.variants))

    def gameDirectory(self):
        return Directory("C:/Games/Skyrim")

    def dataDirectory(self):
        return Directory("C:/Games/Skyrim/Data")


class Profile:
    def name(self):
        return "Default"

    def localSavesEnabled(self):
        return True

    def localSettingsEnabled(self):
        raise RuntimeError("no")


class ModEntry:
    def __init__(self, kind):
        self.kind = kind

    def isOverwrite(self):
        return self.kind == "overwrite"

    def isForeign(self):
        return self.kind == "game"

    def isSeparator(self):
        return self.kind == "separator"


class ModList:
    def __init__(self, mods: dict[str, str], active: set[str]):
        self.mods, self.active = mods, active

    def allModsByProfilePriority(self):
        return list(self.mods)

    def getMod(self, name):
        if name == "broken_separator" or name == "broken":
            raise RuntimeError(name)
        return ModEntry(self.mods[name])

    def state(self, name):
        return mobase.ModState.ACTIVE if name in self.active else mobase.ModState.EXISTS


class PluginList:
    def pluginNames(self):
        return ["a.esp", "b.esp"]

    def state(self, name):
        return mobase.PluginState.ACTIVE if name == "a.esp" else mobase.PluginState.INACTIVE


class Version:
    def displayString(self, parts):
        return "2.5.2"


class Organizer:
    def __init__(self, base: Path, game=None, profile=True, mods=None):
        self.base = base
        self.game = game
        self.has_profile = profile
        self.mods = mods

    def managedGame(self):
        return self.game

    def profile(self):
        if not self.has_profile:
            raise RuntimeError("no profile")
        return Profile()

    def modList(self):
        if self.mods is None:
            raise RuntimeError("no mod list")
        return self.mods

    def pluginList(self):
        return PluginList()

    def basePath(self):
        return str(self.base)

    def modsPath(self):
        return str(self.base / "mods")

    def downloadsPath(self):
        return str(self.base / "downloads")

    def overwritePath(self):
        raise RuntimeError("no overwrite")

    def appVersion(self):
        return Version()


class Base(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="info-facts-"))
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.app_dir = self.tmp / "app"
        self.app_dir.mkdir()
        FakeQApplication.app_dir = str(self.app_dir)
        FakeQApplication.calls = []
        patcher = mock.patch.object(info, "QApplication", FakeQApplication)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.addCleanup(APP.setProperty, "dataPath", None)
        self.tool = info.Mo2RevampedInfo()
        self.base = self.tmp / "instance"
        self.base.mkdir()
        self.tool._organizer = Organizer(self.base, Game())


class GameFactsTest(Base):
    def test_game_facts(self) -> None:
        facts = self.tool._game_facts()
        self.assertEqual(facts[0], "Game: Skyrim Special Edition (skyrimse)")
        self.assertEqual(facts[1], "Game version: -")
        self.assertIn("Game directory: C:/Games/Skyrim", facts)
        self.assertNotIn("Game variants", "".join(facts))

    def test_variants_and_failing_questions(self) -> None:
        self.tool._organizer.game = Game(variants=("Steam", "GOG"), broken=("gameName",))
        facts = self.tool._game_facts()
        self.assertEqual(facts[0], "Game: unavailable (skyrimse)")
        self.assertIn("Game variants: Steam, GOG", facts)
        self.tool._organizer.game = Game(broken=("gameVariants",))
        self.assertNotIn("variants", "".join(self.tool._game_facts()))

    def test_no_game(self) -> None:
        self.tool._organizer.game = None
        self.assertEqual(self.tool._game_facts(), ["Game: not detected"])
        self.tool._organizer.managedGame = mock.Mock(side_effect=RuntimeError)
        self.assertEqual(self.tool._game_facts(), ["Game: not detected"])
        self.assertEqual(self.tool._managed_game_key(), "")
        self.assertIn("Not detected", self.tool._context_text())

    def test_context_and_elden_ring_tools(self) -> None:
        self.assertIn("Skyrim Special Edition", self.tool._context_text())
        self.assertFalse(self.tool._has_elden_ring_tools())
        for key, expected in (("eldenring", True), ("NightReign", True)):
            self.tool._organizer.game = Game(short=key)
            self.assertEqual(self.tool._has_elden_ring_tools(), expected)
        self.assertIn("Nightreign", self.tool._game_tr("Elden Ring tools") + "Nightreign")
        self.tool._organizer.has_profile = False
        self.assertIn("Not selected", self.tool._context_text())

    def test_safe_text(self) -> None:
        class Bad:
            def __str__(self):
                raise ValueError

        self.assertEqual(info.Mo2RevampedInfo._safe_text(Bad()), "unavailable")
        self.assertEqual(info.Mo2RevampedInfo._safe_text(3), "3")


class InstanceFactsTest(Base):
    def test_instance_types(self) -> None:
        facts = self.tool._instance_facts()
        self.assertEqual(facts[0], "Instance type: Global")
        self.assertEqual(facts[1], "Instance name: instance")
        self.assertIn("Overwrite directory: Not available", facts)
        (self.app_dir / "portable.txt").write_text("")
        self.assertEqual(self.tool._instance_facts()[0], "Instance type: Portable")
        (self.app_dir / "eldenring-only.portable").write_text("")
        self.assertIn("Elden Ring only", self.tool._instance_facts()[0])

    def test_no_base_path(self) -> None:
        self.tool._organizer.basePath = mock.Mock(side_effect=RuntimeError)
        facts = self.tool._instance_facts()
        self.assertEqual(facts[1], "Instance name: Not available")


class ModFactsTest(Base):
    def test_counts_roots_and_rootcopy_state(self) -> None:
        mods = {
            "A": "mod", "B": "mod", "Sep_separator": "separator", "DLC": "game",
            "overwrite": "overwrite", "broken_separator": "mod", "broken": "mod",
        }
        self.tool._organizer.mods = ModList(mods, {"A", "broken"})
        (self.base / "mods/A/Root").mkdir(parents=True)
        state = self.base / "rootcopy-backup/skyrimse"
        state.mkdir(parents=True)
        (state / "manifest.json").write_text("{}")
        facts = self.tool._mod_facts()
        self.assertIn("Active profile: Default", facts)
        self.assertIn("Profile local saves: yes", facts)
        self.assertFalse(any("local game settings" in line for line in facts))
        # broken_separator is told apart by its name when the mod can't be read
        self.assertIn("Mods: 2 enabled of 3 (2 separators, 1 game files listed as mods)", facts)
        self.assertIn("Enabled mods with a Root folder: 1", facts)
        self.assertIn("Game plugins: 1 active of 2", facts)
        self.assertIn("Root copies waiting to be restored: yes", facts)
        self.assertEqual(facts[-1], "Virtual file system: USVFS 0.5.7.2")

    def test_nothing_available(self) -> None:
        self.tool._organizer.has_profile = False
        self.tool._organizer.game = None
        facts = self.tool._mod_facts()
        self.assertIn("Active profile: not selected", facts)
        self.assertIn("Mods: unavailable (no mod list)", facts)
        self.assertFalse(any(line.startswith("Root copies") for line in facts))


class PluginFactsTest(Base):
    def make_plugins(self) -> Path:
        plugins = self.app_dir / "plugins"
        plugins.mkdir()
        (plugins / "one.py").write_text("x = mobase.VersionInfo(1, 2, 3)\n")
        (plugins / "two.py").write_text('class A:\n    Version = "0.9-x"\n')
        (plugins / "none.py").write_text("pass\n")
        (plugins / "old.py.bak").write_text("")
        (plugins / "a.bak-1").write_text("")
        (plugins / "__pycache__").mkdir()
        (plugins / "data").mkdir()
        (plugins / "pkg").mkdir()
        (plugins / "pkg/__init__.py").write_text("pass\n")
        (plugins / "pkg/b.py").write_text("v = VersionInfo(0, 5, 0, 7)\n")
        (plugins / "native.dll").write_bytes(b"")
        (plugins / "readme.txt").write_text("")
        return plugins

    def test_versions_of_every_kind_of_plugin(self) -> None:
        self.make_plugins()
        with mock.patch.object(info.Mo2RevampedInfo, "_file_version", return_value=""):
            lines = self.tool._plugin_facts()
        text = "\n".join(lines)
        self.assertEqual(lines[0], "Plugins (5):")
        self.assertIn("one.py: 1.2.3", text)
        self.assertIn("two.py: 0.9-x", text)
        self.assertIn("none.py: no version", text)
        self.assertIn("pkg: 0.5.0.7", text)
        self.assertIn("native.dll: built ", text)
        self.assertNotIn("readme", text)
        self.assertNotIn("bak", text)

    def test_dll_with_a_version_resource_or_removed_meanwhile(self) -> None:
        self.make_plugins()
        with mock.patch.object(info.Mo2RevampedInfo, "_file_version", return_value="1.0.0.0"):
            self.assertIn("native.dll: 1.0.0.0", "\n".join(self.tool._plugin_facts()))
        with mock.patch.object(info.Mo2RevampedInfo, "_file_version", return_value=""), \
                mock.patch.object(info, "datetime") as clock:
            clock.fromtimestamp.side_effect = OSError
            lines = self.tool._plugin_facts()
        self.assertIn("  native.dll: no version", lines)

    def test_missing_folder(self) -> None:
        self.assertEqual(
            self.tool._plugin_facts(), ["Plugins: the plugins folder could not be read"]
        )

    def test_file_version_of_a_real_dll_and_a_missing_one(self) -> None:
        self.assertEqual(info.Mo2RevampedInfo._file_version(self.tmp / "none.dll"), "")
        version = info.Mo2RevampedInfo._file_version(Path(sys.executable))
        self.assertTrue(version.startswith("3.12."), version)
        (self.tmp / "text.dll").write_text("not a dll")
        self.assertEqual(info.Mo2RevampedInfo._file_version(self.tmp / "text.dll"), "")


class WindowsFactsTest(Base):
    def test_this_machine(self) -> None:
        lines = info.Mo2RevampedInfo._windows_facts()
        self.assertTrue(lines[0].startswith("Windows: "))
        self.assertTrue(any(line.startswith("Architecture: ") for line in lines))
        self.assertTrue(any(line.startswith("Memory: ") for line in lines))
        self.assertTrue(any(line.startswith("GPU: ") for line in lines))

    def test_without_the_registry(self) -> None:
        import winreg

        with mock.patch.object(winreg, "OpenKey", side_effect=OSError):
            lines = info.Mo2RevampedInfo._windows_facts()
        self.assertTrue(lines[0].startswith("Windows: "))
        self.assertIn("GPU: unavailable", lines)


class CrashAndLogTest(Base):
    def test_dumps_sorted_and_unreadable_ones_skipped(self) -> None:
        dumps = self.base / "crashDumps"
        dumps.mkdir()
        for index, name in enumerate(("old.dmp", "new.dmp")):
            path = dumps / name
            path.write_bytes(bytes(4096))
            os.utime(path, (1_700_000_000 + index * 100,) * 2)
        facts = self.tool._crash_dump_facts()
        self.assertEqual(facts[0], "Crash dumps: 2")
        self.assertIn("new.dmp", facts[1])
        self.assertIn("4 KiB", facts[1])
        real_stat = Path.stat

        def fail_old(path, *args, **kwargs):
            if path.name == "old.dmp":
                raise OSError
            return real_stat(path, *args, **kwargs)

        with mock.patch.object(Path, "stat", fail_old):
            self.assertEqual(self.tool._crash_dump_facts()[0], "Crash dumps: 1")

    def test_dump_folder_that_fails(self) -> None:
        with mock.patch.object(Path, "glob", side_effect=OSError):
            self.assertEqual(self.tool._crash_dump_facts(), ["Last crash dump: unavailable"])

    def test_data_dirs_without_a_property_or_organizer(self) -> None:
        self.tool._organizer.basePath = mock.Mock(side_effect=RuntimeError)
        self.assertEqual(self.tool._instance_data_dirs(), [])
        APP.setProperty("dataPath", str(self.base))
        self.tool._organizer = Organizer(self.base)
        self.assertEqual(self.tool._instance_data_dirs(), [self.base])

    def test_log_dir_falls_back_to_the_application(self) -> None:
        self.assertEqual(self.tool._diagnostic_log_dir(), self.app_dir / "logs")

    def test_log_files_of_a_plain_game(self) -> None:
        logs = self.base / "logs"
        logs.mkdir()
        (logs / "mo_interface.log").write_text("x")
        (logs / "memory_diagnostics.log").write_text("x")
        for index in range(5):
            path = logs / f"usvfs-{index}.log"
            path.write_text("x")
            os.utime(path, (1_700_000_000 + index,) * 2)
        names = [name for name, _ in self.tool._diagnostic_log_files()]
        self.assertEqual(
            names,
            ["logs/mo_interface.log", "logs/usvfs-4.log", "logs/usvfs-3.log",
             "logs/usvfs-2.log", "logs/memory_diagnostics.log"],
        )

    def test_bridge_logs_only_for_elden_ring_games(self) -> None:
        temp = self.tmp / "temp"
        temp.mkdir()
        for name in ("EldenRingMO2Bridge.log", "NightreignMO2Bridge.previous.log",
                     "NightreignMO2Me3Compat.log"):
            (temp / name).write_text("x")
        with mock.patch.object(info.tempfile, "gettempdir", return_value=str(temp)):
            self.assertEqual(self.tool._diagnostic_log_files(), [])
            self.tool._organizer.game = Game(short="eldenring")
            self.assertEqual(
                [n for n, _ in self.tool._diagnostic_log_files()], ["bridge/current.log"]
            )
            self.tool._organizer.game = Game(short="nightreign")
            self.assertEqual(
                [n for n, _ in self.tool._diagnostic_log_files()],
                ["bridge/previous.log", "bridge/me3_compat.log"],
            )

    def test_log_tail(self) -> None:
        log = self.tmp / "a.log"
        log.write_text("\n".join(f"line {i}" for i in range(10)) + "\n")
        text, size, cut = info.Mo2RevampedInfo._log_tail(log, 3)
        self.assertEqual(text, "line 7\nline 8\nline 9\n")
        self.assertTrue(cut)
        text, _, cut = info.Mo2RevampedInfo._log_tail(log, 50)
        self.assertEqual(len(text.splitlines()), 10)
        self.assertFalse(cut)
        # a long file: only its end is read, and the first line of the window is cut
        big = self.tmp / "big.log"
        big.write_text("".join(f"line {i:07}\n" for i in range(100000)))
        text, size, cut = info.Mo2RevampedInfo._log_tail(big, 2)
        self.assertEqual(text, "line 0099998\nline 0099999\n")
        self.assertTrue(cut)
        self.assertGreater(size, 256 * 1024)
        wide = self.tmp / "wide.log"
        wide.write_text("".join("x" * 100 + "\n" for _ in range(5000)))
        text, _, cut = info.Mo2RevampedInfo._log_tail(wide, 10)
        self.assertEqual(len(text.splitlines()), 10)
        self.assertTrue(cut)


class SummaryAndReportTest(Base):
    def summary(self, version, build=None, developer=None) -> str:
        APP.setProperty("revampedVersion", version)
        APP.setProperty("revampedBuild", build)
        APP.setProperty("revampedDeveloperMode", developer)
        self.addCleanup(APP.setProperty, "revampedVersion", None)
        self.addCleanup(APP.setProperty, "revampedBuild", None)
        self.addCleanup(APP.setProperty, "revampedDeveloperMode", None)
        return self.tool._report_summary()

    def test_channels(self) -> None:
        for version, channel in (
            ("1.1.0-beta.18", "beta"), ("1.0.0-rc.1", "beta"), ("1.2.0-alpha.3", "development"),
            ("1.2.0-preview", "development"), ("1.0.0", "stable"), ("", "stable"),
            ("2.0.0", "stable"), ("2.0.0-rc.1", "beta"),
        ):
            self.assertIn(f"Channel: {channel}", self.summary(version), version)
        text = self.summary("1.0.0", "abc123", True)
        self.assertIn("Build: abc123", text)
        self.assertIn("Developer mode: on", text)
        self.assertIn("Version: 1.0.0\n", text)
        self.assertIn("Version: unknown", self.summary(""))

    def test_elden_ring_section_reads_the_plugin_versions(self) -> None:
        self.assertNotIn("[Elden Ring tools]", self.summary("1.0.0"))
        self.tool._organizer.game = Game(short="eldenring")
        text = self.summary("1.0.0")
        self.assertIn("[Elden Ring tools]", text)
        self.assertIn("Native bridge: ", text)
        self.assertTrue(text.endswith("\n"))

    def test_component_versions_survive_a_missing_organizer(self) -> None:
        self.tool._organizer.appVersion = mock.Mock(side_effect=RuntimeError)
        versions = self.tool._component_versions()
        self.assertEqual(versions["mo2"], "2.5.2")
        self.assertTrue(versions["openssl"])
        with mock.patch.object(Path, "read_text", side_effect=OSError):
            fallback = self.tool._component_versions()
        self.assertEqual(fallback["installer"], "alpha.76")
        self.assertEqual(fallback["plugin"], "0.5.0-alpha.84")

    def test_report_files_redacted_in_order(self) -> None:
        logs = self.base / "logs"
        logs.mkdir()
        user = os.environ.get("USERNAME", "someone")
        (logs / "mo_interface.log").write_text("\n".join(f"{i} C:\\Users\\{user}\\x" for i in range(900)))
        with mock.patch.object(info.Mo2RevampedInfo, "DefaultLogLines", 5), \
                mock.patch.object(info.Mo2RevampedInfo, "LogLines", {"logs/mo_interface.log": 4}):
            files = self.tool._build_report()
        names = [name for name, _ in files]
        self.assertEqual(names, ["report.txt", "logs/mo_interface.log", "included-files.txt"])
        self.assertTrue(files[1][1].startswith("[MO2 Revamped report: only the last 4 lines]"))
        self.assertNotIn(user, files[1][1])
        self.assertIn("last 4 lines", files[2][1])

    def test_report_with_a_log_that_cannot_be_read(self) -> None:
        logs = self.base / "logs"
        logs.mkdir()
        (logs / "mo_interface.log").write_text("x")
        with mock.patch.object(info.Mo2RevampedInfo, "_log_tail", side_effect=OSError("locked")):
            files = self.tool._build_report()
        self.assertIn("Could not read logs/mo_interface.log: locked", files[-1][1])
        files = info.Mo2RevampedInfo._build_report(self.tool)
        self.assertEqual(files[0][0], "report.txt")

    def test_report_without_logs(self) -> None:
        files = self.tool._build_report()
        self.assertEqual(files[-1], ("included-files.txt", "No log files were available.\n"))


class FakeSaveDialog:
    answers: list[str] = []
    instances: list = []

    class AcceptMode:
        AcceptSave = 1

    def __init__(self, parent=None):
        self.chosen = ""
        FakeSaveDialog.instances.append(self)

    def __getattr__(self, name):
        return lambda *args, **kwargs: None

    def exec(self):
        if not FakeSaveDialog.answers:
            return 0
        self.chosen = FakeSaveDialog.answers.pop(0)
        return int(info.QDialog.DialogCode.Accepted) if self.chosen is not None else 0

    def selectedFiles(self):
        return [self.chosen] if self.chosen else []

    def findChildren(self, kind):
        return []


class SaveReportTest(Base):
    def setUp(self) -> None:
        super().setUp()
        FakeSaveDialog.answers = []
        FakeSaveDialog.instances = []
        self.notices: list[tuple] = []
        for name, new in (
            ("QFileDialog", FakeSaveDialog),
            ("_show_report_notice", staticmethod(lambda *a: self.notices.append(a))),
        ):
            patcher = mock.patch.object(
                info if name == "QFileDialog" else info.Mo2RevampedInfo, name, new
            )
            patcher.start()
            self.addCleanup(patcher.stop)
        FakeSaveDialog.AcceptMode = type("A", (), {"AcceptSave": 1})
        FakeSaveDialog.FileMode = type("F", (), {"AnyFile": 0})
        FakeSaveDialog.DialogLabel = type(
            "L", (), {k: 0 for k in ("LookIn", "FileName", "FileType", "Accept", "Reject")}
        )
        self.files = [("report.txt", "hello"), ("logs/a.log", "line")]

    def test_saved_zip_holds_the_files(self) -> None:
        target = self.tmp / "out.zip"
        FakeSaveDialog.answers = [str(target)]
        self.assertTrue(self.tool._save_report(None, self.files))
        with zipfile.ZipFile(target) as archive:
            self.assertEqual(archive.read("report.txt"), b"hello")
            self.assertEqual(archive.namelist(), ["report.txt", "logs/a.log"])
        self.assertEqual(self.notices[0][1], "MO2RevampedReportSuccessDialog")

    def test_cancelled_or_empty_choice(self) -> None:
        self.assertFalse(self.tool._save_report(None, self.files))
        FakeSaveDialog.answers = [None]
        self.assertFalse(self.tool._save_report(None, self.files))
        FakeSaveDialog.answers = [""]
        self.assertFalse(self.tool._save_report(None, self.files))
        self.assertEqual(self.notices, [])

    def test_other_extension_gets_zip_and_asks_before_replacing(self) -> None:
        (self.tmp / "report.txt.zip").write_text("old")
        asked = []

        def question(parent, title, text):
            asked.append(text)
            return info.QMessageBox.StandardButton.No if len(asked) == 1 else info.QMessageBox.StandardButton.Yes

        FakeSaveDialog.answers = [str(self.tmp / "report.txt"), str(self.tmp / "report.txt")]
        with mock.patch.object(info.QMessageBox, "question", question):
            self.assertTrue(self.tool._save_report(None, self.files))
        self.assertEqual(len(asked), 2)
        self.assertTrue(zipfile.is_zipfile(self.tmp / "report.txt.zip"))
        # a new name with another extension needs no question
        FakeSaveDialog.answers = [str(self.tmp / "fresh.log")]
        self.assertTrue(self.tool._save_report(None, self.files))
        self.assertTrue((self.tmp / "fresh.log.zip").is_file())

    def test_a_failure_removes_the_unfinished_zip(self) -> None:
        target = self.tmp / "bad.zip"
        FakeSaveDialog.answers = [str(target)]
        files = [("report.txt", "ok"), ("x", object())]
        with mock.patch.object(info, "qCritical"):
            self.assertFalse(self.tool._save_report(None, files))
        self.assertFalse(target.exists())
        self.assertEqual(self.notices[0][1], "MO2RevampedReportErrorDialog")

    def test_a_zip_that_cannot_even_be_opened_is_left_alone(self) -> None:
        folder = self.tmp / "folder.zip"
        folder.mkdir()
        FakeSaveDialog.answers = [str(folder)]
        with mock.patch.object(info, "qCritical"):
            self.assertFalse(self.tool._save_report(None, self.files))
        self.assertTrue(folder.is_dir())

    def test_report_failed_unlink_error_is_ignored(self) -> None:
        with mock.patch.object(info, "qCritical") as critical, \
                mock.patch.object(Path, "unlink", side_effect=OSError):
            self.tool._report_failed(None, RuntimeError("caf\u00e9"), str(self.tmp / "x.zip"))
        self.assertTrue(critical.call_args[0][0].isascii())
        self.assertIn("caf\u00e9", self.notices[0][4])

    def test_bundle_builds_then_previews_or_reports_the_failure(self) -> None:
        previews = []

        class Preview:
            def __init__(self, parent, files, save):
                previews.append(files)

            def exec(self):
                return 0

        with mock.patch.object(info, "_ReportPreview", Preview):
            self.tool._create_diagnostics_bundle(None)
        self.assertEqual(previews[0][0][0], "report.txt")
        self.assertEqual(FakeQApplication.calls, ["set", "restore"])
        FakeQApplication.calls = []
        with mock.patch.object(info.Mo2RevampedInfo, "_build_report", side_effect=RuntimeError("boom")), \
                mock.patch.object(info, "qCritical"):
            self.tool._create_diagnostics_bundle(None)
        self.assertEqual(FakeQApplication.calls, ["set", "restore"])
        self.assertEqual(self.notices[-1][1], "MO2RevampedReportErrorDialog")


if __name__ == "__main__":
    unittest.main(verbosity=2)
