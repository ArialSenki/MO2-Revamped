"""The BAIN wizard's interpreter (installer_wizard/lib/wizard) with MO2's
manager: what Revamped corrected in it. Each script runs as install() runs it,
from a file, until it ends."""

from __future__ import annotations

import codecs
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from wizard import utils
from wizard.contexts import WizardTerminationContext
from wizard.errors import WizardError, WizardParseError, WizardTypeError
from wizard.runner import WizardRunnerState

from installer_wizard import runner

from wizard_rig import Organizer, make_tree


class Case(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="wiz run é "))
        self.addCleanup(shutil.rmtree, self.folder, True)
        self.organizer = Organizer()
        self.files = {"a.esp", "b.esp"}
        self.organizer.findFiles = lambda parent, wanted: [f for f in self.files if wanted(f)]
        self.organizer.pluginList = lambda: mock.Mock(loadOrder=lambda name: {"a.esp": 3}.get(name, -1))

    def run_script(self, script: str | bytes, subpackages=None) -> WizardRunnerState:
        path = self.folder / "wizard.txt"
        path.write_bytes(script if isinstance(script, bytes) else script.encode("utf-8"))
        tree = make_tree(subpackages or {"00 Core": ["core.esp"], "01 Extra": ["Extra.ESP", "extra.nif"]})
        interpreter = runner.make_interpreter(tree, self.organizer)
        context = interpreter.make_top_level_context(path, WizardRunnerState())
        context = interpreter.exec_until(context, ())
        self.assertIsInstance(context, WizardTerminationContext)
        return context.state

    def notes(self, script: str | bytes) -> list[str]:
        return list(self.run_script(script).notes)

    def values(self, *expressions: str) -> list[str]:
        return self.notes("".join(f"Note str({e})\n" for e in expressions))


class Text(Case):
    def test_letters_and_escapes(self):
        self.assertEqual(
            self.notes(r'''Note "Español, Ёлка, 名前 \"x\" a\tb \x41\u00e9 c\\d \q"'''
                       "\nNote 'ñ'\n"),
            ['Español, Ёлка, 名前 "x" a\tb Aé c\\d q', "ñ"])

    def test_encodings_of_the_file(self):
        script = 'Note "Más ñ"\n'
        for data in (script.encode("utf-8"), script.encode("utf-8-sig"), codecs.BOM_UTF16_LE + script.encode("utf-16-le")):
            with self.subTest(data=data):
                self.assertEqual(self.notes(data), ["Más ñ"])

    def test_an_empty_file(self):
        self.assertEqual(self.notes(b""), [])

    def test_decode_script_never_fails(self):
        with mock.patch("wizard.utils.locale.getpreferredencoding", return_value="cp1252"):
            for guess in ("ascii", "no such encoding", None):
                with self.subTest(guess=guess), mock.patch("wizard.utils.chardet.detect", return_value={"encoding": guess}):
                    self.assertEqual(utils.decode_script(b"a\xf1"), "añ")
                    # a byte the code page has no letter for
                    self.assertEqual(utils.decode_script(b"a\x81\xf1"), "a\x81ñ")
            with mock.patch("wizard.utils.chardet.detect", return_value={"encoding": "cp1251"}):
                self.assertEqual(utils.decode_script("Ёлка".encode("cp1251")), "Ёлка")


class Loops(Case):
    def test_continue(self):
        self.assertEqual(self.notes(
            "For i from 1 to 4\n    If i == 2\n        Continue\n    EndIf\n    Note str(i)\nEndFor\nNote \"end\"\n"),
            ["1", "3", "4", "end"])
        self.assertEqual(self.notes(
            "i = 0\nWhile i < 4\n    i += 1\n    If i == 2\n        Continue\n    EndIf\n    Note str(i)\nEndWhile\n"),
            ["1", "3", "4"])

    def test_continue_outside_a_loop(self):
        with self.assertRaises(WizardParseError):
            self.notes("Continue\n")


class Functions(Case):
    def test_every_value_of_a_function_with_many(self):
        self.assertEqual(self.values(
            'DataFileExists("a.esp", "b.esp")', 'DataFileExists("a.esp", "missing.esp")',
            'startswith("abc", "x", "ab")', '"abc".startswith("x")', '"abc".endswith("x", "bc")', 'endswith("abc")'),
            ["True", "False", "True", "False", "True", "False"])
        for wrong in ('DataFileExists("a.esp", 3)', "DataFileExists()", 'lower("a", "b")'):
            with self.subTest(wrong=wrong), self.assertRaises(WizardError):
                self.values(wrong)

    def test_optional_values(self):
        self.assertEqual(self.values(
            'find("abcabc", "c")', '"abcabc".find("c", 3)', '"abcabc".find("c", 0, 2)', '"abcabc".rfind("c")',
            'GetPluginLoadOrder("a.esp")', 'GetPluginLoadOrder("x.esp")', 'GetPluginLoadOrder("x.esp", 50)'),
            ["2", "5", "-1", "5", "3", "-1", "50"])
        with self.assertRaises(WizardError):
            self.values('find("abc")')

    def test_keyword_values(self):
        self.run_script('RequireVersions "1.0"\n')
        self.run_script('RequireVersions "1.0", "2.0"\n')
        for wrong in ("RequireVersions", 'RequireVersions "1", "2", "3", "4", "5"', "Note", "SelectSubPackage"):
            with self.subTest(wrong=wrong), self.assertRaises(WizardTypeError):
                self.run_script(wrong + "\n")


class Selection(Case):
    def test_plugins_whatever_their_case(self):
        state = self.run_script('SelectSubPackage "01 Extra"\n')
        self.assertEqual([p.name for p in state.plugins], ["Extra.ESP"])

    def test_deselecting_what_was_selected_twice(self):
        twice = 'SelectSubPackage "00 Core"\nSelectSubPackage "01 Extra"\nSelectSubPackage "00 Core"\n'
        state = self.run_script(twice + 'DeSelectSubPackage "00 core"\nDeSelectPlugin "CORE.esp"\n')
        self.assertEqual([s.name for s in state.subpackages], ["01 Extra"])
        self.assertEqual([p.name for p in state.plugins], ["Extra.ESP"])
        # what isn't selected is no error
        state = self.run_script('DeSelectSubPackage "00 Core"\nDeSelectPlugin "core.esp"\n')
        self.assertEqual((state.subpackages, state.plugins), ([], []))


if __name__ == "__main__":
    unittest.main()
