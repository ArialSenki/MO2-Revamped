"""MO2's own windows as the save tool watches them: the profile name page,
the profiles list, the new-instance pages and game buttons, the refresh that
runs after a focus change, and the copy of a queued save after the wizard."""

from __future__ import annotations

from unittest import mock

from PyQt6.QtWidgets import (
    QCheckBox, QDialog, QFrame, QLabel, QListWidget, QPushButton, QStackedWidget, QWidget,
)

from eldenring_mo2_tools import save_isolation

from test_cov_tools_create_dialog import CardCase, Wizard
from test_cov_tools_save_restore import PendingModes

Tool = save_isolation.EldenRingMo2SaveIsolation


class Visible(QDialog):
    def isVisible(self):  # nothing is shown in these tests
        return True


class Pages(CardCase):
    def profile_name_dialog(self):
        dialog = Visible()
        self.addCleanup(dialog.deleteLater)
        box = QCheckBox(dialog)
        box.setObjectName("defaultSettingsBox")
        card = QFrame(dialog)
        card.setObjectName("profileSettingsCard")
        subtitle = QLabel("Choose game settings", dialog)
        subtitle.setObjectName("fluentDialogText")
        box.show()
        card.show()
        return dialog, box, card, subtitle

    def test_the_profile_name_page_hides_the_option_and_gives_it_back(self):
        dialog, box, card, subtitle = self.profile_name_dialog()
        self.assertFalse(self.tool._sync_profile_input_dialog(QDialog()))
        with mock.patch.object(Tool, "_dialog_ui_enabled", return_value=True), \
                mock.patch.object(box, "isHidden", side_effect=lambda: not box.isVisibleTo(dialog)), \
                mock.patch.object(card, "isHidden", side_effect=lambda: not card.isVisibleTo(dialog)):
            self.assertTrue(self.tool._sync_profile_input_dialog(dialog))
        self.assertEqual(subtitle.text(), "Name this profile.")
        with mock.patch.object(Tool, "_dialog_ui_enabled", return_value=False):
            self.assertTrue(self.tool._sync_profile_input_dialog(dialog))
        self.assertEqual(subtitle.text(), "Choose game settings")

    def test_relayout_without_a_layout_or_a_holder(self):
        Tool._relayout_dialog(QWidget(), None)

    def test_the_wizard_pages_and_game_buttons_are_watched_once(self):
        wizard = Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        pages = QStackedWidget(wizard.dialog)
        pages.setObjectName("pages")
        pages.addWidget(QWidget())
        pages.addWidget(QWidget())
        with mock.patch.object(save_isolation.QTimer, "singleShot") as single:
            self.tool._watch_create_instance_pages(wizard.dialog)
            self.tool._watch_create_instance_pages(wizard.dialog)
            pages.setCurrentIndex(1)
            self.tool._watch_create_game_buttons(wizard.dialog)
            self.tool._watch_create_game_buttons(wizard.dialog)
            wizard.buttons["Elden Ring"].click()
        self.assertEqual(single.call_count, 2)
        self.tool._watch_create_instance_pages(QDialog())
        self.tool._watch_create_game_buttons(QDialog())

    def test_the_page_refresh_needs_a_dialog_that_is_there(self):
        wizard = Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        wizard.save_checkbox.setObjectName("profileSavesCheckbox")
        self.tool._refresh_create_instance_page(wizard.dialog)  # not shown
        broken = mock.Mock()
        broken.isVisible.side_effect = RuntimeError("deleted")
        self.tool._refresh_create_instance_page(broken)
        with mock.patch.object(QDialog, "isVisible", return_value=True):
            self.tool._refresh_create_instance_page(wizard.dialog)
        self.assertIsNotNone(wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName))

    def test_the_refresh_of_each_kind_of_window(self):
        wizard = Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        profiles = Visible()
        self.addCleanup(profiles.deleteLater)
        QListWidget(profiles).setObjectName("profilesList")
        local = QCheckBox(profiles)
        local.setObjectName("localSavesBox")
        transfer = QPushButton(profiles)
        transfer.setObjectName("transferButton")
        with mock.patch.object(QDialog, "isVisible", return_value=True):
            self.tool._refresh_mo2_dialogs(profiles)
            self.assertTrue(profiles.property("_eldenRingSaveUiInjected"))
            with mock.patch.object(Tool, "_dialog_ui_enabled", return_value=False):
                self.tool._refresh_mo2_dialogs(profiles)
            self.assertFalse(profiles.property("_eldenRingSaveUiInjected"))
            self.tool._refresh_mo2_dialogs(wizard.dialog)
            self.tool._refresh_mo2_dialogs()
            # a dialog that is not shown or already being refreshed is left alone
        gone = mock.Mock()
        gone.isVisible.side_effect = RuntimeError("deleted")
        self.tool._refresh_mo2_dialogs(gone)
        hidden = QDialog()
        self.addCleanup(hidden.deleteLater)
        self.tool._refresh_mo2_dialogs(hidden)

    def test_a_refresh_that_fails_is_logged(self):
        wizard = Wizard()
        self.addCleanup(wizard.dialog.deleteLater)
        with mock.patch.object(QDialog, "isVisible", return_value=True), \
                mock.patch.object(Tool, "_sync_profile_input_dialog", side_effect=RuntimeError("odd")), \
                mock.patch.object(save_isolation, "qInfo") as info:
            self.tool._refresh_mo2_dialogs(wizard.dialog)
        self.assertTrue(any("dialog refresh failed" in call[0][0] for call in info.call_args_list))

    def test_the_sync_of_the_create_page_without_its_checkbox_or_for_another_game(self):
        self.tool._sync_create_instance_dialog(QDialog())
        wizard = self.make(game="Skyrim")
        wizard.save_checkbox.setObjectName("profileSavesCheckbox")
        wizard.dialog.setProperty("_eldenRingSaveUiInjected", True)
        self.tool._sync_create_instance_dialog(wizard.dialog)
        self.assertFalse(wizard.dialog.property("_eldenRingSaveUiInjected"))


class QueuedCopies(PendingModes):
    def test_every_answer_of_the_copy_is_logged(self):
        for result, word in (("global", "Steam saves directly"), ("identical", "same save"),
                             ("same", "no copy was needed")):
            with self.subTest(result=result):
                self.tool = type(self.tool)()
                self.assertTrue(self.tool.init(self.organizer))
                with mock.patch.object(Tool, "_read_pending_modes", return_value=[self.item()]), \
                        mock.patch.object(Tool, "_write_pending_modes"), \
                        mock.patch.object(Tool, "_copy_queued_save_to_profile", return_value=result), \
                        mock.patch.object(save_isolation, "qInfo") as info:
                    self.tool._apply_pending_mode_to_active_profile()
                self.assertTrue(any(word in call[0][0] for call in info.call_args_list), result)
