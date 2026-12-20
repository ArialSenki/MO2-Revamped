"""The BAIN wizard's window (installer_wizard/dialog.py) with MO2's own
interpreter and real scripts: pages, Back and Next, the choices it hands to
installer.py, and what it does with scripts that stop or fail. Nothing is
shown: exec() is replaced and the dialog is driven by its methods."""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import Qt
from PyQt6.QtGui import QImage, QPixmap, QShowEvent
from PyQt6.QtWidgets import QApplication, QComboBox, QLineEdit

from installer_wizard import dialog

from wizard_rig import Extender, Organizer, Rig

ONE = '''SelectOne "Pick one", \\
    "High", "High <b>desc</b>", "", \\
    "Low", "Low desc", ""
    Case "High"
        SelectSubPackage "01 High"
        Break
    Case "Low"
        SelectSubPackage "02 Low"
        Break
EndSelect
SelectSubPackage "00 Core"
Return
'''
SUBS = {"00 Core": ["core.esp"], "01 High": ["high.esp"], "02 Low": ["low.esp"]}


class Helpers(unittest.TestCase):
    def test_arg_replaces_once_and_keeps_what_has_no_value(self):
        self.assertEqual(dialog.arg("Needs %1. Installed: %2.", "1.0", "%1"), "Needs 1.0. Installed: %1.")
        self.assertEqual(dialog.arg("%1 and %3", "a"), "a and %3")
        self.assertEqual(dialog.arg("%0 and 100%", "a"), "%0 and 100%")
        self.assertEqual(dialog.arg("no marks", "a"), "no marks")

    def test_load_image_caches_scales_and_survives_a_missing_file(self):
        folder = Path(tempfile.mkdtemp(prefix="imágenes é "))
        big = folder / "grande ñ.png"
        image = QImage(dialog.IMAGE_LIMIT * 2, 40, QImage.Format.Format_RGB32)
        image.fill(0x336699)
        self.assertTrue(image.save(str(big)))
        cache: dict = {}
        pixmap = dialog.load_image(big, cache)
        self.assertFalse(pixmap.isNull())
        self.assertEqual(pixmap.width(), dialog.IMAGE_LIMIT)
        self.assertIs(dialog.load_image(big, cache), cache[big])
        missing = dialog.load_image(folder / "nada.png", cache)
        self.assertTrue(missing.isNull())
        broken = folder / "roto.png"
        broken.write_bytes(b"not a picture")
        self.assertTrue(dialog.load_image(broken, cache).isNull())

    def test_image_view_hides_without_a_picture_and_paints(self):
        view = dialog.ImageView(None)
        view.resize(200, 100)
        view.setPixmap(QPixmap())
        self.assertTrue(view.isHidden())
        view.grab()  # an empty one paints nothing
        pixmap = QPixmap(50, 400)
        pixmap.fill(Qt.GlobalColor.red)
        view.setPixmap(pixmap)
        self.assertFalse(view.isHidden())
        self.assertFalse(view.grab().isNull())
        self.assertEqual(view.sizeHint().width(), 320)

    def test_check_version(self):
        class Context:
            game_version = "2.0.0"
            script_extender_version = None
            graphics_extender_version = None

        org = Organizer("1.0.0")
        self.assertEqual(dialog.check_version(Context, org), (False, True, True, True))
        Context.game_version = "1.0.0"
        self.assertEqual(dialog.check_version(Context, org), (True, True, True, True))
        Context.script_extender_version = "1.5"
        self.assertEqual(dialog.check_version(Context, org)[1], False)  # none installed
        org.extender = Extender(installed=False)
        self.assertEqual(dialog.check_version(Context, org)[1], False)
        org.extender = Extender(version="1.4.0")
        self.assertEqual(dialog.check_version(Context, org)[1], False)
        org.extender = Extender(version="1.5.0")
        self.assertEqual(dialog.check_version(Context, org)[1], True)
        Context.graphics_extender_version = "1.0"
        self.assertEqual(dialog.check_version(Context, org)[2], False)


class Questions(unittest.TestCase):
    def test_one_choice_walk_to_the_end(self):
        rig = Rig(ONE, SUBS)
        page = rig.page()
        self.assertIsInstance(page, dialog.SelectPage)
        self.assertEqual(page.title, "Choose one")
        self.assertEqual(page.text, "Pick one")
        self.assertEqual([page.options.item(i).text() for i in range(2)], ["High", "Low"])
        self.assertEqual(rig.dialog._title.text(), "Choose one")
        self.assertFalse(rig.dialog._backBtn.isEnabled())
        self.assertTrue(rig.dialog._nextBtn.isEnabled())
        # the description is plain text, never HTML
        self.assertEqual(page.description.toPlainText(), "High <b>desc</b>")
        rig.choose("Low")
        self.assertEqual(page.optionName.text(), "Low")
        done = rig.next()
        self.assertIsInstance(done, dialog.CompletePage)
        self.assertEqual(rig.dialog.subpackages(), ["00 Core", "02 Low"])
        self.assertEqual(rig.dialog.plugins(), {"core.esp": True, "low.esp": True})
        self.assertEqual(rig.dialog.selectedOptions(), {"Pick one": ["Low"]})
        self.assertEqual(rig.dialog._nextBtn.text(), "Install")
        self.assertTrue(rig.dialog._backBtn.isEnabled())

    def test_back_returns_to_the_question_with_its_choice(self):
        rig = Rig(ONE, SUBS)
        question = rig.page()
        rig.choose("Low")
        rig.next()
        self.assertIs(rig.back(), question)
        self.assertEqual(question.options.currentItem().text(), "Low")
        # Back on the first page does nothing
        rig.dialog.previousClicked()
        self.assertIs(rig.page(), question)
        # and a different choice gives a different page again
        rig.choose("High")
        rig.next()
        self.assertEqual(rig.dialog.subpackages(), ["00 Core", "01 High"])

    def test_previous_choices_come_back_and_unknown_names_are_ignored(self):
        rig = Rig(ONE, SUBS, options={"Pick one": ["Low"]})
        self.assertEqual(rig.page().options.currentItem().text(), "Low")
        rig = Rig(ONE, SUBS, options={"Pick one": ["Gone"]})
        self.assertEqual(rig.page().options.currentRow(), 0)
        rig = Rig(ONE, SUBS, options={"Pick one": []})
        self.assertEqual(rig.page().options.currentRow(), 0)

    def test_select_many_with_defaults_and_checks(self):
        script = '''SelectMany "Extras", \\
    "A", "first", "", \\
    "B", "second", "", \\
    "Un i e", "third", ""
    Case "A"
        SelectSubPackage "01 High"
        Break
    Case "B"
        SelectSubPackage "02 Low"
        Break
EndSelect
SelectSubPackage "00 Core"
Return
'''
        rig = Rig(script, SUBS)
        page = rig.page()
        self.assertEqual(page.title, "Choose any of these")
        self.assertEqual(page.selectedOptions(), [])
        self.assertTrue(page.canGoOn())
        rig.choose("A", "Un i e")
        self.assertEqual([o.name for o in page.selectedOptions()], ["A", "Un i e"])
        rig.next()
        self.assertEqual(rig.dialog.subpackages(), ["00 Core", "01 High"])
        self.assertEqual(rig.dialog.selectedOptions(), {"Extras": ["A", "Un i e"]})
        rig.back()
        # none chosen is allowed
        rig.choose()
        self.assertIsInstance(rig.next(), dialog.CompletePage)
        self.assertEqual(rig.dialog.subpackages(), ["00 Core"])
        rig = Rig(script, SUBS, options={"Extras": ["B", "Gone"]})
        self.assertEqual([o.name for o in rig.page().selectedOptions()], ["B"])

    def test_double_click_goes_on(self):
        rig = Rig(ONE, SUBS)
        rig.page().itemDoubleClicked.emit()
        self.assertIsInstance(rig.page(), dialog.CompletePage)

    def test_selection_by_assistive_tools_moves_the_current_item(self):
        rig = Rig(ONE, SUBS)
        page = rig.page()
        page.options.item(1).setSelected(True)
        self.assertEqual(page.options.currentRow(), 1)
        self.assertEqual(page.optionName.text(), "Low")
        page.options.clearSelection()  # nothing selected: the current one stays
        self.assertEqual(page.options.currentRow(), 1)

    def test_pictures_of_the_options(self):
        folder = Path(tempfile.mkdtemp(prefix="pics é "))
        picture = folder / "p.png"
        image = QImage(20, 10, QImage.Format.Format_RGB32)
        image.fill(0xFF0000)
        image.save(str(picture))
        script = ONE.replace('"High", "High <b>desc</b>", ""', '"High", "High", "art/high.png"')
        rig = Rig(script, SUBS, images={Path("art/high.png"): picture})
        page = rig.page()
        self.assertFalse(page.image.isHidden())
        self.assertEqual(page.image.accessibleName(), "Picture of High")
        rig.choose("Low")
        self.assertTrue(page.image.isHidden())
        # a picture the archive doesn't hold shows nothing
        rig = Rig(script, SUBS, images={})
        self.assertTrue(rig.page().image.isHidden())

    def test_update_context_with_another_number_of_options_is_refused(self):
        rig = Rig(ONE, SUBS)
        other = mock.Mock()
        other.options = []
        with self.assertRaises(AssertionError):
            rig.page().update_context(other)


class OtherPages(unittest.TestCase):
    def test_requirements_not_met_page_and_continue_anyway(self):
        script = 'RequireVersions "2.0.0", "1.5", "1.0", "3.0"\nSelectSubPackage "00 Core"\nReturn\n'
        org = Organizer("1.0.0", Extender(installed=False))
        rig = Rig(script, SUBS, organizer=org)
        page = rig.page()
        self.assertIsInstance(page, dialog.RequiresPage)
        self.assertEqual(rig.dialog._nextBtn.text(), "Continue anyway")
        text = page.summary()
        self.assertIn("Needs 2.0.0. Installed: 1.0.0.", text)
        self.assertIn("Script extender: Needs 1.5. Not installed.", text)
        self.assertIn("Needs 1.0. MO2 can't check this one.", text)
        self.assertIn("Wrye Bash", text)
        self.assertIsInstance(rig.next(), dialog.CompletePage)

    def test_requirements_that_are_met_need_no_page(self):
        script = 'RequireVersions "1.0.0", "", "", ""\nSelectSubPackage "00 Core"\nReturn\n'
        rig = Rig(script, SUBS)
        self.assertIsInstance(rig.page(), dialog.CompletePage)

    def test_requirements_with_only_the_game(self):
        script = 'RequireVersions "1.6"\nSelectSubPackage "00 Core"\nReturn\n'
        self.assertIsInstance(Rig(script, SUBS, organizer=Organizer("1.6.1170.0")).page(), dialog.CompletePage)
        page = Rig(script, SUBS, organizer=Organizer("1.5.97.0")).page()
        self.assertEqual(page.summary().count("Needs"), 1)
        self.assertIn("Needs 1.6. Installed: 1.5.97.0.", page.summary())

    def test_requirements_of_a_game_without_version(self):
        script = 'RequireVersions "1.0"\nSelectSubPackage "00 Core"\nReturn\n'
        page = Rig(script, SUBS, organizer=Organizer("")).page()
        self.assertIn("Needs 1.0. MO2 can't check this one.", page.summary())

    def test_requirements_with_unreadable_versions(self):
        script = 'RequireVersions "2.0.0", "1.0", "", ""\nSelectSubPackage "00 Core"\nReturn\n'
        org = Organizer("0.0.0.0", Extender(installed=True, version=""))
        rig = Rig(script, SUBS, organizer=org)
        self.assertIn("MO2 can't check this one", rig.page().summary())

    def test_cancel_page_and_back(self):
        script = ('SelectOne "Q", "Yes", "", "", "No", "", ""\n'
                  '    Case "Yes"\n        SelectSubPackage "00 Core"\n        Break\n'
                  '    Case "No"\n        Cancel "Not for you"\n        Break\nEndSelect\nReturn\n')
        rig = Rig(script, SUBS)
        question = rig.page()
        rig.choose("No")
        stop = rig.next()
        self.assertIsInstance(stop, dialog.StopPage)
        self.assertEqual(stop.title, "The installer stopped")
        self.assertIn("Go back", stop.text)
        self.assertEqual(stop._details.toPlainText(), "Not for you")
        self.assertTrue(rig.dialog._nextBtn.isHidden())
        self.assertFalse(stop.canGoOn())
        self.assertEqual(len(stop.focusChain()), 1)
        self.assertIs(rig.back(), question)

    def test_cancel_at_the_start_has_no_going_back(self):
        rig = Rig('Cancel\n', SUBS)
        stop = rig.page()
        self.assertIsInstance(stop, dialog.StopPage)
        self.assertEqual(stop._details.toPlainText(), "The script gave no reason.")
        self.assertIn("install the mod manually", stop.text)
        self.assertNotIn("Go back", stop.text)
        self.assertFalse(rig.dialog._backBtn.isEnabled())

    def test_a_script_that_fails_at_the_start_or_later(self):
        rig = Rig('SelectSubPackage 1 / 0 +\n', SUBS)
        page = rig.page()
        self.assertIsInstance(page, dialog.StopPage)
        self.assertEqual(page.title, "The package's script has a mistake")
        self.assertNotIn("go back", page.text)
        # a failure after the first question keeps Back
        script = ('SelectOne "Q", "Go", "", ""\n    Case "Go"\n        Break\nEndSelect\n'
                  'If 1 / 0 == 1\nEndIf\nReturn\n')
        rig = Rig(script, SUBS)
        question = rig.page()
        stop = rig.next()
        self.assertIsInstance(stop, dialog.StopPage)
        self.assertIn("go back", stop.text)
        self.assertIs(rig.back(), question)

    def test_complete_page_notes_plugins_and_tweaks(self):
        script = ('SelectSubPackage "00 Core"\nSelectPlugin "core.esp"\n'
                  'Note "<b>bold</b> & line1"\nNote "two"\n'
                  'EditINI("Game.ini", "Display", "iSize", 5)\n'
                  'EditINI("Docs\\\\Other.ini", "S", "k", "v")\n'
                  'Return\n')
        rig = Rig(script, SUBS)
        page = rig.page()
        self.assertIsInstance(page, dialog.CompletePage)
        self.assertEqual(rig.dialog.plugins(), {"core.esp": True})
        self.assertEqual(sorted(page.tweaks()), ["Docs/Other.ini", "Game.ini"])
        self.assertEqual(rig.dialog.renames(), {})
        notes = [w for w in page.focusChain() if w.accessibleName() == "Notes"]
        self.assertEqual(len(notes), 1)
        self.assertIn("<b>bold</b>", notes[0].toPlainText())
        self.assertIn("two", notes[0].toPlainText())
        self.assertTrue(page.canGoOn())

    def test_a_plugin_renamed_onto_another_one_replaces_it(self):
        subs = {"00 Core": ["a.esp", "b.esp"]}
        script = ('SelectSubPackage "00 Core"\nSelectPlugin "a.esp"\n'
                  'RenamePlugin "a.esp", "b.esp"\nReturn\n')
        for _ in range(3):  # the set's order must not matter
            rig = Rig(script, subs)
            self.assertEqual(rig.dialog.plugins(), {"b.esp": True})
            self.assertEqual(rig.dialog.renames(), {"a.esp": "b.esp"})

    def test_a_script_that_chooses_nothing_cannot_install(self):
        rig = Rig('Return\n', SUBS)
        page = rig.page()
        self.assertIsInstance(page, dialog.CompletePage)
        self.assertFalse(page.canGoOn())
        self.assertFalse(rig.dialog._nextBtn.isEnabled())
        self.assertIn("nothing to install", page.text)
        self.assertIs(rig.next(), page)

    def test_a_context_the_dialog_does_not_know_is_refused(self):
        rig = Rig(ONE, SUBS)
        with self.assertRaises(NotImplementedError):
            rig.dialog._make_page(object())


class Window(unittest.TestCase):
    def test_install_needs_a_name(self):
        rig = Rig(ONE, SUBS, name="Mod ñ")
        rig.next()
        self.assertEqual(rig.dialog.name(), "Mod ñ")
        rig.dialog._name.setEditText("   ")
        self.assertEqual(rig.dialog.name(), "")
        self.assertFalse(rig.dialog._nextBtn.isEnabled())
        self.assertFalse(rig.dialog._nameProblem.isHidden())
        with mock.patch.object(dialog.QDialog, "accept") as accept:
            rig.dialog.nextClicked()
            accept.assert_not_called()
            rig.dialog._name.setEditText("  Name  ")
            self.assertEqual(rig.dialog.name(), "Name")
            self.assertTrue(rig.dialog._nextBtn.isEnabled())
            self.assertTrue(rig.dialog._nameProblem.isHidden())
            rig.dialog.nextClicked()
            accept.assert_called_once()

    def test_install_manually_is_asked_and_rejects(self):
        rig = Rig(ONE, SUBS)
        self.assertFalse(rig.dialog.isManualRequested())
        with mock.patch.object(dialog.QDialog, "reject") as reject:
            rig.dialog._manualBtn.click()
            reject.assert_called_once()
        self.assertTrue(rig.dialog.isManualRequested())

    def test_open_script_button_signal(self):
        rig = Rig(ONE, SUBS)
        seen = []
        rig.dialog.scriptButtonClicked.connect(lambda *_: seen.append(1))
        rig.dialog._scriptBtn.click()
        self.assertEqual(seen, [1])

    def test_backspace_goes_back_except_while_typing(self):
        rig = Rig(ONE, SUBS)
        rig.next()
        with mock.patch.object(QApplication, "focusWidget", return_value=QLineEdit()):
            rig.dialog._back_key()
        self.assertIsInstance(rig.page(), dialog.CompletePage)
        with mock.patch.object(QApplication, "focusWidget", return_value=QComboBox()):
            rig.dialog._back_key()
        self.assertIsInstance(rig.page(), dialog.CompletePage)
        with mock.patch.object(QApplication, "focusWidget", return_value=None):
            rig.dialog._back_key()
        self.assertIsInstance(rig.page(), dialog.SelectPage)

    def test_a_question_asked_again_in_a_loop_gets_pages_of_its_own(self):
        script = ('While True\n'
                  '    SelectOne "Again?", "Yes", "", "", "No", "", ""\n'
                  '        Case "Yes"\n            Break\n'
                  '        Case "No"\n            SelectSubPackage "00 Core"\n            Return\n'
                  '    EndSelect\n'
                  'EndWhile\n')
        rig = Rig(script, SUBS)
        first = rig.page()
        rig.choose("Yes")
        second = rig.next()
        self.assertIsInstance(second, dialog.SelectPage)
        self.assertEqual(rig.dialog._stack.count(), 2)
        self.assertIs(rig.back(), first)
        self.assertEqual(first.options.currentItem().text(), "Yes")
        rig.choose("No")
        self.assertIsInstance(rig.next(), dialog.CompletePage)

    def test_the_page_text_is_fitted_and_hidden_without_text(self):
        rig = Rig(ONE.replace('"Pick one"', '"' + "long text " * 200 + '"'), SUBS)
        d = rig.dialog
        d.resize(900, 600)
        d.layout().activate()
        d.showEvent(QShowEvent())
        d._fit_text()
        self.assertLessEqual(d._textScroll.height(), d._text.fontMetrics().lineSpacing() * 5)
        rig.next()
        self.assertEqual(d._text.text(), rig.page().text)

    def test_screen_reader_summary_follows_the_focus(self):
        rig = Rig(ONE, SUBS)
        page = rig.page()
        self.assertIn("Pick one", page.options.accessibleDescription())
        self.assertEqual(rig.dialog._nextBtn.accessibleDescription(), "")
        rig.next()
        self.assertIn("Ready to install", rig.dialog._nextBtn.accessibleDescription())
        self.assertEqual(rig.dialog._backBtn.accessibleDescription(), "")


    def test_going_back_and_on_again_reuses_the_page_of_a_looped_question(self):
        script = ('While True\n'
                  '    SelectOne "Again?", "Yes", "", "", "No", "", ""\n'
                  '        Case "Yes"\n            Break\n'
                  '        Case "No"\n            SelectSubPackage "00 Core"\n            Return\n'
                  '    EndSelect\n'
                  'EndWhile\n')
        rig = Rig(script, SUBS)
        first = rig.page()
        rig.choose("Yes")
        second = rig.next()
        rig.choose("Yes")
        third = rig.next()
        self.assertIsNot(third, second)
        rig.back()
        rig.back()
        self.assertIs(rig.page(), first)
        rig.choose("Yes")
        self.assertIsInstance(rig.next(), dialog.SelectPage)

    def test_small_window_cases(self):
        from PyQt6.QtCore import QSize
        from PyQt6.QtGui import QResizeEvent
        from PyQt6.QtWidgets import QWidget

        rig = Rig(ONE, SUBS)
        d = rig.dialog
        d._textScroll.hide()
        d._fit_text()
        with mock.patch.object(dialog.QTimer, "singleShot") as single:
            d.resizeEvent(QResizeEvent(QSize(500, 400), QSize(400, 300)))
        single.assert_called_once()
        plain = QWidget()
        d._stack.addWidget(plain)
        d._stack.setCurrentWidget(plain)
        d._update_buttons()
        self.assertFalse(d._nextBtn.isEnabled())
        d.nextClicked()

    def test_the_tweaks_of_a_finished_script_and_a_missing_script_extender(self):
        script = 'SelectSubPackage "00 Core"\nEditINI("Game.ini", "Display", "iSize", 5)\nReturn\n'
        rig = Rig(script, SUBS)
        self.assertEqual(sorted(rig.dialog.tweaks()), ["Game.ini"])

        class NoExtender(Organizer):
            def gameFeatures(self):
                return mock.Mock(gameFeature=lambda kind: None)

        script = 'RequireVersions "2.0.0", "1.5", "", ""\nSelectSubPackage "00 Core"\nReturn\n'
        rig = Rig(script, SUBS, organizer=NoExtender("1.0.0"))
        self.assertIn("Script extender", rig.page().summary())


if __name__ == "__main__":
    unittest.main()
