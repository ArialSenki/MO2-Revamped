"""The FNIS tools (FNISTool.py, FNISPatches.py, FNISToolReset.py) with a fake
organizer over real folders. exec() of every dialog is replaced and message
boxes, file dialogs and FNIS itself are the test's own: nothing is shown or run."""

from __future__ import annotations

import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QEvent, Qt
from PyQt6.QtGui import QKeyEvent
from PyQt6.QtWidgets import QDialog, QFileDialog, QInputDialog, QMessageBox

import FNISPatches
import FNISTool
import FNISToolReset
import revamped_fluent as fluent

YES = QMessageBox.StandardButton.Yes
CANCEL = QMessageBox.StandardButton.Cancel


class Dir:
    def __init__(self, path):
        self.path = str(path)

    def absolutePath(self):
        return self.path


class Game:
    def __init__(self, data, name="Skyrim Special Edition"):
        self.data, self.name = data, name

    def dataDirectory(self):
        return Dir(self.data)

    def gameName(self):
        return self.name


class Mod:
    pass


class ModList:
    def __init__(self):
        self.mods = {}
        self.active = {}
        self.calls = []

    def getMod(self, name):
        return self.mods.get(name)

    def state(self, name):
        return mobase.ModState.ACTIVE if self.active.get(name) else mobase.ModState.VALID

    def setActive(self, name, value):
        self.calls.append((name, value))
        self.active[name] = value


class Organizer:
    def __init__(self, root: Path):
        self.root = root
        self.mods = root / "mods ñ"
        self.data = root / "Data"
        self.mods.mkdir()
        self.data.mkdir()
        self.settings = {}
        self.game = Game(self.data)
        self.list = ModList()
        self.started = []
        self.handle = 5
        self.waited = []
        self.refreshed = []

    def pluginSetting(self, plugin, key):
        return self.settings.get((plugin, key))

    def setPluginSetting(self, plugin, key, value):
        self.settings[(plugin, key)] = value

    def modsPath(self):
        return str(self.mods)

    def managedGame(self):
        return self.game

    def modList(self):
        return self.list

    def startApplication(self, exe, args, **kwargs):
        self.started.append((exe, args, kwargs))
        return self.handle

    def waitForApplication(self, handle):
        self.waited.append(handle)

    def refresh(self, save=False):
        self.refreshed.append(save)

    def put(self, **values):
        for key, value in values.items():
            self.settings[(FNISTool.TOOL_NAME, key.replace("_", "-"))] = value


class Case(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="FNIS é "))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.org = Organizer(self.root)

    def mod(self, name, files=()):
        folder = self.org.mods / name
        folder.mkdir()
        for file in files:
            (folder / file).write_bytes(b"x")
        return folder

    def fnis_in_mod(self, name="FNIS Behavior"):
        folder = self.mod(name, [FNISTool.EXECUTABLE])
        return str(folder / FNISTool.EXECUTABLE)


class Paths(Case):
    def test_norm_and_relative(self):
        self.assertEqual(FNISTool._norm(""), "")
        self.assertEqual(FNISTool._norm("a/b"), os.path.normcase(os.path.abspath("a/b")))
        base = str(self.root)
        self.assertEqual(FNISTool._relative(os.path.join(base, "a", "b"), base), os.path.join("a", "b"))
        self.assertIsNone(FNISTool._relative(base, base))
        self.assertIsNone(FNISTool._relative("", base))
        self.assertIsNone(FNISTool._relative(base, ""))
        self.assertIsNone(FNISTool._relative(os.path.join(base, "..", "other"), base))
        # different drives: commonpath raises ValueError
        with mock.patch("os.path.commonpath", side_effect=ValueError):
            self.assertIsNone(FNISTool._relative(base + "x", base))


class Settings(Case):
    def test_read_and_save(self):
        settings = FNISTool.FnisSettings(self.org)
        self.assertEqual(settings.executable, "")
        self.assertFalse(settings.initialised)
        settings.executable = "x.exe"
        settings.output_to_mod = True
        settings.output_path = "o"
        settings.logs_to_mod = True
        settings.logs_path = "l"
        settings.save()
        again = FNISTool.FnisSettings(self.org)
        self.assertEqual((again.executable, again.output_path, again.logs_path), ("x.exe", "o", "l"))
        self.assertTrue(again.initialised and again.logs_go_to_mod())
        again.output_to_mod = False
        self.assertFalse(again.logs_go_to_mod())

    def test_locations(self):
        settings = FNISTool.FnisSettings(self.org)
        self.assertEqual(settings.mods_folder(), str(self.org.mods))
        self.assertEqual(settings.data_folder(), str(self.org.data))
        self.assertEqual(settings.fnis_mod(), "")
        settings.executable = self.fnis_in_mod()
        self.assertEqual(settings.fnis_mod(), "FNIS Behavior")
        # a file right in the mods folder is in no mod
        settings.executable = str(self.org.mods / "GenerateFNISforUsers.exe")
        self.assertEqual(settings.fnis_mod(), "")
        settings.executable = str(self.root / "elsewhere" / "x.exe")
        self.assertEqual(settings.fnis_mod(), "")

    def test_executable_problem(self):
        settings = FNISTool.FnisSettings(self.org)
        self.assertIn("Choose", settings.executable_problem())
        settings.executable = str(self.root / "missing.exe")
        self.assertIn("no longer", settings.executable_problem())
        outside = self.root / "outside.exe"
        outside.write_bytes(b"x")
        settings.executable = str(outside)
        self.assertIn("virtual Data", settings.executable_problem())
        settings.executable = self.fnis_in_mod()
        self.assertEqual(settings.executable_problem(), "")
        data_exe = self.org.data / "Tools" / "GenerateFNISforUsers.exe"
        data_exe.parent.mkdir()
        data_exe.write_bytes(b"x")
        settings.executable = str(data_exe)
        self.assertEqual(settings.executable_problem(), "")

    def test_mod_problem(self):
        settings = FNISTool.FnisSettings(self.org)
        settings.executable = self.fnis_in_mod()
        self.assertIn("files", settings.mod_problem("", False))
        self.assertIn("logs", settings.mod_problem("", True))
        self.assertIn("no longer", settings.mod_problem(str(self.root / "else"), False))
        self.assertIn("no longer", settings.mod_problem(str(self.org.mods / "nope"), False))
        self.assertIn("no longer", settings.mod_problem(str(self.org.mods / "a" / "b"), False))
        self.assertIn("installed in", settings.mod_problem(str(self.org.mods / "FNIS Behavior"), False))
        out = self.mod("Out")
        logs = self.mod("Logs")
        settings.output_path = str(out)
        self.assertEqual(settings.mod_problem(str(out), False), "")
        self.assertIn("different", settings.mod_problem(str(out), True))
        self.assertEqual(settings.mod_problem(str(logs), True), "")

    def test_problem_chain(self):
        settings = FNISTool.FnisSettings(self.org)
        self.assertIn("Choose", settings.problem())
        settings.executable = self.fnis_in_mod()
        self.assertEqual(settings.problem(), "")
        settings.output_to_mod = True
        self.assertIn("files", settings.problem())
        settings.output_path = str(self.mod("Out"))
        self.assertEqual(settings.problem(), "")
        settings.logs_to_mod = True
        self.assertIn("logs", settings.problem())
        settings.logs_path = str(self.mod("Logs"))
        self.assertEqual(settings.problem(), "")


class Setup(Case):
    def ready(self):
        self.org.put(fnis_path=self.fnis_in_mod(), initialised=True)
        return FNISTool.FnisSettings(self.org)

    def dialog(self, settings=None, run=False):
        settings = settings or FNISTool.FnisSettings(self.org)
        dlg = FNISTool.SetupDialog(None, settings, run)
        self.addCleanup(dlg.deleteLater)
        return dlg

    def test_buttons_and_text_by_mode(self):
        self.assertEqual(self.dialog(run=False)._accept.text(), "Save")
        self.assertEqual(self.dialog(run=True)._accept.text(), "Save and run FNIS")

    def test_refresh_waits_until_nothing_is_wrong(self):
        dlg = self.dialog()
        self.assertFalse(dlg._accept.isEnabled())
        dlg._save()  # a problem: nothing saved
        self.assertFalse(self.org.settings)
        settings = self.ready()
        dlg = self.dialog(settings)
        self.assertTrue(dlg._accept.isEnabled())

    def test_output_rows_follow_the_switches(self):
        settings = self.ready()
        out, logs = self.mod("Out"), self.mod("Logs", ["a.txt"])
        settings.output_to_mod = True
        settings.output_path = str(out)
        settings.logs_to_mod = True
        settings.logs_path = str(logs)
        dlg = self.dialog(settings)
        self.assertTrue(dlg._accept.isEnabled())
        dlg._output_box.setChecked(False)
        self.assertFalse(dlg._logs_row.isEnabled())
        self.assertTrue(dlg._accept.isEnabled())
        dlg._output_box.setChecked(True)
        dlg._logs_box.setChecked(False)
        self.assertFalse(dlg._logs_mod_row.isEnabled())

    def test_note_for_a_mod_that_already_has_files(self):
        self.mod("Out", ["a.txt"])
        self.mod("Empty", ["meta.ini"])
        settings = self.ready()
        dlg = self.dialog(settings)
        dlg._output_box.setChecked(True)
        dlg._output_combo.setCurrentIndex(dlg._output_combo.findText("Out"))
        self.assertTrue(dlg._accept.isEnabled())
        dlg._output_combo.setCurrentIndex(dlg._output_combo.findText("Empty"))
        self.assertEqual(dlg._not_empty(str(self.org.mods / "Empty")), False)
        self.assertFalse(dlg._not_empty(str(self.org.mods / "gone")))
        self.assertTrue(dlg._not_empty(str(self.org.mods / "Out")))

    def test_mod_names_skip_separators_and_survive_a_missing_folder(self):
        self.mod("b")
        self.mod("A")
        self.mod("x_separator")
        (self.org.mods / "file.txt").write_bytes(b"x")
        dlg = self.dialog()
        self.assertEqual(dlg._mod_names(), ["A", "b"])
        shutil.rmtree(self.org.mods)
        self.assertEqual(dlg._mod_names(), [])

    def test_fill_selects_the_saved_mod(self):
        self.mod("One")
        two = self.mod("Two")
        dlg = self.dialog()
        dlg._fill(dlg._output_combo, str(two))
        self.assertEqual(dlg._output_combo.currentText(), "Two")
        dlg._fill(dlg._output_combo, "")
        self.assertEqual(dlg._output_combo.currentIndex(), -1)

    def test_new_mod(self):
        dlg = self.dialog(self.ready())
        combo = dlg._output_combo
        warn = mock.patch.object(QMessageBox, "warning")
        with mock.patch.object(QInputDialog, "getText", return_value=("", False)):
            dlg._new_mod(combo, "s")
        with mock.patch.object(QInputDialog, "getText", return_value=("   ", True)):
            dlg._new_mod(combo, "s")
        self.assertFalse(dlg.created_mods())
        for bad in ("a:b", "ends.", "x_separator", 'q"q', "a|b"):
            with mock.patch.object(QInputDialog, "getText", return_value=(bad, True)), warn as box:
                dlg._new_mod(combo, "s")
            self.assertIn("can't contain", box.call_args[0][2])
        self.mod("Taken")
        with mock.patch.object(QInputDialog, "getText", return_value=("Taken", True)), warn as box:
            dlg._new_mod(combo, "s")
        self.assertIn("already", box.call_args[0][2])
        with mock.patch.object(QInputDialog, "getText", return_value=("Nuevo ñ", True)), \
                mock.patch("os.mkdir", side_effect=PermissionError("denied")), warn as box:
            dlg._new_mod(combo, "s")
        self.assertIn("denied", box.call_args[0][2])
        self.assertFalse(dlg.created_mods())
        with mock.patch.object(QInputDialog, "getText", return_value=(" Nuevo ñ ", True)):
            dlg._new_mod(combo, "s")
        self.assertTrue(dlg.created_mods())
        self.assertTrue((self.org.mods / "Nuevo ñ").is_dir())
        self.assertEqual(combo.currentText(), "Nuevo ñ")

    def test_browse(self):
        dlg = self.dialog()
        with mock.patch.object(QFileDialog, "getOpenFileName", return_value=("", "")):
            dlg._browse()
        self.assertEqual(dlg._settings.executable, "")
        exe = self.fnis_in_mod()
        with mock.patch.object(QFileDialog, "getOpenFileName", return_value=(exe.replace("\\", "/"), "")) as ask:
            dlg._browse()
        self.assertEqual(ask.call_args[0][2], str(self.org.mods))
        self.assertEqual(dlg._settings.executable, os.path.normpath(exe))
        with mock.patch.object(QFileDialog, "getOpenFileName", return_value=("", "")) as ask:
            dlg._browse()
        self.assertEqual(ask.call_args[0][2], os.path.dirname(exe))

    def test_save_stores_the_choices(self):
        settings = self.ready()
        out = self.mod("Out")
        dlg = self.dialog(settings)
        dlg._output_box.setChecked(True)
        dlg._output_combo.setCurrentIndex(dlg._output_combo.findText("Out"))
        dlg._save()
        self.assertEqual(self.org.settings[(FNISTool.TOOL_NAME, "output-path")], str(out))
        self.assertTrue(self.org.settings[(FNISTool.TOOL_NAME, "initialised")])
        self.assertEqual(dlg.result(), QDialog.DialogCode.Accepted)

    def test_collect_keeps_the_path_of_a_row_that_is_off_and_empty(self):
        settings = self.ready()
        out = self.mod("Out")
        settings.output_to_mod = True
        settings.output_path = str(out)
        dlg = self.dialog(settings)
        dlg._output_box.setChecked(False)
        self.assertFalse(dlg._output_combo.isEnabled())
        dlg._output_combo.setCurrentIndex(-1)
        dlg._collect()
        self.assertEqual(settings.output_path, str(out))

    def test_setup_first_run_defaults_and_cancel(self):
        with mock.patch.object(FNISTool.SetupDialog, "exec", return_value=QDialog.DialogCode.Rejected):
            self.assertIsNone(FNISTool.setup(self.org, None, True))
        seen = []

        def accept(dlg):
            seen.append((dlg._settings.output_to_mod, dlg._settings.logs_to_mod))
            dlg._created = True
            return QDialog.DialogCode.Accepted

        with mock.patch.object(FNISTool.SetupDialog, "exec", accept):
            result = FNISTool.setup(self.org, None, False)
        self.assertEqual(seen, [(True, True)])
        self.assertIsNotNone(result)
        self.assertEqual(self.org.refreshed, [False])
        # initialised settings keep what was saved
        self.org.put(initialised=True, output_to_mod=False)
        with mock.patch.object(FNISTool.SetupDialog, "exec", accept):
            FNISTool.setup(self.org, None, False)
        self.assertEqual(seen[-1], (False, False))


class Tool(Case):
    def test_info(self):
        tool = FNISTool.FNISTool()
        self.assertTrue(tool.init(self.org))
        self.assertEqual(tool.name(), FNISTool.TOOL_NAME)
        self.assertTrue(tool.localizedName() and tool.author() and tool.description())
        self.assertEqual(tool.version().canonicalString()[:5], "2.0.0")
        self.assertEqual(len(tool.requirements()), 1)
        self.assertEqual(len(tool.settings()), 6)
        self.assertEqual(tool.tooltip(), tool.description())
        self.assertTrue(tool.icon().isNull())
        self.assertIn("Run", tool.displayName())
        tool.setParentWidget(None)
        self.assertIs(type(FNISTool.createPlugin()), FNISTool.FNISTool)

    def tool(self):
        tool = FNISTool.FNISTool()
        tool.init(self.org)
        return tool

    def ready(self, **extra):
        values = dict(fnis_path=self.fnis_in_mod(), initialised=True)
        values.update(extra)
        self.org.put(**values)

    def test_display_asks_for_setup_then_runs(self):
        tool = self.tool()
        with mock.patch.object(FNISTool, "setup", return_value=None) as setup:
            tool.display()
        self.assertTrue(setup.called)
        self.assertFalse(self.org.started)
        self.ready()
        tool.display()
        self.assertEqual(len(self.org.started), 1)
        # a saved choice that no longer holds asks again
        self.org.put(fnis_path=str(self.root / "gone.exe"))
        fixed = FNISTool.FnisSettings(self.org)
        fixed.executable = self.fnis_in_mod("Second")
        with mock.patch.object(FNISTool, "setup", return_value=fixed):
            tool.display()
        self.assertEqual(len(self.org.started), 2)

    def test_run_without_output_mod(self):
        self.ready(output_to_mod=False)
        self.tool().display()
        exe, args, kwargs = self.org.started[0]
        self.assertEqual(args, ["InstantExecute=1"])
        self.assertEqual(kwargs, {"forcedCustomOverwrite": "", "ignoreCustomOverwrite": True})
        self.assertEqual(self.org.waited, [5])
        self.assertEqual(self.org.refreshed, [])

    def test_run_with_output_and_logs_mods(self):
        out, logs = self.mod("Out ñ"), self.mod("Logs")
        self.ready(output_to_mod=True, output_path=str(out), output_logs_to_mod=True, output_logs_path=str(logs))
        self.tool().display()
        _, args, kwargs = self.org.started[0]
        self.assertEqual(args, [f'RedirectFiles="{out}"', "InstantExecute=1"])
        self.assertEqual(kwargs["forcedCustomOverwrite"], "Logs")
        self.assertFalse(kwargs["ignoreCustomOverwrite"])
        self.assertEqual(self.org.list.calls, [("Out ñ", False), ("Logs", True), ("Out ñ", True)])
        self.assertEqual(self.org.refreshed, [True])

    def test_run_with_output_mod_but_no_log_mod(self):
        out = self.mod("Out")
        self.ready(output_to_mod=True, output_path=str(out), output_logs_to_mod=False)
        self.tool().display()
        self.assertEqual(self.org.started[0][2]["forcedCustomOverwrite"], "")

    def test_a_program_that_does_not_start_reenables_the_output_mod(self):
        out = self.mod("Out")
        self.ready(output_to_mod=True, output_path=str(out), output_logs_to_mod=False)
        for handle in (0, mobase.INVALID_HANDLE_VALUE):
            self.org.handle = handle
            self.org.started.clear()
            self.org.list.calls.clear()
            with mock.patch.object(QMessageBox, "warning") as box:
                self.tool().display()
            self.assertTrue(box.called)
            self.assertEqual(self.org.waited, [])
            self.assertEqual(self.org.list.calls[-1], ("Out", True))

    def test_fnis_in_a_mod_that_is_off(self):
        self.ready(output_to_mod=False)
        self.org.list.mods["FNIS Behavior"] = Mod()
        with mock.patch.object(QMessageBox, "question", return_value=CANCEL):
            self.tool().display()
        self.assertFalse(self.org.started)
        with mock.patch.object(QMessageBox, "question", return_value=YES):
            self.tool().display()
        self.assertEqual(self.org.list.calls[0], ("FNIS Behavior", True))
        self.assertEqual(len(self.org.started), 1)
        # already on: no question
        with mock.patch.object(QMessageBox, "question", side_effect=AssertionError):
            self.org.list.active["FNIS Behavior"] = True
            self.tool().display()


class Reset(Case):
    def test_info_and_display(self):
        tool = FNISToolReset.FNISToolReset()
        self.assertTrue(tool.init(self.org))
        self.assertEqual(tool.name(), "FNIS Integration Tool Reset")
        self.assertTrue(tool.localizedName() and tool.author() and tool.description())
        self.assertEqual(tool.version().canonicalString()[:5], "2.0.0")
        self.assertEqual(tool.master(), FNISTool.TOOL_NAME)
        self.assertEqual(tool.settings(), [])
        self.assertEqual(tool.tooltip(), tool.description())
        self.assertTrue(tool.icon().isNull())
        self.assertIn("FNIS", tool.displayName())
        tool.setParentWidget(None)
        with mock.patch.object(FNISToolReset, "setup") as setup:
            tool.display()
        setup.assert_called_once_with(self.org, None, False)
        self.assertIs(type(FNISToolReset.createPlugin()), FNISToolReset.FNISToolReset)


PATCH_LIST = "﻿header#line\nA#0#x#y#Alpha patch\n#skipped#a#b#c\n'comment\n\nB#1#x#y#Hidden patch\nshort#line\nC#0#x#y#Ñandú patch#chk\n"


class Patches(Case):
    def test_read_patch_list(self):
        path = self.root / "PatchListSE.txt"
        path.write_bytes(PATCH_LIST.encode("utf-8"))
        patches = FNISPatches.read_patch_list(str(path))
        self.assertEqual([(p.id, p.hidden, p.text) for p in patches],
                         [("A", False, "Alpha patch"), ("B", True, "Hidden patch"), ("C", False, "Ñandú patch")])
        path.write_bytes(b"")
        self.assertEqual(FNISPatches.read_patch_list(str(path)), [])
        path.write_bytes(b"h\nA#0#x#y#bad \xff byte\n")
        self.assertIn("�", FNISPatches.read_patch_list(str(path))[0].text)
        with self.assertRaises(OSError):
            FNISPatches.read_patch_list(str(self.root / "missing.txt"))

    def test_read_and_write_enabled(self):
        path = self.root / "MyPatches.txt"
        self.assertEqual(FNISPatches.read_enabled(str(path)), [])
        FNISPatches.write_enabled(str(path), ["A", "ñ"])
        self.assertEqual(FNISPatches.read_enabled(str(path)), ["A", "ñ"])
        path.write_bytes(b"\xef\xbb\xbfX\n\n  Y  \r\n")
        self.assertEqual(FNISPatches.read_enabled(str(path)), ["X", "Y"])

    def test_write_enabled_leaves_the_old_file_on_failure(self):
        (self.root / "w").mkdir()
        path = self.root / "w" / "MyPatches.txt"
        FNISPatches.write_enabled(str(path), ["Old"])
        with mock.patch("os.replace", side_effect=PermissionError("locked")):
            with self.assertRaises(PermissionError):
                FNISPatches.write_enabled(str(path), ["New"])
        self.assertEqual(path.read_text(), "Old\n")
        self.assertEqual([p.name for p in path.parent.iterdir()], ["MyPatches.txt"])
        # the temporary file can't be removed either: the first error still comes out
        with mock.patch("os.replace", side_effect=PermissionError("locked")), \
                mock.patch("os.remove", side_effect=OSError("busy")):
            with self.assertRaises(PermissionError):
                FNISPatches.write_enabled(str(path), ["New"])

    def test_keep_enter_filter(self):
        keep = FNISPatches._KeepEnter(None)
        for key, expected in ((Qt.Key.Key_Return, True), (Qt.Key.Key_Enter, True), (Qt.Key.Key_A, False)):
            event = QKeyEvent(QEvent.Type.KeyPress, key, Qt.KeyboardModifier.NoModifier)
            self.assertEqual(keep.eventFilter(None, event), expected)
        self.assertFalse(keep.eventFilter(None, QKeyEvent(QEvent.Type.KeyRelease, Qt.Key.Key_Return,
                                                           Qt.KeyboardModifier.NoModifier)))

    def make(self, patches, enabled):
        dlg = FNISPatches.PatchesDialog(None, patches, enabled)
        self.addCleanup(dlg.deleteLater)
        return dlg

    def test_dialog(self):
        patches = [FNISPatches.Patch(["A", "0", "", "", "Alpha"]),
                   FNISPatches.Patch(["b", "0", "", "", "Beta ñ"]),
                   FNISPatches.Patch(["H", "1", "", "", "Hidden"])]
        dlg = self.make(patches, {"B"})
        self.assertEqual(dlg.choices(), {"A": False, "b": True})
        self.assertIn("1 of 2", dlg._count.text())
        dlg._list.item(0).setCheckState(Qt.CheckState.Checked)
        self.assertIn("2 of 2", dlg._count.text())
        dlg._search.setText(" BETA Ñ ")
        self.assertEqual([dlg._list.item(r).isHidden() for r in range(2)], [True, False])
        dlg._search.setText("a")
        self.assertEqual([dlg._list.item(r).isHidden() for r in range(2)], [False, False])
        dlg._search.setText("")
        self.assertFalse(dlg._list.item(0).isHidden())

    def test_dialog_without_patches(self):
        dlg = self.make([FNISPatches.Patch(["H", "1", "", "", "Hidden"])], set())
        self.assertIn("no patches", dlg._count.text())
        self.assertEqual(dlg.choices(), {})


class PatchesTool(Case):
    def setUp(self):
        super().setUp()
        folder = self.org.mods / "FNIS Behavior"
        folder.mkdir()
        (folder / "GenerateFNISforUsers.exe").write_bytes(b"x")
        self.folder = folder
        self.org.put(fnis_path=str(folder / "GenerateFNISforUsers.exe"), initialised=True)
        (folder / "PatchListSE.txt").write_bytes(PATCH_LIST.encode("utf-8"))
        self.tool = FNISPatches.FNISPatches()
        self.tool.init(self.org)

    def test_info(self):
        tool = self.tool
        self.assertEqual(tool.name(), "FNIS Patches Tool")
        self.assertTrue(tool.localizedName() and tool.author() and tool.description())
        self.assertEqual(tool.version().canonicalString()[:5], "2.0.0")
        self.assertEqual(tool.master(), FNISTool.TOOL_NAME)
        self.assertEqual(tool.settings(), [])
        self.assertEqual(tool.tooltip(), tool.description())
        self.assertTrue(tool.icon().isNull())
        self.assertIn("patches", tool.displayName())
        tool.setParentWidget(None)
        self.assertIs(type(FNISPatches.createPlugin()), FNISPatches.FNISPatches)

    def run_display(self, result=QDialog.DialogCode.Accepted, edit=None):
        def execute(dlg):
            if edit:
                edit(dlg)
            return result

        with mock.patch.object(FNISPatches.PatchesDialog, "exec", execute):
            self.tool.display()

    def test_save_keeps_hidden_and_unknown_patches(self):
        (self.folder / "MyPatches.txt").write_text("B\nGone\nC\n", encoding="utf-8")

        def edit(dlg):
            dlg._list.item(0).setCheckState(Qt.CheckState.Checked)  # A on
            dlg._list.item(1).setCheckState(Qt.CheckState.Unchecked)  # C off

        self.run_display(edit=edit)
        self.assertEqual(FNISPatches.read_enabled(str(self.folder / "MyPatches.txt")), ["B", "Gone", "A"])

    def test_cancel_writes_nothing(self):
        self.run_display(result=QDialog.DialogCode.Rejected)
        self.assertFalse((self.folder / "MyPatches.txt").exists())

    def test_game_picks_the_list(self):
        (self.folder / "PatchListVR.txt").write_bytes(b"h\nV#0#x#y#VR patch\n")
        self.org.game.name = "Skyrim VR"
        seen = []
        self.run_display(edit=lambda dlg: seen.extend(dlg.choices()))
        self.assertEqual(seen, ["V"])
        self.org.game.name = "Something Else"
        seen.clear()
        self.run_display(edit=lambda dlg: seen.extend(dlg.choices()))
        self.assertEqual(seen, ["A", "C"])

    def test_warnings(self):
        with mock.patch.object(QMessageBox, "warning") as box:
            (self.folder / "PatchListSE.txt").unlink()
            self.tool.display()
        self.assertIn("patch list could not be read", box.call_args[0][2])
        (self.folder / "PatchListSE.txt").write_bytes(PATCH_LIST.encode("utf-8"))
        with mock.patch.object(QMessageBox, "warning") as box, \
                mock.patch.object(FNISPatches, "read_enabled", side_effect=OSError("denied")):
            self.tool.display()
        self.assertIn("could not be read", box.call_args[0][2])
        with mock.patch.object(QMessageBox, "warning") as box, \
                mock.patch.object(FNISPatches, "write_enabled", side_effect=OSError("full")):
            self.run_display()
        self.assertIn("could not be saved", box.call_args[0][2])

    def test_not_set_up(self):
        self.org.put(fnis_path="")
        with mock.patch.object(QMessageBox, "question", return_value=CANCEL):
            self.tool.display()
        with mock.patch.object(QMessageBox, "question", return_value=YES), \
                mock.patch.object(FNISPatches, "setup", return_value=None):
            self.tool.display()
        broken = FNISTool.FnisSettings(self.org)
        with mock.patch.object(QMessageBox, "question", return_value=YES), \
                mock.patch.object(FNISPatches, "setup", return_value=broken):
            self.tool.display()
        good = FNISTool.FnisSettings(self.org)
        good.executable = str(self.folder / "GenerateFNISforUsers.exe")
        with mock.patch.object(QMessageBox, "question", return_value=YES), \
                mock.patch.object(FNISPatches, "setup", return_value=good):
            self.run_display(result=QDialog.DialogCode.Rejected)
        self.assertFalse((self.folder / "MyPatches.txt").exists())


if __name__ == "__main__":
    unittest.main()
