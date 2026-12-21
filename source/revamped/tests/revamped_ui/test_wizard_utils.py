"""The BAIN wizard's INI tweak writers (installer_wizard/utils.py): plain INI
sections and Oblivion-style script lines, new files and merges into a file the
archive already had."""

from __future__ import annotations

import shutil
import tempfile
import time
import unittest
from pathlib import Path

from wizard.tweaks import WizardINISetting, WizardINISettingEdit

from installer_wizard import utils


def edit(section, setting, value, comment=None):
    return WizardINISettingEdit("a.ini", section, setting, value, comment)


def off(section, setting):
    return WizardINISetting("a.ini", section, setting)


class Standard(unittest.TestCase):
    def test_sections_and_settings_are_sorted(self):
        text = utils.make_standard_ini_tweaks([
            edit("Zed", "b", 2),
            edit("Alpha", "z", "ñandú", "a comment"),
            off("Alpha", "a"),
            edit("Alpha", "m", 1),
        ])
        self.assertEqual(text, "[Alpha]\n# a - disabled\nm = 1\nz = ñandú # a comment\n\n\n[Zed]\nb = 2")

    def test_nothing_to_write(self):
        self.assertEqual(utils.make_standard_ini_tweaks([]), "")


class StandardMerge(unittest.TestCase):
    """Plain INI tweaks merged into the file the archive has: the rest of it
    stays as it was (it was replaced with the tweaks alone)."""

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="ini merge é "))
        self.addCleanup(shutil.rmtree, self.folder, True)

    def merge(self, original: bytes, *tweaks) -> bytes:
        source, target = self.folder / "Módulo.ini", self.folder / "out.ini"
        source.write_bytes(original)
        utils.write_ini(target, utils.merge_ini_tweaks(tweaks, source), source)
        return target.read_bytes()

    def test_changes_only_what_the_script_names(self):
        original = (
            b"; made by someone\r\n"
            b"\r\n"
            b"[Display]\r\n"
            b"iSize = 5 ; the size\r\n"
            b"  bShadows=1\r\n"
            b"sName = \"a ; b\"\t# its name\r\n"
            b"no equals sign here\r\n"
            b"\r\n"
            b"[Other]\r\n"
            b"iSize=7\r\n"
            b"bGone=1\r\n"
            b"[display]\r\n"
            b"ISIZE=6"
        )
        self.assertEqual(
            self.merge(original, edit("DISPLAY", "isize", 9), edit("Display", "sName", "c"),
                       edit("Display", "bNew", 0), edit("Third", "x", 1.5, "why"), off("Other", "BGONE"),
                       off("Other", "not there")),
            b"; made by someone\r\n"
            b"\r\n"
            b"[Display]\r\n"
            b"iSize = 9 ; the size\r\n"
            b"  bShadows=1\r\n"
            b"sName = c\t# its name\r\n"
            b"bNew = 0\r\n"
            b"no equals sign here\r\n"
            b"\r\n"
            b"[Other]\r\n"
            b"iSize=7\r\n"
            b";-bGone=1\r\n"
            b"[display]\r\n"
            b"ISIZE=9\r\n"
            b"\r\n"
            b"[Third]\r\n"
            b"x = 1.5 # why\r\n",
        )

    def test_nothing_to_change_gives_the_same_bytes(self):
        for original in (b"", b"[A]\r\nk=1\n\nz", b"[A]\nk=\xe9\x81\n", "[A]\nk=Ё\x85\u2028\n".encode("utf-8"),
                         "\ufeff[A]\r\nk=1\r\n".encode("utf-16-le"), "\ufeff[A]\r\nk=1\r\n".encode("utf-16-be"),
                         "[A]\r\nk=ñ".encode("utf-8-sig")):
            with self.subTest(original=original):
                self.assertEqual(self.merge(original, off("A", "other")), original)

    def test_line_ends_and_encoding_are_the_files(self):
        self.assertEqual(self.merge(b"[A]\nk=1", edit("A", "z", "x")), b"[A]\nk=1\nz=x\n")
        self.assertEqual(self.merge(b"[A]", edit("A", "k", 1)), b"[A]\r\nk = 1\r\n")
        for encoding in ("utf-16-le", "utf-16-be"):
            self.assertEqual(self.merge("\ufeff[A]\r\nk=Ё\r\n".encode(encoding), edit("A", "k", "Ж")),
                             "\ufeff[A]\r\nk=Ж\r\n".encode(encoding))

    def test_comments_of_changed_values(self):
        cases = {
            b"k= ; none yet\n": b"k= 2 ; none yet\n",
            b"k=;none yet\n": b"k=2 ;none yet\n",
            b"k=\n": b"k=2\n",
            b"k=a;b;c\n": b"k=2\n",
            b"k=#ffffff\n": b"k=2\n",
            b"k=http://x/y // page\n": b"k=2 // page\n",
            b"k=\"open ; quote\n": b"k=2\n",
        }
        for line, expected in cases.items():
            with self.subTest(line=line):
                self.assertEqual(self.merge(b"[A]\n" + line, edit("A", "k", 2)), b"[A]\n" + expected)
        # the script's own comment takes the place of the file's
        self.assertEqual(self.merge(b"[A]\nk=1 ; old\n", edit("A", "k", 2, "new")), b"[A]\nk=2 # new\n")

    def test_keys_before_any_section(self):
        self.assertEqual(self.merge(b"; top\na=1\n[S]\na=3\n", edit("", "a", 2), edit("", "b", 4)),
                         b"; top\na=2\nb=4\n[S]\na=3\n")
        self.assertEqual(self.merge(b"[S]\na=3\n", edit("", "b", 4)), b"b=4\n[S]\na=3\n")

    def test_the_last_change_of_a_key_counts_and_no_removal_undoes_it(self):
        self.assertEqual(self.merge(b"[A]\nk=1\n", edit("A", "k", 2), edit("A", "K", 3), edit("A", "n", 1),
                                    edit("A", "n", 2), off("A", "k")),
                         b"[A]\nk=3\nn=2\n")

    def test_a_long_line_without_equals_is_quick(self):
        start = time.perf_counter()
        self.merge(b"[A]\n" + b"x " * 50_000 + b"\n", edit("A", "k", 2))
        self.assertLess(time.perf_counter() - start, 2)


class Obscript(unittest.TestCase):
    def test_make(self):
        text = utils.make_obscript_ini_tweaks([
            edit("setGS", "fB", 2),
            edit("set", "a", 1, "note"),
            off("set", "ignored"),
        ])
        self.assertEqual(text, "; Generated by Mod Organizer 2 via Wizard\nset a to 1 ; note\nsetGS fB 2")

    def test_choice_of_writer(self):
        self.assertTrue(utils.make_ini_tweaks([edit("SET", "a", 1)]).startswith("; Generated"))
        self.assertTrue(utils.make_ini_tweaks([edit("SetNumericGameSetting", "a", 1)]).startswith("; Generated"))
        self.assertEqual(utils.make_ini_tweaks([edit("S", "a", 1)]), "[S]\na = 1")
        # a mix is written as plain INI
        self.assertTrue(utils.make_ini_tweaks([edit("set", "a", 1), edit("S", "b", 2)]).startswith("[S]"))

    def merge(self, original, tweaks, encoding="utf-8"):
        folder = Path(tempfile.mkdtemp(prefix="obse é "))
        self.addCleanup(shutil.rmtree, folder, True)
        path = folder / "Mód.ini"
        path.write_bytes(original.encode(encoding))
        return utils.merge_ini_tweaks(tweaks, path)

    def test_merge_replaces_comments_and_deletes(self):
        original = (
            "; a header\n"
            "set kept to 1\n"
            "set A to 5 ; old comment\n"
            "setGS fOld 3\n"
            "SetNumericGameSetting iNum 7\n"
            "set gone to 9\n"
            ";-set already to 1\n"
            "unrelated line\n"
        )
        text = self.merge(original, [
            edit("set", "A", 6, "mine"),
            edit("setgs", "fOld", 4),
            edit("setnumericgamesetting", "iNum", 8),
            off("set", "gone"),
            off("set", "already"),
        ])
        lines = text.split("\n")
        self.assertEqual(lines[0], "; a header")
        self.assertEqual(lines[1], "set kept to 1")
        self.assertEqual(lines[2], "set A to 6  ; mine (set by MO2 via Wizard, was 5)")
        self.assertEqual(lines[3], "setGS fOld 4  ; (set by MO2 via Wizard, was 3)")
        self.assertEqual(lines[4], "SetNumericGameSetting iNum 8  ; (set by MO2 via Wizard, was 7)")
        self.assertEqual(lines[5], ";-set gone to 9")
        self.assertEqual(lines[6], ";-set already to 1")
        self.assertEqual(lines[7], "unrelated line")

    def test_merge_adds_every_setting_that_was_not_in_the_file(self):
        text = self.merge("set a to 1\n", [
            edit("set", "x", 1),
            edit("set", "y", 2, "why"),
            edit("setGS", "g", 3),
            edit("setGS", "h", 4),
        ])
        lines = text.split("\n")
        self.assertEqual(lines[0], "set a to 1")
        self.assertEqual(sorted(lines[1:]), sorted([
            "set x to 1  ; (set by MO2 via Wizard)",
            "set y to 2  ; why (set by MO2 via Wizard)",
            "setGS g 3  ; (set by MO2 via Wizard)",
            "setGS h 4  ; (set by MO2 via Wizard)",
        ]))

    def test_merge_matches_names_whatever_their_case(self):
        # the game's script names are not case-sensitive: a tweak spelled
        # differently replaces the line instead of adding a second one
        text = self.merge("set fFoo to 1\nsetGS iBar 2\nset gone to 3\n", [
            edit("set", "ffoo", 5),
            edit("setgs", "IBAR", 6),
            off("set", "GONE"),
        ])
        self.assertEqual(text.split("\n"), [
            "set ffoo to 5  ; (set by MO2 via Wizard, was 1)",
            "setGS IBAR 6  ; (set by MO2 via Wizard, was 2)",
            ";-set gone to 3",
        ])

    def test_merge_of_a_utf8_file(self):
        # "Ё" holds the byte 0x81, which the Western code page cannot read
        text = self.merge("set sName to Ёлка ; ñ\n", [edit("set", "a", "ü")])
        self.assertEqual(text.split("\n")[0], "set sName to Ёлка ; ñ")

    def test_merge_of_a_code_page_file(self):
        text = self.merge("set sName to Señor\n", [edit("set", "a", 1)], encoding="cp1252")
        self.assertEqual(text.split("\n")[0], "set sName to Señor")

    def test_merge_of_an_empty_file(self):
        self.assertEqual(self.merge("", [edit("set", "a", 1)]), "\nset a to 1  ; (set by MO2 via Wizard)".lstrip("\n"))


class Write(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="ini write "))
        self.addCleanup(shutil.rmtree, self.folder, True)

    def test_a_merge_keeps_the_original_encoding_and_line_ends(self):
        for encoding, raw in (
            ("utf-8", "set a to Ёлка\r\nset c to 1\r\n".encode("utf-8")),
            ("utf-8-sig", "set a to ñ\r\n".encode("utf-8-sig")),
            ("cp1252", "set a to Señor\n".encode("cp1252")),
        ):
            with self.subTest(encoding=encoding):
                original = self.folder / f"orig-{encoding}.ini"
                original.write_bytes(raw)
                text = utils.merge_ini_tweaks([edit("set", "b", "ü")], original)
                target = self.folder / f"new-{encoding}.ini"
                utils.write_ini(target, text, original)
                written = target.read_bytes()
                self.assertEqual(written.decode(encoding), text)
                self.assertEqual(written.count(b"\r\n"), raw.count(b"\r\n"))
                self.assertIn("set b to ü", text)

    def test_utf8_mode_does_not_mix_encodings_in_an_existing_ansi_file(self):
        from unittest.mock import patch

        original = self.folder / "old.ini"
        original.write_bytes(b"set a to Se\xf1or\r\n")
        target = self.folder / "merged.ini"
        with patch("locale.getpreferredencoding", return_value="utf-8"), patch(
            "locale.getencoding", return_value="cp1252"
        ):
            text = utils.merge_ini_tweaks([edit("set", "b", "ü")], original)
            utils.write_ini(target, text, original)
        self.assertIn("Señor", text)
        self.assertEqual(target.read_bytes(), text.encode("cp1252"))

    def test_an_original_that_cannot_be_read_writes_in_the_code_page(self):
        import locale

        target = self.folder / "plain.ini"
        utils.write_ini(target, "[S]\nk = ñ", self.folder / "gone.ini")
        self.assertEqual(target.read_bytes(), "[S]\r\nk = ñ".encode(locale.getpreferredencoding(False)))

    def test_a_new_file_that_the_code_page_cannot_hold_is_utf8(self):
        target = self.folder / "new.ini"
        utils.write_ini(target, "[S]\nname = 名前")
        self.assertEqual(target.read_bytes(), "[S]\r\nname = 名前".encode("utf-8"))

    def test_a_new_file_is_in_the_code_page(self):
        import locale

        target = self.folder / "plain.ini"
        utils.write_ini(target, "[S]\nk = ñ")
        self.assertEqual(target.read_bytes(), "[S]\r\nk = ñ".encode(locale.getpreferredencoding(False)))


if __name__ == "__main__":
    unittest.main()
