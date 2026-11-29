"""The script extender checker: the log lines it understands, the problems it
reports for the game's and the editor's logs, and the log read once while it
doesn't change (not shipped).

    py -3.12 -I source/revamped/tests/stability/test_script_extender_checker.py

MO2_RUNTIME points to an MO2 Revamped folder (default D:\\mo2build\\complete-dev)
whose plugin_python has mobase.
"""

from __future__ import annotations

import os
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
for folder in (RUNTIME, RUNTIME / "dlls", RUNTIME / "plugins/plugin_python/dlls"):
    if folder.is_dir():
        os.add_dll_directory(str(folder))
sys.path.insert(0, str(RUNTIME / "plugins/plugin_python/libs"))
sys.path.insert(0, str(REPO / "source/mo2-python-plugins"))

import mobase  # noqa: E402,F401
from PyQt6.QtCore import QCoreApplication  # noqa: E402

import ScriptExtenderPluginChecker as checker  # noqa: E402

APP = QCoreApplication.instance() or QCoreApplication([])


class Directory:
    def __init__(self, path):
        self.path = str(path)

    def absolutePath(self):
        return self.path


class Game:
    def __init__(self, name, docs, install):
        self.name, self.docs, self.install = name, docs, install

    def gameName(self):
        return self.name

    def documentsDirectory(self):
        return Directory(self.docs)

    def gameDirectory(self):
        return Directory(self.install)

    def dataDirectory(self):
        return Directory(Path(self.install) / "Data")


class Organizer:
    def __init__(self, game):
        self.game = game
        self.finished = []
        self.origins = {}

    def managedGame(self):
        return self.game

    def onFinishedRun(self, callback):
        self.finished.append(callback)

    def getFileOrigins(self, relative):
        relative = relative.replace("\\", "/")
        if relative not in self.origins:
            raise RuntimeError(relative)
        return self.origins[relative]


def line(path, status, name="Plug", version="00000001", info="00000001"):
    return f"plugin {path} ({info} {name} {version}) {status}\n"


class Messages(unittest.TestCase):
    def test_lines_are_told_apart(self):
        parse = checker.PluginMessage.parseLine
        self.assertIs(parse(line("C:/g/Data/SKSE/Plugins/a.dll", "loaded correctly"))[0], checker.NormalPluginMessage)
        self.assertIs(
            parse("couldn't load plugin C:/g/a.dll (Error 126: missing.dll)\n")[0],
            checker.CouldntLoadPluginMessage,
        )
        self.assertIs(
            parse("plugin C:/g/a.dll does not appear to be an SKSE plugin\n")[0],
            checker.NotAPluginMessage,
        )
        self.assertIsNone(parse("just a log line\n"))
        self.assertIsNone(checker.PluginMessage.PluginMessageFactory("nothing\n", None))

    def test_messages_read_naturally(self):
        organizer = Organizer(Game("Skyrim Special Edition", "d", "g"))
        organizer.origins = {"SKSE/Plugins/a.dll": ["ModA"]}
        game = Path("g")
        organizer.game = Game("Skyrim Special Edition", "d", game)
        path = str(game / "Data" / "SKSE" / "Plugins" / "a.dll")
        make = checker.PluginMessage.PluginMessageFactory
        loaded = make(line(path, "loaded correctly"), organizer)
        self.assertTrue(loaded.successful())
        self.assertEqual(loaded.asMessage(), "Plug version 1 (a.dll, ModA) loaded correctly.")
        broken = make(line(path, "disabled, bad version data"), organizer)
        self.assertFalse(broken.successful())
        self.assertIn("disabled, bad version data", broken.asMessage())
        odd = make(line(path, "blacklisted for a reason"), organizer)
        self.assertIn("blacklisted for a reason", odd.asMessage())
        self.assertTrue(make(line(path, "no version data"), organizer).successful())
        missing = make(f"couldn't load plugin {path} (Error 126: needs x.dll)\n", organizer)
        self.assertEqual(
            missing.asMessage(), "a.dll (ModA): a DLL it needs is missing (error 126). needs x.dll"
        )
        wrong = make(f"couldn't load plugin {path} (Error code 193)\n", organizer)
        self.assertIn("32-bit", wrong.asMessage())
        other = make(f"couldn't load plugin {path} (Error 5)\n", organizer)
        self.assertIn("couldn't load it (error 5)", other.asMessage())
        self.assertFalse(other.successful())
        not_plugin = make(f"plugin {path} does not appear to be an FOSE plugin\n", organizer)
        self.assertEqual(not_plugin.asMessage(), "a.dll (ModA): not a script extender plugin.")
        # a plugin whose origin is unknown is nobody's problem
        unknown = make(line(str(game / "Data" / "elsewhere" / "z.dll"), "disabled, bad version data"), organizer)
        self.assertEqual(unknown.pluginPath().name, "z.dll")
        self.assertFalse(unknown.valid())
        self.assertTrue(unknown.successful())
        self.assertEqual(
            checker.PluginMessage(path, organizer).asMessage(), "a.dll (ModA)"
        )


class Checker(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="se-checker-"))
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.docs = self.tmp / "docs"
        self.install = self.tmp / "game"
        (self.docs / "SKSE").mkdir(parents=True)
        (self.install / "Data").mkdir(parents=True)
        self.organizer = Organizer(Game("Skyrim", self.docs, self.install))
        self.plugins = self.install / "Data" / "SKSE" / "Plugins"
        self.organizer.origins = {
            "SKSE/Plugins/bad.dll": ["BadMod"],
            "SKSE/Plugins/good.dll": ["GoodMod"],
        }
        self.check = checker.ScriptExtenderPluginChecker()
        self.assertTrue(self.check.init(self.organizer))

    def log(self, name, *lines):
        path = self.docs / "SKSE" / name
        path.write_text("".join(lines), encoding="cp1252")
        return path

    def entry(self, name, status):
        return line(str(self.plugins / name), status)

    def test_identity(self):
        check = self.check
        self.assertEqual(check.name(), "Script Extender Plugin Load Checker")
        self.assertEqual(check.localizedName(), "Script Extender Plugin Load Checker")
        self.assertEqual(check.author(), "AnyOldName3")
        self.assertIn("didn't load", check.description())
        self.assertEqual(check.settings(), [])
        self.assertFalse(check.hasGuidedFix(0))
        self.assertIsNone(check.startGuidedFix(0))
        self.assertIn("Some script extender plugins", check.shortDescription(0))
        self.assertIsInstance(check.version(), mobase.VersionInfo)
        self.assertIs(checker.createPlugin().__class__, checker.ScriptExtenderPluginChecker)
        self.assertEqual(len(check.requirements()), 1)

    def test_finished_run_invalidates_the_problems(self):
        with mock.patch.object(checker.ScriptExtenderPluginChecker, "_invalidate") as invalidate:
            self.organizer.finished[0]("program", 0)
        invalidate.assert_called_once()

    def test_no_log_no_problem(self):
        self.assertEqual(self.check.activeProblems(), [])

    def test_a_plugin_that_did_not_load(self):
        self.log(
            "skse.log",
            "unrelated\n",
            self.entry("bad.dll", "disabled, bad version data"),
            self.entry("good.dll", "loaded correctly"),
            self.entry("bad.dll", "disabled, bad version data"),
        )
        self.assertEqual(self.check.activeProblems(), [0])
        text = self.check.fullDescription(0)
        self.assertEqual(text.count("bad.dll"), 1, "the same message is listed once")
        self.assertIn("BadMod", text)
        self.assertNotIn("good.dll", text)

    def test_the_editor_log_can_clear_or_add_a_problem(self):
        self.log("skse.log", self.entry("bad.dll", "disabled, bad version data"))
        self.log("skse_editor.log", self.entry("bad.dll", "loaded correctly"))
        # loaded in the editor: not a problem
        self.assertEqual(self.check.activeProblems(), [])
        # loaded by the game: the editor's failure is not a problem
        self.log("skse.log", self.entry("good.dll", "loaded correctly"))
        self.log("skse_editor.log", self.entry("good.dll", "disabled, bad version data"))
        self.assertEqual(self.check.activeProblems(), [])
        # the game's log says nothing of it: the editor's failure counts
        self.log("skse.log", "nothing here\n")
        self.assertEqual(self.check.activeProblems(), [0])
        self.assertIn("good.dll", self.check.fullDescription(0))
        self.log("skse_editor.log", self.entry("good.dll", "disabled, bad version data"))
        self.log("skse.log", self.entry("good.dll", "disabled, bad version data"))
        self.assertEqual(self.check.fullDescription(0).count("good.dll"), 1)

    def test_game_without_an_editor_log_and_install_folder_logs(self):
        self.organizer.game = Game("Fallout 4", self.docs, self.install)
        (self.docs / "F4SE").mkdir()
        (self.docs / "F4SE" / "f4se.log").write_text(
            self.entry("bad.dll", "disabled, bad version data"), encoding="cp1252"
        )
        self.assertEqual(self.check.activeProblems(), [0])
        self.organizer.game = Game("New Vegas", self.docs, self.install)
        (self.install / "nvse.log").write_text(
            self.entry("bad.dll", "disabled, bad version data"), encoding="cp1252"
        )
        self.assertEqual(self.check.activeProblems(), [0])

    def test_log_is_parsed_once_while_it_does_not_change(self):
        path = self.log("skse.log", self.entry("bad.dll", "disabled, bad version data"))
        self.assertEqual(self.check.activeProblems(), [0])
        real = checker.PluginMessage.parseLine
        with mock.patch.object(checker.PluginMessage, "parseLine", side_effect=real) as parse:
            self.assertEqual(self.check.activeProblems(), [0])
            self.assertEqual(parse.call_count, 0)
            path.write_text(self.entry("bad.dll", "loaded correctly") * 2, encoding="cp1252")
            os.utime(path, ns=(path.stat().st_atime_ns, path.stat().st_mtime_ns + 10**9))
            self.assertEqual(self.check.activeProblems(), [])
            self.assertGreater(parse.call_count, 0)
        # a log that is removed is forgotten
        path.unlink()
        self.assertEqual(self.check.activeProblems(), [])

    def test_a_path_in_utf8_does_not_hide_the_log(self):
        # "с" (Cyrillic) is D1 81 in UTF-8, and 81 has no cp1252 character:
        # the whole log was dropped and no failed plugin was reported
        path = self.log("skse.log")
        other = line("C:/Игры/Skyrim/Data/SKSE/Plugins/русский.dll", "loaded correctly")
        path.write_bytes(
            other.encode("utf-8")
            + self.entry("bad.dll", "disabled, bad version data").encode("cp1252")
        )
        self.assertEqual(self.check.activeProblems(), [0])
        self.assertIn("bad.dll", self.check.fullDescription(0))

    def test_an_unreadable_log_is_only_logged(self):
        path = self.log("skse.log")
        path.write_bytes(b"\xff\xfe" + self.entry("bad.dll", "x").encode("cp1252"))
        with mock.patch.object(checker, "qDebug") as debug:
            with mock.patch.object(Path, "open", side_effect=PermissionError("locked")):
                self.assertEqual(self.check.activeProblems(), [])
        self.assertIn("locked", debug.call_args_list[0][0][0])


class EditorLogAndFallback(Checker):
    def test_an_unreadable_editor_log_is_only_logged(self):
        self.log("skse.log", self.entry("bad.dll", "disabled, bad version data"))
        editor = self.log("skse_editor.log", self.entry("bad.dll", "loaded correctly"))
        real = Path.open

        def open_log(path, *args, **kwargs):
            if path == editor:
                raise PermissionError("editor log locked")
            return real(path, *args, **kwargs)

        with mock.patch.object(checker, "qDebug") as debug:
            with mock.patch.object(Path, "open", open_log):
                # the game's log still counts
                self.assertEqual(self.check.activeProblems(), [0])
        self.assertIn("editor log locked", debug.call_args_list[0][0][0])

    def test_base_message_success(self):
        organizer = Organizer(Game("Skyrim", self.docs, self.install))
        base = checker.PluginMessage(self.plugins / "nowhere.dll", organizer)
        self.assertFalse(base.valid())
        self.assertTrue(base.successful())
        match = checker.NotAPluginMessage.__init__
        self.assertIsNotNone(match)

    def test_not_a_plugin_message_success(self):
        organizer = Organizer(Game("Skyrim", self.docs, self.install))
        organizer.origins = {"SKSE/Plugins/bad.dll": ["BadMod"]}
        path = str(self.plugins / "bad.dll")
        message = checker.PluginMessage.PluginMessageFactory(
            f"plugin {path} does not appear to be an SKSE plugin\n", organizer)
        self.assertFalse(message.successful())
        unknown = checker.PluginMessage.PluginMessageFactory(
            f"plugin {self.plugins / 'z.dll'} does not appear to be an SKSE plugin\n", organizer)
        self.assertTrue(unknown.successful())

    def test_without_mobase_the_stand_in_is_used(self):
        import importlib.util
        import types

        stand_in = types.ModuleType("mock_mobase")
        stand_in.IPluginDiagnose = type("IPluginDiagnose", (), {})
        spec = importlib.util.spec_from_file_location("sec_without_mobase", checker.__file__)
        module = importlib.util.module_from_spec(spec)
        with mock.patch.dict(sys.modules, {"mobase": None, "mock_mobase": stand_in}):
            spec.loader.exec_module(module)
        self.assertIs(module.mobase, stand_in)


if __name__ == "__main__":
    unittest.main(verbosity=2)
