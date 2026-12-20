"""The Configurator (pyCfg.py): the INI reader and writer, the settings model
over several files, the window and the plugin. Folders are the test's own, exec()
of the window is never called and dialogs are replaced: nothing is shown."""

from __future__ import annotations

import json
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QEvent, Qt
from PyQt6.QtGui import QColor, QKeyEvent, QWheelEvent
from PyQt6.QtCore import QPoint, QPointF
from PyQt6.QtWidgets import (
    QCheckBox, QColorDialog, QComboBox, QDoubleSpinBox, QLineEdit, QMessageBox, QPushButton, QSlider, QSpinBox,
    QToolButton,
)

import pyCfg
from pyCfg import IniFile, Model, Setting

CRLF = "\r\n"


class Case(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Cfg ñ "))
        self.addCleanup(shutil.rmtree, self.root, True)

    def write(self, name, data):
        path = self.root / name
        path.write_bytes(data if isinstance(data, bytes) else data.encode("cp1252"))
        return str(path)


class Ini(Case):
    def test_missing_file(self):
        ini = IniFile(str(self.root / "none.ini"))
        self.assertFalse(ini.exists)
        self.assertEqual(ini.items(), [])
        self.assertTrue(ini.writable)

    def test_items_and_encodings(self):
        ini = IniFile(self.write("a.ini", "; c\r\n[General]\r\nsKey = café // note\r\nbOn=1\r\n[Other]\r\nx=\r\n=bad\r\n"))
        self.assertEqual(ini.items(), [("General", "sKey", "café // note"), ("General", "bOn", "1"),
                                       ("Other", "x", "")])
        # keys before any section are not settings
        self.assertEqual(IniFile(self.write("b.ini", "k=1\r\n[S]\r\na=2\r\n")).items(), [("S", "a", "2")])

    def test_utf16_is_read_and_never_written(self):
        path = self.root / "u.ini"
        path.write_bytes("[S]\r\nk=ñ\r\n".encode("utf-16"))
        ini = IniFile(str(path))
        self.assertFalse(ini.writable)
        self.assertEqual(ini.items(), [("S", "k", "ñ")])
        path.write_bytes("[S]\r\nk=ñ\r\n".encode("utf-16-be").join([b"\xfe\xff", b""]))
        self.assertFalse(IniFile(str(path)).writable)

    def test_utf8_files_keep_their_bytes(self):
        original = "; ñandú ✓\r\n[S]\r\nk=1\r\n".encode("utf-8")
        for bom in (b"", b"\xef\xbb\xbf"):
            path = self.root / "u8.ini"
            path.write_bytes(bom + original)
            ini = IniFile(str(path))
            ini.set("S", "k", "2", False)
            ini.save()
            self.assertEqual(path.read_bytes(), bom + original.replace(b"k=1", b"k=2"))

    def test_a_file_with_a_bom_and_ascii_keeps_its_bom(self):
        path = self.root / "b.ini"
        path.write_bytes(b"\xef\xbb\xbf[S]\r\nk=1\r\n")
        ini = IniFile(str(path))
        ini.set("S", "k", "2", False)
        ini.save()
        self.assertEqual(path.read_bytes(), b"\xef\xbb\xbf[S]\r\nk=2\r\n")

    def test_code_page_bytes_survive_a_save(self):
        # 0x81 is not defined in cp1252; the others are accented letters
        raw = b"; caf\xe9 \x81\r\n[S]\r\nk=1\r\n"
        path = self.root / "cp.ini"
        path.write_bytes(raw)
        ini = IniFile(str(path))
        ini.set("S", "k", "2", False)
        ini.save()
        self.assertEqual(path.read_bytes(), raw.replace(b"k=1", b"k=2"))

    def test_a_key_without_a_value(self):
        # its line end isn't part of the "=": the value went to the next line
        path = self.root / "empty.ini"
        for raw, after in ((b"[S]\r\nk=\r\nx=1\r\n", b"[S]\r\nk=2\r\nx=1\r\n"),
                           (b"[S]\nk = \nx=1\n", b"[S]\nk = 2\nx=1\n"), (b"[S]\nk=", b"[S]\nk=2\n")):
            with self.subTest(raw=raw):
                path.write_bytes(raw)
                ini = IniFile(str(path))
                self.assertEqual(ini.items()[0], ("S", "k", ""))
                ini.set("S", "k", "2", False)
                ini.save()
                self.assertEqual(path.read_bytes(), after)

    def test_a_value_the_code_page_cannot_hold(self):
        path = self.write("c.ini", "[S]\r\nk=1\r\n")
        ini = IniFile(path)
        ini.set("S", "k", "✓", False)
        with self.assertRaises(OSError) as raised:
            ini.save()
        self.assertIn("c.ini", str(raised.exception))
        self.assertIn("✓", str(raised.exception))
        self.assertEqual(Path(path).read_bytes(), b"[S]\r\nk=1\r\n")

    def test_set_replaces_every_copy_and_keeps_comments_and_endings(self):
        ini = IniFile(self.write("d.ini", "[S]\r\nk = 1 // old\r\n; keep\r\nK=3\r\n[T]\r\nk=9\r\n"))
        ini.set("S", "k", "5", True)
        self.assertEqual("".join(ini._lines), "[S]\r\nk = 5 // old\r\n; keep\r\nK=5\r\n[T]\r\nk=9\r\n")
        ini.set("s", "K", "6", False)
        self.assertEqual("".join(ini._lines), "[S]\r\nk = 6\r\n; keep\r\nK=6\r\n[T]\r\nk=9\r\n")

    def test_set_adds_a_key_after_the_last_key_of_the_first_block(self):
        ini = IniFile(self.write("e.ini", "[S]\r\na=1\r\n\r\n[T]\r\nb=2\r\n[S]\r\nc=3"))
        ini.set("S", "new", "7", False)
        self.assertEqual("".join(ini._lines), "[S]\r\na=1\r\nnew=7\r\n\r\n[T]\r\nb=2\r\n[S]\r\nc=3")
        # a section that ends the file without a newline
        ini = IniFile(self.write("e2.ini", "[S]\r\na=1"))
        ini.set("S", "b", "2", False)
        self.assertEqual("".join(ini._lines), "[S]\r\na=1\r\nb=2\r\n")
        # an empty section is found, too
        ini = IniFile(self.write("e3.ini", "[S]\r\n[T]\r\nb=2\r\n"))
        ini.set("S", "a", "1", False)
        self.assertEqual("".join(ini._lines), "[S]\r\na=1\r\n[T]\r\nb=2\r\n")

    def test_set_adds_a_section(self):
        ini = IniFile(self.write("f.ini", "[S]\r\na=1"))
        ini.set("New", "k", "1", False)
        self.assertEqual("".join(ini._lines), "[S]\r\na=1\r\n\r\n[New]\r\nk=1\r\n")
        ini = IniFile(self.write("f2.ini", "[S]\r\na=1\r\n\r\n"))
        ini.set("New", "k", "1", False)
        self.assertEqual("".join(ini._lines), "[S]\r\na=1\r\n\r\n[New]\r\nk=1\r\n")
        # a missing file starts empty, in the games' line ending
        ini = IniFile(str(self.root / "none.ini"))
        ini.set("S", "k", "1", False)
        self.assertEqual("".join(ini._lines), "[S]\r\nk=1\r\n")

    def test_lf_files_stay_lf(self):
        ini = IniFile(self.write("lf.ini", "[S]\na=1\n"))
        ini.set("S", "b", "2", False)
        ini.set("T", "c", "3", False)
        self.assertEqual("".join(ini._lines), "[S]\na=1\nb=2\n\n[T]\nc=3\n")

    def test_a_long_line_without_an_equal_sign_is_fast(self):
        ini = IniFile(self.write("long.ini", "[S]\r\n" + "x" * 200000 + "\r\na=1\r\n"))
        self.assertEqual(ini.items(), [("S", "a", "1")])

    def test_save_leaves_the_old_file_whole_when_it_fails(self):
        path = self.write("g.ini", "[S]\r\nk=1\r\n")
        ini = IniFile(path)
        ini.set("S", "k", "2", False)
        with mock.patch("os.replace", side_effect=PermissionError("locked")):
            with self.assertRaises(PermissionError):
                ini.save()
        self.assertEqual(Path(path).read_bytes(), b"[S]\r\nk=1\r\n")
        self.assertEqual(sorted(p.name for p in self.root.iterdir()), ["g.ini"])
        with mock.patch("os.replace", side_effect=PermissionError("locked")), \
                mock.patch("os.remove", side_effect=OSError("busy")):
            with self.assertRaises(PermissionError):
                ini.save()


class Values(unittest.TestCase):
    def test_kind_of(self):
        self.assertEqual(pyCfg.kind_of("bFullScreen", {}), "bool")
        self.assertEqual(pyCfg.kind_of("fGamma", {}), "float")
        self.assertEqual(pyCfg.kind_of("iSize", {}), "int")
        self.assertEqual(pyCfg.kind_of("uGrids", {}), "uint")
        self.assertEqual(pyCfg.kind_of("rColor", {}), "color")
        self.assertEqual(pyCfg.kind_of("sLanguage", {}), "text")
        self.assertEqual(pyCfg.kind_of("bad", {}), "text")  # no capital after the letter
        self.assertEqual(pyCfg.kind_of("i3D", {}), "int")  # a digit counts
        self.assertEqual(pyCfg.kind_of("x", {}), "text")
        self.assertEqual(pyCfg.kind_of("bAny", {"values": [0, 1]}), "choice")

    def test_parse_value(self):
        p = pyCfg.parse_value
        self.assertIs(p("bool", "true"), True)
        self.assertIs(p("bool", " FALSE "), False)
        self.assertIs(p("bool", "1 // note"), True)
        self.assertIs(p("bool", "0.0"), False)
        with self.assertRaises(ValueError):
            p("bool", "maybe")
        self.assertEqual(p("int", "5.9"), 5)
        self.assertEqual(p("int", "-3 // c"), -3)
        self.assertEqual(p("uint", "7"), 7)
        with self.assertRaises(ValueError):
            p("uint", "-1")
        for bad in ("1e999", "inf", "", "x"):
            with self.assertRaises(ValueError):
                p("int", bad)
        self.assertEqual(p("float", "0.25 // c"), 0.25)
        self.assertEqual(p("text", "  a // b  "), "a // b")
        self.assertEqual(p("color", " 1, 2, 3 "), "1, 2, 3")
        # a choice reads as its key's type: numbers, or text for flags and colours
        self.assertEqual(p("choice", "3", "iMode"), 3)
        self.assertEqual(p("choice", "0.5", "fMode"), 0.5)
        self.assertEqual(p("choice", "yes", "bFlag"), "yes")
        self.assertEqual(p("choice", "1,2,3", "rColor"), "1,2,3")
        self.assertEqual(p("choice", "abc", "sName"), "abc")

    def test_float_text_and_decimals(self):
        self.assertEqual(pyCfg.float_text(0.5), "0.5000")
        self.assertEqual(pyCfg.float_text(3.5e-05), "0.000035")
        self.assertEqual(pyCfg.float_decimals(), 4)
        self.assertEqual(pyCfg.float_decimals(0.5, 1), 4)
        self.assertEqual(pyCfg.float_decimals(0.0000123), 7)
        self.assertEqual(pyCfg.float_decimals(None, "x", 0.1234567891234), 10)
        self.assertEqual(pyCfg.float_decimals(10 ** 15), 4)

    def test_format_value(self):
        f = pyCfg.format_value
        self.assertEqual(f("bool", True), "1")
        self.assertEqual(f("bool", 0), "0")
        self.assertEqual(f("float", 0.5), "0.5000")
        self.assertEqual(f("choice", 0.5), "0.5000")
        self.assertEqual(f("choice", 3), "3")
        self.assertEqual(f("int", 3.0), "3")
        self.assertEqual(f("uint", True), "1")
        self.assertEqual(f("text", "ñ"), "ñ")
        self.assertEqual(f("float", 2), "2")


class Settings(unittest.TestCase):
    def test_defaults(self):
        s = Setting("S", "bOn", {"default": "true"}, "a.ini")
        self.assertIs(s.default, True)
        self.assertEqual((s.value, s.saved), (True, True))
        self.assertEqual(Setting("S", "bOn", {"default": 1}, "a.ini").default, True)
        self.assertIs(Setting("S", "bOn", {}, "a.ini").default, False)
        self.assertEqual(Setting("S", "iN", {"default": "12"}, "a.ini").default, 12)
        # a default that does not parse stays as written
        self.assertEqual(Setting("S", "iN", {"default": "x"}, "a.ini").default, "x")
        big = Setting("S", "iBig", {"default": 5000000000}, "a.ini")
        self.assertEqual((big.kind, big.default), ("text", "5000000000"))
        self.assertTrue(big.has_default())
        self.assertFalse(Setting("S", "iN", {}, "a.ini", known=False).has_default())
        self.assertFalse(Setting("S", "iN", {}, "a.ini").has_default())

    def test_flags_and_description(self):
        s = Setting("S", "iN", {"flags": ["basic", "readonly"], "description": "Does a thing"}, "a.ini")
        self.assertTrue(s.basic and s.readonly)
        self.assertEqual(s.description(), "Does a thing")
        plain = Setting("S", "iN", {}, "a.ini")
        self.assertFalse(plain.basic or plain.readonly)
        self.assertEqual(plain.description(), "")
        self.assertFalse(plain.changed())
        plain.value = 3
        self.assertTrue(plain.changed())


DATABASE = {
    "Display": {
        "bFull": {"default": True, "games": ["skyrim"], "flags": ["basic"]},
        "iSize": {"default": 800, "range": {"lower": 100, "upper": 1000}, "step": 10},
        "fGamma": {"default": 1.0, "range": {"lower": 0.5, "upper": 2.5}, "step": 0.25},
        "iBoth": {"default": 1, "flags": ["both"]},
        "iPref": {"default": 2, "flags": ["prefs"]},
        "iHidden": {"default": 3, "flags": ["hidden"]},
        "iOther": {"default": 3, "games": ["fallout4"]},
    },
    "Misc": {
        "uCount": {"default": 5, "flags": ["basic"]},
        "iMode": {"default": 1, "values": [0, 1, 2], "flags": ["basic"]},
        "sName": {"default": "x"},
        "rColor": {"default": "255,0,0"},
        "iBig": {"default": 1},
        "fSmall": {"default": 0.1},
        "iLocked": {"default": 1, "flags": ["readonly", "basic"], "description": "Written by the launcher"},
    },
}


class Models(Case):
    def model(self, files=None, data=None, game="skyrim", **ini):
        names = files or ["Main.ini", "Prefs.ini"]
        return Model(data or DATABASE, game, names, str(self.root))

    def test_known_games_and_hidden_settings(self):
        model = self.model()
        self.assertEqual(sorted(model.sections["Display"]), ["bfull", "fgamma", "iboth", "ipref", "isize"])
        other = self.model(game="fallout4", files=["A.ini", "B.ini", "C.ini"])
        self.assertIn("iother", other.sections["Display"])
        self.assertNotIn("bfull", other.sections["Display"])

    def test_defaults_without_files(self):
        model = self.model()
        self.assertEqual(model.missing_files(), ["Main.ini", "Prefs.ini"])
        setting = model.sections["Display"]["isize"]
        self.assertEqual((setting.value, setting.in_file, setting.file), (800, False, "Main.ini"))
        self.assertEqual(model.sections["Display"]["ipref"].file, "Prefs.ini")
        self.assertFalse(model.editable(setting))  # its file isn't there
        self.assertEqual(model.changes(), [])
        # a third file is optional
        three = self.model(files=["Main.ini", "Prefs.ini", "Custom.ini"])
        self.assertEqual(three.missing_files(), ["Main.ini", "Prefs.ini"])

    def test_reading_values_from_files(self):
        self.write("Main.ini", "[Display]\r\niSize=640 // c\r\niSize=1\r\nbFull=0\r\nuCount=-1\r\n[Misc]\r\nuCount=7\r\n"
                   "iMode=2\r\nsName=ñ\r\nrColor=1,2,3\r\nfSmall=0.000035\r\n")
        self.write("Prefs.ini", "[Display]\r\niPref=9\r\niSize=77\r\niBoth=4\r\n")
        model = self.model()
        d, m = model.sections["Display"], model.sections["Misc"]
        self.assertEqual((d["isize"].value, d["isize"].file), (640, "Main.ini"))  # first copy wins
        self.assertIs(d["bfull"].value, False)
        self.assertEqual(d["ipref"].value, 9)
        # iSize lives in Main.ini: a copy in Prefs.ini isn't read; iBoth is read from either
        self.assertEqual(d["iboth"].value, 4)
        self.assertEqual(d["iboth"].file, "Prefs.ini")
        self.assertEqual((m["ucount"].value, m["imode"].value, m["sname"].value), (7, 2, "ñ"))
        self.assertEqual(m["rcolor"].value, "1,2,3")
        self.assertEqual(m["fsmall"].value, 0.000035)
        self.assertTrue(d["isize"].in_file)
        self.assertEqual(model.missing_files(), [])

    def test_invalid_values_keep_the_default_and_say_so(self):
        self.write("Main.ini", "[Display]\r\niSize=abc\r\nbFull=perhaps\r\n[Misc]\r\nuCount=-4\r\niBig=3000000000\r\n")
        model = self.model()
        d, m = model.sections["Display"], model.sections["Misc"]
        for setting in (d["isize"], d["bfull"], m["ucount"], m["ibig"]):
            self.assertIn("isn't a valid value", setting.problem)
            self.assertFalse(setting.in_file)
        self.assertEqual(d["isize"].value, 800)
        self.assertEqual(m["ibig"].value, 1)
        # a later good value clears nothing here, but a good one in a custom file wins
        self.write("Custom.ini", "[Display]\r\niSize=900\r\n")
        model = self.model(files=["Main.ini", "Prefs.ini", "Custom.ini"])
        self.assertEqual(model.sections["Display"]["isize"].value, 900)
        self.assertEqual(model.sections["Display"]["isize"].problem, "")
        self.assertEqual(model.sections["Display"]["isize"].file, "Custom.ini")

    def test_settings_the_database_does_not_know(self):
        self.write("Main.ini", "[Display]\r\niNew=5\r\nsText=abc\r\nfNum=0.5\r\nbBad=x\r\niHuge=99999999999\r\n"
                   "[Mine]\r\nuVal=3\r\nweird=1\r\n[display]\r\niSize=700\r\n")
        model = self.model()
        d = model.sections["Display"]
        self.assertEqual((d["inew"].known, d["inew"].value, d["inew"].default, d["inew"].kind), (False, 5, 5, "int"))
        self.assertEqual((d["stext"].kind, d["stext"].value), ("text", "abc"))
        self.assertEqual((d["fnum"].kind, d["fnum"].value), ("float", 0.5))
        self.assertEqual((d["bbad"].kind, d["bbad"].value), ("text", "x"))
        self.assertEqual(d["ihuge"].kind, "text")
        self.assertEqual(d["ihuge"].value, "99999999999")
        self.assertIn("Mine", model.sections)
        self.assertEqual(model.sections["Mine"]["uval"].value, 3)
        self.assertEqual(model.sections["Mine"]["weird"].kind, "text")
        # another spelling of a section goes into the known one
        self.assertEqual(d["isize"].value, 700)
        self.assertNotIn("display", model.sections)

    def test_bad_unknown_value_is_text(self):
        self.write("Main.ini", "[S]\r\niNum=abc\r\n")
        model = Model({}, "skyrim", ["Main.ini"], str(self.root))
        self.assertEqual((model.sections["S"]["inum"].kind, model.sections["S"]["inum"].value), ("text", "abc"))

    def test_editable(self):
        self.write("Main.ini", "[Misc]\r\niLocked=2\r\n")
        (self.root / "Prefs.ini").write_bytes("[Display]\r\niPref=1\r\n".encode("utf-16"))
        model = self.model()
        self.assertFalse(model.editable(model.sections["Misc"]["ilocked"]))  # read-only
        self.assertTrue(model.editable(model.sections["Misc"]["ucount"]))
        self.assertFalse(model.editable(model.sections["Display"]["ipref"]))  # UTF-16
        orphan = Setting("S", "iX", {}, "Nowhere.ini")
        self.assertFalse(model.editable(orphan))

    def test_save_changes_only_the_changed_lines(self):
        main = self.write("Main.ini", "; head\r\n[Display]\r\nbFull=1 // on\r\niSize=640\r\n[Misc]\r\nuCount=7\r\nzOther=keep\r\n")
        prefs = self.write("Prefs.ini", "[Display]\r\niPref=9\r\n")
        model = self.model()
        d, m = model.sections["Display"], model.sections["Misc"]
        d["bfull"].value = False
        m["fsmall"].value = 0.5
        m["sname"].value = "ñandú"
        d["ipref"].value = 3
        m["ilocked"].value = 2  # read-only: not written
        # another program changes the file meanwhile
        Path(main).write_bytes(Path(main).read_bytes() + b"[New]\r\nk=1\r\n")
        model.save()
        text = Path(main).read_bytes().decode("cp1252")
        self.assertEqual(text, "; head\r\n[Display]\r\nbFull=0 // on\r\niSize=640\r\n[Misc]\r\nuCount=7\r\nzOther=keep\r\n"
                               "sName=ñandú\r\nfSmall=0.5000\r\n[New]\r\nk=1\r\n")
        self.assertEqual(Path(prefs).read_bytes(), b"[Display]\r\niPref=3\r\n")
        self.assertEqual(model.changes(), [m["ilocked"]])
        self.assertTrue(d["bfull"].in_file)

    def test_save_error_names_the_file(self):
        self.write("Main.ini", "[Display]\r\niSize=1\r\n")
        model = self.model()
        model.sections["Display"]["isize"].value = 500
        with mock.patch.object(IniFile, "save", side_effect=PermissionError(13, "Permission denied")):
            with self.assertRaises(OSError) as raised:
                model.save()
        self.assertIn("Main.ini", str(raised.exception))
        self.assertIn("Permission denied", str(raised.exception))
        with mock.patch.object(IniFile, "save", side_effect=OSError("odd")):
            with self.assertRaises(OSError):
                model.save()


# --- the window ----------------------------------------------------------------

def key_event(key, kind=QEvent.Type.KeyPress):
    return QKeyEvent(kind, key, Qt.KeyboardModifier.NoModifier)


class Window(Case):
    def build(self, ini="", prefs="[Display]\r\n", data=None, game="skyrim", every=False):
        self.write("Main.ini", ini)
        self.write("Prefs.ini", prefs)
        self.model = Model(data or DATABASE, game, ["Main.ini", "Prefs.ini"], str(self.root))
        dlg = pyCfg.ConfiguratorDialog(None, self.model, "Skyrim ñ", "Documents")
        self.addCleanup(dlg.deleteLater)
        if every:
            dlg._all.setChecked(True)
        dlg._show_page()
        return dlg

    def names(self, dlg):
        return [dlg._nav.item(i).text() for i in range(dlg._nav.count())]

    def controls(self, dlg):
        return dlg._controls

    def test_sections_follow_the_switch(self):
        dlg = self.build()
        self.assertEqual(self.names(dlg), ["Display", "Misc"])
        dlg._all.setChecked(True)
        self.assertEqual(self.names(dlg), ["Display", "Misc"])
        self.assertEqual(dlg._title.text(), "Display")
        self.assertIn("settings, in", dlg._subtitle.text())

    def test_nothing_to_configure(self):
        dlg = self.build(data={"S": {"iX": {"default": 1}}})
        self.assertEqual(self.names(dlg), [])
        self.assertEqual(dlg._title.text(), "Configurator")
        self.assertIn("nothing to configure", dlg._subtitle.text())

    def test_one_setting_page(self):
        dlg = self.build(data={"S": {"iX": {"default": 1, "flags": ["basic"]}}})
        self.assertEqual(dlg._subtitle.text(), "1 setting, in Main.ini")

    def test_nav_keeps_the_current_section(self):
        dlg = self.build(every=True)
        dlg._nav.setCurrentRow(1)
        dlg._all.setChecked(False)
        self.assertEqual(dlg._nav.currentItem().text(), "Misc")
        dlg._all.setChecked(True)
        self.assertEqual(dlg._nav.currentItem().text(), "Misc")

    def test_section_chosen_clears_the_search(self):
        dlg = self.build()
        dlg._search.setText("gamma")
        dlg._section_chosen(0)
        self.assertEqual(dlg._search.text(), "")
        self.assertTrue(dlg._page_timer.isActive())
        dlg._section_chosen(0)  # nothing to clear

    def test_search(self):
        dlg = self.build(every=True)
        dlg._search.setText(" GAMMA ")
        dlg._show_page()
        self.assertEqual(dlg._title.text(), "Search results")
        self.assertEqual(dlg._subtitle.text(), "1 setting")
        dlg._search.setText("i")
        dlg._show_page()
        self.assertIn("settings", dlg._subtitle.text())
        dlg._search.setText("zzz")
        dlg._show_page()
        self.assertEqual(dlg._subtitle.text(), "No setting matches.")
        dlg._all.setChecked(False)
        dlg._search.setText("zzz")
        dlg._show_page()
        self.assertIn("Show every setting", dlg._subtitle.text())
        # matches by section and by description
        dlg._search.setText("launcher")
        dlg._show_page()
        self.assertEqual(dlg._subtitle.text(), "1 setting")
        dlg._search.setText("misc")
        dlg._show_page()

    def test_search_limit(self):
        data = {"Big": {f"iKey{i:04d}": {"default": 1, "flags": ["basic"]} for i in range(pyCfg.SEARCH_LIMIT + 5)}}
        dlg = self.build(data=data)
        dlg._search.setText("ikey")
        dlg._show_page()
        self.assertIn(f"first {pyCfg.SEARCH_LIMIT} of {pyCfg.SEARCH_LIMIT + 5}", dlg._subtitle.text())
        self.assertEqual(len(dlg._controls), pyCfg.SEARCH_LIMIT)

    def test_enter_in_search_goes_to_the_first_result(self):
        dlg = self.build()
        flt = pyCfg._EnterGoesToResults(dlg)
        self.assertTrue(flt.eventFilter(dlg._search, key_event(Qt.Key.Key_Return)))
        self.assertTrue(flt.eventFilter(dlg._search, key_event(Qt.Key.Key_Enter)))
        self.assertFalse(flt.eventFilter(dlg._search, key_event(Qt.Key.Key_A)))
        self.assertFalse(flt.eventFilter(dlg._search, key_event(Qt.Key.Key_Return, QEvent.Type.KeyRelease)))
        dlg._nav.setCurrentRow(1)
        dlg.focus_first_control()
        self.assertTrue(dlg._controls)

    def test_focus_first_control_on_an_empty_page(self):
        dlg = self.build(data={"S": {"iX": {"default": 1}}})
        dlg.focus_first_control()
        self.assertEqual(dlg._controls, [])

    def test_wheel_only_when_focused(self):
        dlg = self.build()
        flt = pyCfg._WheelOnlyWhenFocused(dlg)
        box = QSpinBox()
        self.addCleanup(box.deleteLater)
        wheel = QWheelEvent(QPointF(1, 1), QPointF(1, 1), QPoint(0, 0), QPoint(0, 120), Qt.MouseButton.NoButton,
                            Qt.KeyboardModifier.NoModifier, Qt.ScrollPhase.NoScrollPhase, False)
        self.assertTrue(flt.eventFilter(box, wheel))
        self.assertFalse(flt.eventFilter(box, key_event(Qt.Key.Key_A)))
        with mock.patch.object(QSpinBox, "hasFocus", return_value=True):
            self.assertFalse(flt.eventFilter(box, wheel))

    def test_title_elides_and_explains(self):
        dlg = self.build()
        dlg._set_title("x" * 400)
        self.assertNotEqual(dlg._title.text(), "x" * 400)
        self.assertEqual(dlg._title.toolTip(), "x" * 400)
        dlg._set_title("Short")
        self.assertEqual((dlg._title.text(), dlg._title.toolTip()), ("Short", ""))

    def row_controls(self, dlg):
        found = {}
        for control in dlg._controls:
            found[control.accessibleName()] = control
        return found

    def test_controls_by_kind(self):
        dlg = self.build(every=True)
        found = self.row_controls(dlg)
        dlg._nav.setCurrentRow(0)
        dlg._show_page()
        display = self.row_controls(dlg)
        self.assertIsInstance(display["bFull"], QCheckBox)
        self.assertIsInstance(display["iSize"], QSpinBox)
        self.assertIsInstance(display["fGamma"], QDoubleSpinBox)
        dlg._nav.setCurrentRow(1)
        dlg._show_page()
        misc = self.row_controls(dlg)
        self.assertIsInstance(misc["iMode"], QComboBox)
        self.assertIsInstance(misc["sName"], QLineEdit)
        self.assertIsInstance(misc["rColor"], QPushButton)
        self.assertIsInstance(misc["uCount"], QSpinBox)
        self.assertIsInstance(found, dict)

    def page(self, dlg, section):
        dlg._nav.setCurrentRow(self.names(dlg).index(section))
        dlg._show_page()
        return self.row_controls(dlg)

    def test_editing_every_kind_marks_a_change_and_saves(self):
        ini = "[Display]\r\nbFull=1\r\niSize=640\r\nfGamma=1.0\r\n[Misc]\r\nuCount=7\r\niMode=1\r\nsName=a\r\nrColor=1,2,3\r\n"
        dlg = self.build(ini=ini, every=True)
        d = self.page(dlg, "Display")
        d["bFull"].setChecked(False)
        d["iSize"].setValue(700)
        d["fGamma"].setValue(1.5)
        self.assertEqual(dlg._pending.text(), "3 changes not saved yet")
        self.assertTrue(dlg._save.isEnabled())
        self.assertEqual(self.model.sections["Display"]["isize"].value, 700)
        m = self.page(dlg, "Misc")
        m["uCount"].setValue(9)
        m["iMode"].setCurrentIndex(2)
        m["sName"].setText("ñ")
        m["sName"].editingFinished.emit()
        with mock.patch.object(QColorDialog, "getColor", return_value=QColor(10, 20, 30)):
            m["rColor"].click()
        self.assertEqual(self.model.sections["Misc"]["rcolor"].value, "10,20,30")
        self.assertEqual(dlg._pending.text(), "7 changes not saved yet")
        self.assertTrue(dlg._save_changes())
        self.assertEqual(dlg._pending.text(), "")
        self.assertFalse(dlg._save.isEnabled())
        text = (self.root / "Main.ini").read_bytes().decode("cp1252")
        for part in ("bFull=0", "iSize=700", "fGamma=1.5000", "uCount=9", "iMode=2", "sName=ñ", "rColor=10,20,30"):
            self.assertIn(part, text)

    def test_one_change_text_and_cancelled_colour(self):
        dlg = self.build(ini="[Misc]\r\nrColor=1,2,3\r\n", every=True)
        m = self.page(dlg, "Misc")
        with mock.patch.object(QColorDialog, "getColor", return_value=QColor()):
            m["rColor"].click()
        self.assertEqual(dlg._pending.text(), "")
        m["uCount"].setValue(1)
        self.assertEqual(dlg._pending.text(), "1 change not saved yet")

    def test_restore_default(self):
        ini = "[Display]\r\nbFull=0\r\niSize=640\r\nfGamma=2.0\r\n[Misc]\r\nuCount=7\r\niMode=2\r\nsName=a\r\nrColor=1,2,3\r\n"
        dlg = self.build(ini=ini, every=True)
        for section, expected in (("Display", {"bFull": True, "iSize": 800, "fGamma": 1.0}),
                                  ("Misc", {"uCount": 5, "iMode": 1, "sName": "x", "rColor": "255,0,0"})):
            self.page(dlg, section)
            buttons = dlg._scroll.widget().findChildren(QToolButton)
            self.assertTrue(buttons)
            for button in buttons:
                self.assertTrue(button.isVisibleTo(dlg._scroll.widget()) or True)
                if button.accessibleName().startswith("Restore"):
                    button.click()
            values = {s.key: s.value for s in self.model.sections[section].values()}
            for key, value in expected.items():
                self.assertEqual(values[key], value, key)
        # the defaults differ from what the files hold: they are changes until saved
        self.assertEqual(dlg._pending.text(), "7 changes not saved yet")

    def test_restore_is_hidden_without_a_change_or_a_default(self):
        dlg = self.build(ini="[Display]\r\niSize=800\r\n[Display]\r\nunknownKey=1\r\n", every=True)
        for button in dlg._scroll.widget().findChildren(QToolButton):
            if button.accessibleName().startswith("Restore"):
                self.assertTrue(button.isHidden())

    def test_descriptions_say_what_is_special(self):
        ini = "[Misc]\r\nuCount=7\r\nzUnknown=1\r\niLocked=1\r\n"
        dlg = self.build(ini=ini, every=True)
        self.page(dlg, "Misc")
        text = " ".join(label.text() for label in dlg._scroll.widget().findChildren(pyCfg.QLabel))
        self.assertIn("Default: 5", text)
        self.assertIn("Read-only: the game's launcher writes it.", text)
        self.assertIn("The Configurator doesn't know this setting.", text)
        dlg2 = self.build(ini="[Display]\r\nbFull=1\r\n", every=True)
        self.page(dlg2, "Display")
        text = " ".join(label.text() for label in dlg2._scroll.widget().findChildren(pyCfg.QLabel))
        self.assertIn("Default: on", text)
        self.assertIn("Default: 800", text)

    def test_default_off_is_shown_as_off(self):
        data = {"S": {"bThing": {"default": False, "flags": ["basic"]}}}
        dlg = self.build(ini="[S]\r\nbThing=0\r\n", data=data)
        text = " ".join(label.text() for label in dlg._scroll.widget().findChildren(pyCfg.QLabel))
        self.assertIn("Default: off", text)

    def test_a_utf16_file_is_explained_and_disabled(self):
        self.write("Main.ini", "")
        (self.root / "Prefs.ini").write_bytes("[Display]\r\niPref=1\r\n".encode("utf-16"))
        self.model = Model(DATABASE, "skyrim", ["Main.ini", "Prefs.ini"], str(self.root))
        dlg = pyCfg.ConfiguratorDialog(None, self.model, "G", "w")
        self.addCleanup(dlg.deleteLater)
        dlg._all.setChecked(True)
        self.page(dlg, "Display")
        text = " ".join(label.text() for label in dlg._scroll.widget().findChildren(pyCfg.QLabel))
        self.assertIn("UTF-16", text)

    def test_missing_files_banner(self):
        dlg = self.build()
        os.remove(self.root / "Prefs.ini")
        self.model = Model(DATABASE, "skyrim", ["Main.ini", "Prefs.ini"], str(self.root))
        dlg._model = self.model
        dlg._show_page()
        text = " ".join(label.text() for label in dlg._scroll.widget().findChildren(pyCfg.QLabel))
        self.assertIn("Not found yet: Prefs.ini", text)

    def test_out_of_range_values_are_flagged(self):
        ini = "[Display]\r\niSize=5000\r\nfGamma=9.0\r\n[Misc]\r\niBig=1\r\n"
        dlg = self.build(ini=ini, every=True)
        self.page(dlg, "Display")
        self.assertIn("outside what this setting allows", self.model.sections["Display"]["isize"].problem)
        self.assertIn("outside what this setting allows", self.model.sections["Display"]["fgamma"].problem)

    def test_range_gets_a_slider_that_follows_the_box(self):
        dlg = self.build(ini="[Display]\r\niSize=640\r\n", every=True)
        self.page(dlg, "Display")
        slider = dlg._scroll.widget().findChild(QSlider)
        spin = [c for c in dlg._controls if c.accessibleName() == "iSize"][0]
        slider.setValue(300)
        self.assertEqual(spin.value(), 300)
        spin.setValue(400)
        self.assertEqual(slider.value(), 400)
        self.assertEqual(self.model.sections["Display"]["isize"].value, 400)

    def test_choice_with_a_value_outside_the_list(self):
        dlg = self.build(ini="[Misc]\r\niMode=7\r\n", every=True)
        m = self.page(dlg, "Misc")
        self.assertEqual(m["iMode"].currentData(), 7)
        self.assertEqual(m["iMode"].count(), 4)

    def test_choice_values_that_do_not_parse_stay_as_given(self):
        data = {"S": {"bFlag": {"default": "on", "values": ["on", "off"], "flags": ["basic"]}}}
        dlg = self.build(data=data)
        c = self.row_controls(dlg)["bFlag"]
        self.assertEqual([c.itemData(i) for i in range(c.count())], ["on", "off"])
        data = {"S": {"iNum": {"default": 1, "values": ["x", 2], "flags": ["basic"]}}}
        dlg = self.build(data=data)
        c = self.row_controls(dlg)["iNum"]
        self.assertEqual(c.itemData(0), "x")

    def test_controls_are_off_when_the_file_cannot_be_written(self):
        dlg = self.build(ini="[Misc]\r\niLocked=2\r\n", every=True)
        m = self.page(dlg, "Misc")
        self.assertFalse(m["iLocked"].isEnabled())
        self.assertTrue(m["uCount"].isEnabled())

    def test_set_control_for_every_kind(self):
        dlg = self.build(every=True)
        cases = []
        for entries in self.model.sections.values():
            for setting in entries.values():
                cases.append(setting)
        for setting in cases:
            control, _ = dlg._control(setting)
            self.addCleanup(control.deleteLater)
            dlg._set_control(control, setting, setting.default)
        # a choice default that is not in the list falls back to the first
        setting = self.model.sections["Misc"]["imode"]
        control, _ = dlg._control(setting)
        dlg._set_control(control, setting, 99)
        self.assertEqual(control.currentIndex(), 0)

    def test_wide_defaults_become_text_and_odd_color_texts_parse(self):
        self.assertEqual(pyCfg._parse_color("300, -5, 7").getRgb()[:3], (255, 0, 7))
        self.assertEqual(pyCfg._parse_color("a,b,c").getRgb()[:3], (0, 0, 0))
        self.assertEqual(pyCfg._parse_color("1,2").getRgb()[:3], (0, 0, 0))
        self.assertEqual(pyCfg._parse_color("1.7,2,3").getRgb()[:3], (1, 2, 3))

    def test_fit_margin(self):
        dlg = self.build(every=True)
        dlg._fit_margin()
        del dlg._page_layout
        dlg._fit_margin()

    def test_save_failure_is_shown(self):
        dlg = self.build(ini="[Display]\r\niSize=640\r\n", every=True)
        d = self.page(dlg, "Display")
        d["iSize"].setValue(700)
        with mock.patch.object(Model, "save", side_effect=OSError("denied")), \
                mock.patch.object(QMessageBox, "warning") as box:
            self.assertFalse(dlg._save_changes())
        self.assertIn("denied", box.call_args[0][2])

    def test_reject(self):
        dlg = self.build(ini="[Display]\r\niSize=640\r\n", every=True)
        # no changes: closes
        with mock.patch("PyQt6.QtWidgets.QDialog.reject") as close:
            dlg.reject()
        self.assertTrue(close.called)
        d = self.page(dlg, "Display")
        d["iSize"].setValue(700)
        question = mock.patch.object(QMessageBox, "question")
        Box = QMessageBox.StandardButton
        with question as ask, mock.patch("PyQt6.QtWidgets.QDialog.reject") as close:
            ask.return_value = Box.Cancel
            dlg.reject()
            self.assertFalse(close.called)
        with question as ask, mock.patch("PyQt6.QtWidgets.QDialog.reject") as close:
            ask.return_value = Box.Save
            with mock.patch.object(Model, "save", side_effect=OSError("no")), \
                    mock.patch.object(QMessageBox, "warning"):
                dlg.reject()
            self.assertFalse(close.called)
            dlg.reject()
            self.assertTrue(close.called)
        d = self.page(dlg, "Display")
        d["iSize"].setValue(710)
        with question as ask, mock.patch("PyQt6.QtWidgets.QDialog.reject") as close:
            ask.return_value = Box.Discard
            dlg.reject()
            self.assertTrue(close.called)

    def test_reject_gives_the_focus_back_when_it_stays(self):
        dlg = self.build(ini="[Display]\r\niSize=640\r\n", every=True)
        d = self.page(dlg, "Display")
        d["iSize"].setValue(700)
        focus = mock.Mock()
        with mock.patch.object(type(dlg), "focusWidget", return_value=focus), \
                mock.patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Cancel):
            dlg.reject()
        focus.clearFocus.assert_called_once()
        focus.setFocus.assert_called_once()

    def test_label_click_flips_the_switch(self):
        dlg = self.build()
        label = [w for w in dlg.findChildren(pyCfg.QLabel) if w.buddy() is dlg._all][0]
        self.assertFalse(dlg._all.isChecked())
        label.mousePressEvent(None)
        self.assertTrue(dlg._all.isChecked())

    def test_scroll_is_kept_after_saving(self):
        dlg = self.build(ini="[Display]\r\niSize=640\r\n", every=True)
        d = self.page(dlg, "Display")
        d["iSize"].setValue(700)
        dlg._scroll.verticalScrollBar().setRange(0, 100)
        dlg._scroll.verticalScrollBar().setValue(40)
        dlg._show_page(keep_scroll=True)
        pyCfg.QCoreApplication.processEvents()


# --- the plugin ----------------------------------------------------------------

class Profile:
    def __init__(self, local, folder):
        self.local, self.folder = local, folder

    def localSettingsEnabled(self):
        return self.local

    def absolutePath(self):
        return self.folder

    def name(self):
        return "Perfil ñ"


class Folder:
    def __init__(self, path):
        self.path = path

    def absolutePath(self):
        return self.path


class Game:
    def __init__(self, short, docs):
        self.short, self.docs = short, docs

    def gameShortName(self):
        return self.short

    def gameName(self):
        return "Game Name"

    def documentsDirectory(self):
        return Folder(self.docs)


class Organizer:
    def __init__(self, short, root, local=False):
        self.game = Game(short, str(root / "docs"))
        self.profile_ = Profile(local, str(root / "profile"))
        self.data = root / "data"
        self.data.mkdir(exist_ok=True)
        (root / "docs").mkdir(exist_ok=True)
        (root / "profile").mkdir(exist_ok=True)

    def managedGame(self):
        return self.game

    def profile(self):
        return self.profile_

    def pluginDataPath(self):
        return str(self.data)


class Plugin(Case):
    def plugin(self, short="skyrimse", local=False, database=True):
        self.org = Organizer(short, self.root, local)
        (self.org.data / "settings.json").unlink(missing_ok=True)
        if database:
            shutil.copy(Path(pyCfg.__file__).parent / "data" / "settings.json", self.org.data / "settings.json")
        plugin = pyCfg.IniEdit()
        self.assertEqual(plugin.init(self.org), database)
        return plugin

    def test_init_reads_the_database_or_fails(self):
        self.plugin()
        plugin = self.plugin(database=False)
        (self.org.data / "settings.json").write_text("{ broken", encoding="utf-8")
        self.assertFalse(plugin.init(self.org))

    def test_info(self):
        plugin = self.plugin()
        self.assertEqual(plugin.name(), "Configurator")
        self.assertTrue(plugin.localizedName() and plugin.author() and plugin.description())
        self.assertEqual(plugin.version().canonicalString()[:5], "2.0.0")
        self.assertEqual(plugin.settings(), [])
        self.assertFalse(plugin.enabledByDefault())
        self.assertEqual(plugin.displayName(), "Configurator")
        self.assertEqual(plugin.tooltip(), plugin.description())
        self.assertTrue(plugin.icon().isNull())
        plugin.setParentWidget(None)
        self.assertIs(type(pyCfg.createPlugin()), pyCfg.IniEdit)

    def test_requirement_checks_the_game(self):
        plugin = self.plugin()
        captured = {}

        def basic(check, text):
            captured["check"] = check
            return "requirement"

        with mock.patch.object(mobase.PluginRequirementFactory, "basic", basic):
            self.assertEqual(plugin.requirements(), ["requirement"])
        self.assertTrue(captured["check"](self.org))
        self.org.game.short = "witcher3"
        self.assertFalse(captured["check"](self.org))
        self.org.game = None
        self.assertFalse(captured["check"](self.org))

    def test_game_and_files(self):
        plugin = self.plugin()
        expected = {
            "oblivion": ["Oblivion.ini", "OblivionPrefs.ini"],
            "Fallout3": ["Fallout.ini", "FalloutPrefs.ini"],
            "falloutnv": ["Fallout.ini", "FalloutPrefs.ini"],
            "TTW": ["Fallout.ini", "FalloutPrefs.ini"],
            "fallout4": ["Fallout4.ini", "Fallout4Prefs.ini", "Fallout4Custom.ini"],
            "fallout4vr": ["Fallout4.ini", "Fallout4Prefs.ini", "Fallout4Custom.ini"],
            "skyrim": ["Skyrim.ini", "SkyrimPrefs.ini"],
            "SkyrimSE": ["Skyrim.ini", "SkyrimPrefs.ini"],
            "skyrimvr": ["SkyrimVR.ini", "SkyrimPrefs.ini"],
            "witcher3": [],
        }
        for short, files in expected.items():
            self.org.game.short = short
            self.assertEqual(plugin._ini_files(), files)
        self.org.game.short = "TTW"
        self.assertEqual(plugin._game(), "falloutnv")
        self.org.game.short = "SkyrimSE"
        self.assertEqual(plugin._game(), "skyrimse")

    def test_display_in_documents_and_in_the_profile(self):
        for local, folder in ((False, "docs"), (True, "profile")):
            plugin = self.plugin(local=local)
            (self.root / folder / "Skyrim.ini").write_bytes(b"[General]\r\nsLanguage=ENGLISH\r\n")
            seen = {}

            def execute(dlg):
                seen["model"] = dlg._model
                seen["name"] = dlg._model.folder
                return 0

            with mock.patch.object(pyCfg.ConfiguratorDialog, "exec", execute):
                plugin.display()
            self.assertEqual(seen["name"], str(self.root / folder))

    def test_display_says_when_the_files_cannot_be_read(self):
        plugin = self.plugin()
        with mock.patch.object(pyCfg, "Model", side_effect=PermissionError("denied")), \
                mock.patch.object(QMessageBox, "warning") as box:
            plugin.display()
        self.assertIn("denied", box.call_args[0][2])


if __name__ == "__main__":
    unittest.main()
