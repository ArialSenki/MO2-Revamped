"""The save tool's card in MO2's new-instance wizard (eldenring_mo2_tools/
save_isolation.py): a stand-in wizard page with the widgets MO2 names, the card
built into it, its switches and lists, and what it queues when the wizard is
accepted. Nothing is shown; the tool's confirmations are answered by the test."""

from __future__ import annotations

import unittest
from pathlib import Path
from unittest import mock

from PyQt6.QtCore import QCoreApplication
from PyQt6.QtWidgets import (
    QCheckBox,
    QCommandLinkButton,
    QComboBox,
    QDialog,
    QLabel,
    QLineEdit,
    QVBoxLayout,
    QWidget,
)

from eldenring_mo2_tools import save_isolation

from test_cov_tools_save_routes import ACCOUNT, ToolCase, write

Tool = save_isolation.EldenRingMo2SaveIsolation


class Wizard:
    """MO2's new-instance dialog as the tool sees it."""

    def __init__(self, game="Elden Ring", location="", base="", profiles="", advanced=None):
        self.dialog = QDialog()
        self.dialog.setProperty("mo2RevampedFitsPages", True)
        outer = QVBoxLayout(self.dialog)
        self.container = QWidget(self.dialog)
        self.container.setLayout(QVBoxLayout())
        outer.addWidget(self.container)
        self.save_checkbox = QCheckBox("Elden Ring save mode", self.container)
        self.container.layout().addWidget(self.save_checkbox)
        for name in ("profileInisCheckbox", "archiveInvalidationCheckbox"):
            box = QCheckBox(name, self.container)
            box.setObjectName(name)
            box.setChecked(True)
            self.container.layout().addWidget(box)
        self.games = QWidget(self.dialog)
        self.games.setObjectName("games")
        self.games.setLayout(QVBoxLayout())
        outer.addWidget(self.games)
        self.buttons = {}
        self.pick(game)
        self.location = self.edit("location", location)
        self.base = self.edit("base", base)
        self.profiles = self.edit("profiles", profiles)
        if advanced is not None:
            self.advanced = QCheckBox(self.dialog)
            self.advanced.setObjectName("advancedPathOptions")
            self.advanced.setChecked(advanced)
            outer.addWidget(self.advanced)

    def edit(self, name, text):
        edit = QLineEdit(text, self.dialog)
        edit.setObjectName(name)
        self.dialog.layout().addWidget(edit)
        return edit

    def pick(self, game):
        for button in self.buttons.values():
            button.setChecked(False)
        if game not in self.buttons:
            button = QCommandLinkButton(game, self.games)
            button.setCheckable(True)
            self.games.layout().addWidget(button)
            self.buttons[game] = button
        self.buttons[game].setChecked(True)

    def find(self, kind, name):
        card = self.dialog.findChild(QWidget, Tool.CreateInstanceCardName)
        return card.findChild(kind, name)

    @property
    def mode(self):
        return self.find(QComboBox, f"{Tool.CreateInstanceCardName}_mode")

    @property
    def copy(self):
        return self.find(QCheckBox, Tool.CreateInstanceSaveCopyCheckboxName)

    @property
    def source(self):
        return self.find(QComboBox, Tool.CreateInstanceSaveSourceComboName)

    @property
    def named(self):
        return self.find(QCheckBox, Tool.CreateInstanceGameSaveProfileCheckboxName)

    @property
    def name_edit(self):
        return self.find(QLineEdit, Tool.CreateInstanceGameSaveProfileNameEditName)

    @property
    def status(self):
        return self.find(QLabel, Tool.CreateInstanceSaveStatusName)

    def type_box(self, suffix):
        card = self.dialog.findChild(QWidget, Tool.CreateInstanceCardName)
        return next((b for b in card.findChildren(QCheckBox) if b.property("saveSuffix") == suffix),
                    None)


class CardCase(ToolCase):
    def make(self, **kwargs) -> Wizard:
        wizard = Wizard(**kwargs)
        self.addCleanup(wizard.dialog.deleteLater)
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        return wizard

    def queued(self):
        return self.tool._read_pending_modes()

    def accept(self, wizard):
        self.tool._queue_created_instance_mode(wizard.dialog)
        return self.queued()

    def steam_save(self, name="ER0000.sl2"):
        return write(self.steam / ACCOUNT / name, b"save one")


class Card(CardCase):
    def test_the_card_starts_on_separate_saves_and_hides_the_native_options(self):
        wizard = self.make(game="Elden Ring", location=str(self.local / "inst"))
        self.assertEqual(wizard.dialog.property("_eldenRingSaveMode"), Tool.ProfileIsolated)
        self.assertEqual(wizard.mode.currentData(), Tool.ProfileIsolated)
        self.assertEqual(wizard.mode.count(), 3)
        self.assertTrue(wizard.save_checkbox.isChecked())
        self.assertFalse(wizard.dialog.findChild(QCheckBox, "profileInisCheckbox").isChecked())
        self.assertEqual(Tool._wizard_text_game, "eldenring")
        # Elden Ring offers all four save types, only the game's own is on
        self.assertEqual([wizard.type_box(s).isChecked() for s in (".sl2", ".co2", ".cnv", ".err")],
                         [True, False, False, False])
        self.assertFalse(wizard.copy.isEnabled())
        self.assertIn("No saves of the chosen types", wizard.status.text())
        wizard.dialog.finished.emit(0)
        self.assertIsNone(Tool._wizard_text_game)

    def test_nightreign_offers_two_save_types_and_its_own_default_name(self):
        wizard = self.make(game="Elden Ring Nightreign")
        self.assertIsNone(wizard.type_box(".cnv"))
        self.assertIsNone(wizard.type_box(".err"))
        self.assertIsNotNone(wizard.type_box(".co2"))
        wizard.named.setChecked(True)
        self.assertEqual(wizard.name_edit.text(), "Nightreign Save")
        self.assertTrue(wizard.name_edit.isEnabled())
        # the instance is Elden Ring's: Nightreign saves are not offered
        self.steam_save()
        wizard.copy.setChecked(False)
        self.tool._refresh_create_instance_save_sources(wizard.dialog)
        self.assertEqual(wizard.source.count(), 0)
        self.assertIn("only list saves of its own game", wizard.status.text())

    def test_saves_found_are_offered_and_copying_follows_the_switch(self):
        self.steam_save()
        wizard = self.make()
        self.assertEqual(wizard.source.count(), 1)
        self.assertTrue(wizard.copy.isEnabled())
        self.assertFalse(wizard.source.isEnabled())
        self.assertIn("1 save found.", wizard.status.text())
        wizard.copy.setChecked(True)
        self.assertTrue(wizard.source.isEnabled())
        data = wizard.source.currentData()
        self.assertEqual(Path(data[0]).name, "ER0000.sl2")
        self.assertEqual(data[1], f"{ACCOUNT}/ER0000.sl2")
        # a second save and a refresh keep the one that was chosen
        write(self.steam / "76561198000000002" / "ER0000.sl2")
        self.tool._refresh_create_instance_save_sources(wizard.dialog)
        self.assertEqual(wizard.source.count(), 2)
        wizard.source.setCurrentIndex(1)
        chosen = wizard.source.currentData()
        self.tool._refresh_create_instance_save_sources(wizard.dialog)
        self.assertEqual(wizard.source.currentData(), chosen)
        self.assertIn("saves found.", wizard.status.text())

    def test_every_save_type_off_says_so(self):
        wizard = self.make()
        wizard.type_box(".sl2").setChecked(False)
        self.assertEqual(self.tool._create_instance_save_suffixes(wizard.dialog), ())
        self.assertIn("Turn on a save type", wizard.status.text())
        wizard.type_box(".co2").setChecked(True)
        self.assertEqual(self.tool._create_instance_save_suffixes(wizard.dialog), (".co2",))

    def test_the_global_mode_asks_first_and_takes_the_named_profile_away(self):
        wizard = self.make()
        wizard.named.setChecked(True)
        global_index = wizard.mode.findData(Tool.GlobalShared)
        self.answers = [False]
        wizard.mode.setCurrentIndex(global_index)
        self.assertEqual(wizard.mode.currentData(), Tool.ProfileIsolated)
        self.assertEqual(wizard.dialog.property("_eldenRingSaveMode"), Tool.ProfileIsolated)
        self.answers = [True]
        wizard.mode.setCurrentIndex(global_index)
        self.assertEqual(wizard.dialog.property("_eldenRingSaveMode"), Tool.GlobalShared)
        self.assertFalse(wizard.named.isEnabled())
        self.assertFalse(wizard.named.isChecked())
        self.assertFalse(wizard.copy.isEnabled())
        self.assertFalse(wizard.save_checkbox.isChecked())
        self.assertIn("Global mode", wizard.find(QLabel, Tool.CreateInstanceGameSaveProfileNoteName).text())
        # back to a mode that keeps its own saves: no confirmation, native option on
        wizard.mode.setCurrentIndex(wizard.mode.findData(Tool.InstanceShared))
        self.assertTrue(wizard.save_checkbox.isChecked())
        self.assertTrue(wizard.named.isEnabled())

    def test_building_the_card_again_reuses_it_unless_the_game_changed(self):
        wizard = self.make(game="Elden Ring")
        card = wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName)
        wizard.dialog.setProperty("_eldenRingSaveMode", Tool.InstanceShared)
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        self.assertIs(wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName), card)
        self.assertEqual(wizard.mode.currentData(), Tool.InstanceShared)
        # a mode that is not one of ours is taken as the default
        wizard.dialog.setProperty("_eldenRingSaveMode", "nonsense")
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        self.assertEqual(wizard.mode.currentData(), Tool.ProfileIsolated)
        wizard.pick("Elden Ring Nightreign")
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        again = wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName)
        self.assertEqual(again.property("gameKey"), "nightreign")
        self.assertEqual(len(wizard.dialog.findChildren(QWidget, Tool.CreateInstanceCardName)), 1)

    def test_a_page_without_a_layout_gets_no_card(self):
        wizard = Wizard()
        bare = QWidget(wizard.dialog)
        wizard.save_checkbox.setParent(bare)
        self.tool._inject_create_instance_dialog(wizard.dialog, wizard.save_checkbox)
        self.assertIsNone(wizard.dialog.findChild(QWidget, Tool.CreateInstanceCardName))


class Queueing(CardCase):
    def test_the_simple_page_queues_the_profiles_folder_of_its_location(self):
        location = self.local / "Nueva instancia ñ"
        wizard = self.make(location=f"  {location}  ", advanced=False,
                           base="ignored", profiles="ignored")
        entries = self.accept(wizard)
        self.assertEqual(len(entries), 1)
        self.assertEqual(Path(entries[0]["profile_path"]), location / "profiles" / "Default")
        self.assertEqual(entries[0]["mode"], Tool.ProfileIsolated)
        self.assertEqual(entries[0]["save_formats"], "sl2")
        self.assertNotIn("save_source_path", entries[0])

    def test_the_advanced_page_resolves_its_base_and_profiles_fields(self):
        base = self.local / "Base ü"
        wizard = self.make(advanced=True, base=str(base), profiles="%BASE_DIR%/mis perfiles",
                           location="ignored")
        self.assertEqual(Path(self.accept(wizard)[0]["profile_path"]),
                         base / "mis perfiles" / "Default")
        wizard = self.make(advanced=True, base=str(base), profiles="relativos")
        self.assertEqual(Path(self.accept(wizard)[-1]["profile_path"]),
                         base / "relativos" / "Default")
        wizard = self.make(advanced=True, base=str(base), profiles="")
        self.assertEqual(Path(self.accept(wizard)[-1]["profile_path"]),
                         base / "profiles" / "Default")
        absolute = self.local / "Elsewhere"
        wizard = self.make(advanced=True, base=str(base), profiles=str(absolute))
        self.assertEqual(Path(self.accept(wizard)[-1]["profile_path"]), absolute / "Default")

    def test_an_unresolvable_path_queues_nothing(self):
        for kwargs in ({"advanced": False, "location": ""},
                       {"advanced": True, "base": "", "profiles": "relative"},
                       {"advanced": True, "base": "relative", "profiles": ""}):
            wizard = self.make(**kwargs)
            self.assertEqual(self.accept(wizard), [], kwargs)

    def test_a_page_without_the_path_fields_queues_nothing(self):
        wizard = self.make(advanced=True)
        wizard.profiles.setObjectName("other")
        self.assertEqual(self.accept(wizard), [])

    def test_a_dialog_for_another_game_or_without_a_mode_queues_nothing(self):
        wizard = self.make(game="Skyrim", location=str(self.local / "i"), advanced=False)
        self.assertEqual(self.accept(wizard), [])
        wizard = self.make(location=str(self.local / "i"), advanced=False)
        wizard.dialog.setProperty("_eldenRingSaveMode", "cloud")
        self.assertEqual(self.accept(wizard), [])

    def test_a_chosen_save_is_queued_with_its_relative_path(self):
        source = self.steam_save()
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        wizard.copy.setChecked(True)
        entry = self.accept(wizard)[0]
        self.assertEqual(Path(entry["save_source_path"]), source)
        self.assertEqual(entry["save_relative_path"], f"{ACCOUNT}/ER0000.sl2")

    def test_a_save_choice_that_is_not_valid_is_left_out_but_the_mode_is_kept(self):
        self.steam_save()
        for data in (("C:/x/ER0000.sl2", "../ER0000.sl2"), ("C:/x/ER0000.sl2", "ER0000.txt"),
                     ("C:/x/ER0000.sl2", "C:/abs/ER0000.sl2"), ("", "ER0000.sl2"), "nothing",
                     ("a",), None):
            wizard = self.make(location=str(self.local / "inst"), advanced=False)
            wizard.copy.setChecked(True)
            wizard.source.setItemData(0, data)
            entry = self.accept(wizard)[0]
            self.assertEqual(entry["mode"], Tool.ProfileIsolated, data)
            self.assertNotIn("save_source_path", entry, data)

    def test_a_copy_switch_that_is_off_or_disabled_queues_no_save(self):
        self.steam_save()
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        self.assertNotIn("save_source_path", self.accept(wizard)[0])
        wizard.copy.setChecked(True)
        wizard.copy.setEnabled(False)
        self.assertNotIn("save_source_path", self.accept(wizard)[0])

    def test_a_named_save_profile_is_queued_with_its_name_or_the_default(self):
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        wizard.named.setChecked(True)
        wizard.name_edit.setText("  Main run  ")
        self.assertEqual(self.accept(wizard)[0]["game_save_profile_name"], "Main run")
        wizard.name_edit.setText("   ")
        self.assertEqual(self.accept(wizard)[0]["game_save_profile_name"], "Elden Ring Save")
        wizard.name_edit.setText("badname")
        self.assertEqual(self.accept(wizard)[0]["game_save_profile_name"], "Elden Ring Save")

    def test_the_global_mode_never_queues_a_named_profile(self):
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        wizard.named.setChecked(True)
        wizard.name_edit.setText("Name")
        self.answers = [True]
        wizard.mode.setCurrentIndex(wizard.mode.findData(Tool.GlobalShared))
        entry = self.accept(wizard)[0]
        self.assertEqual(entry["mode"], Tool.GlobalShared)
        self.assertNotIn("game_save_profile_name", entry)

    def test_a_queue_that_cannot_be_written_is_a_log_line_not_an_error(self):
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        with mock.patch.object(Tool, "_queue_pending_mode", side_effect=OSError("disk full")):
            self.tool._queue_created_instance_mode(wizard.dialog)
        self.assertEqual(self.queued(), [])

    def test_accepting_the_wizard_queues_through_its_signal(self):
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        wizard.dialog.accepted.emit()
        self.assertEqual(len(self.queued()), 1)
        # the same instance twice keeps one entry
        wizard.dialog.accepted.emit()
        self.assertEqual(len(self.queued()), 1)

    def test_an_old_wizard_without_the_game_list_follows_the_open_instance(self):
        wizard = self.make(location=str(self.local / "inst"), advanced=False)
        wizard.games.setObjectName("notgames")
        self.assertEqual(len(self.accept(wizard)), 1)


if __name__ == "__main__":
    unittest.main()
