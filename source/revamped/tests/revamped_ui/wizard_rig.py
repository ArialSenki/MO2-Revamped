"""A BAIN wizard dialog around a real interpreter and script, with a
managed game of the test's own. exec() is replaced: nothing is ever shown."""

from __future__ import annotations

import tempfile
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import Qt
from PyQt6.QtWidgets import QDialog

from installer_wizard import dialog, runner
from wizard.runner import WizardRunnerState


class Game:
    def __init__(self, version: str = "1.0.0"):
        self._version = version

    def version(self):
        # the MO2 plugin's own, never the game's
        return mobase.VersionInfo("1.5.0")

    def gameVersion(self) -> str:
        return self._version

    def gameName(self) -> str:
        return "Test Game"


class Extender:
    def __init__(self, installed: bool = True, version: str = "2.0.0"):
        self.installed = installed
        self.extender = version

    def isInstalled(self) -> bool:
        return self.installed

    def getExtenderVersion(self) -> str:
        return self.extender


class Organizer:
    def __init__(self, game_version="1.0.0", extender: Extender | None = None):
        self.game = Game(game_version)
        self.extender = extender

    def managedGame(self):
        return self.game

    def gameFeatures(self):
        features = mock.Mock()
        features.gameFeature.side_effect = (
            lambda kind: self.extender if kind is mobase.ScriptExtender else None)
        return features


def make_tree(subpackages: dict[str, list[str]]):
    """The archive: each sub-package with an INI Tweaks folder (so MO2 takes it
    as one) and its files."""
    tree = mobase.private.makeTree()
    for name, files in subpackages.items():
        tree.addDirectory(f"{name}/INI Tweaks")
        for file in files:
            tree.addFile(f"{name}/{file}")
    tree.addFile("wizard.txt")
    return tree


class Rig:
    def __init__(self, script: str, subpackages: dict[str, list[str]], organizer=None,
                 images=None, options=None, name="Mod"):
        self.folder = Path(tempfile.mkdtemp(prefix="wiz test é "))
        self.script = self.folder / "wizard.txt"
        self.script.write_text(script, encoding="utf-8-sig")
        self.organizer = organizer or Organizer()
        self.interpreter = runner.make_interpreter(make_tree(subpackages), self.organizer)
        context = self.interpreter.make_top_level_context(self.script, WizardRunnerState())
        self.guess = mobase.GuessedString(name)
        self.dialog = dialog.WizardInstallerDialog(
            self.organizer, self.interpreter, context, self.guess, images or {},
            options or {}, None)
        with mock.patch.object(QDialog, "exec", return_value=0):
            self.dialog.exec()

    def page(self):
        return self.dialog._stack.currentWidget()

    def next(self):
        self.dialog.nextClicked()
        return self.page()

    def back(self):
        self.dialog.previousClicked()
        return self.page()

    def choose(self, *names: str) -> None:
        page = self.page()
        if page._many:
            for row in range(page.options.count()):
                item = page.options.item(row)
                item.setCheckState(Qt.CheckState.Checked if item.text() in names
                                   else Qt.CheckState.Unchecked)
        else:
            for row in range(page.options.count()):
                if page.options.item(row).text() == names[0]:
                    page.options.setCurrentRow(row)
