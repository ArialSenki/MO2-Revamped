"""The BAIN wizard plugin around the dialog (installer_wizard/installer.py) and
the manager the interpreter asks about MO2 (installer_wizard/runner.py), with
fake organizers and managers over real folders. The dialog is a stand-in: nothing
is shown and no program is started."""

from __future__ import annotations

import io
import shutil
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtWidgets import QDialog
from wizard.tweaks import WizardINISetting, WizardINISettingEdit

from installer_wizard import dialog as dialog_module
from installer_wizard import installer as installer_module
from installer_wizard import runner

from wizard_rig import make_tree

VALID = mobase.ModDataChecker.CheckReturn.VALID


class Checker:
    def __init__(self, valid=()):
        self.valid = set(valid)

    def dataLooksValid(self, entry):
        return VALID if entry.name() in self.valid else mobase.ModDataChecker.CheckReturn.INVALID


class Dir:
    def __init__(self, path, name="Data"):
        self.path, self.name = path, name

    def dirName(self):
        return self.name

    def absoluteFilePath(self, relative):
        return str(Path(self.path) / relative)


class Game:
    def __init__(self, root, version="1.0.0"):
        self.root, self.version = root, version

    def gameVersion(self):
        return self.version

    def dataDirectory(self):
        return Dir(Path(self.root) / "Data")


class Extender:
    def __init__(self, version):
        self.version = version

    def getExtenderVersion(self):
        return self.version


class Plugins:
    def __init__(self):
        self.order = {"A.esp": 3}
        self.states = {"A.esp": mobase.PluginState.ACTIVE, "B.esp": mobase.PluginState.INACTIVE}

    def loadOrder(self, name):
        return self.order.get(name, -1)

    def state(self, name):
        return self.states.get(name, mobase.PluginState.MISSING)


class Organizer:
    def __init__(self, root, checker=None, extender=None):
        self.root = root
        self.checker = checker
        self.extender = extender
        (root / "Data").mkdir(exist_ok=True)
        self.game = Game(root)
        self.plugins = Plugins()
        self.found = {}
        self.settings = {}
        self.enabled = set()

    def managedGame(self):
        return self.game

    def gameFeatures(self):
        features = mock.Mock()
        features.gameFeature.side_effect = lambda kind: {
            mobase.ModDataChecker: self.checker, mobase.ScriptExtender: self.extender}.get(kind)
        return features

    def pluginList(self):
        return self.plugins

    def findFiles(self, parent, wanted):
        # as MO2: the filter gets each file's name, the answer is full paths
        self.last_search = parent
        return [f for f in self.found.get(parent, []) if wanted(Path(f).name)]

    def pluginSetting(self, plugin, key):
        return self.settings.get(key, {"priority": 120, "enabled": True}.get(key))

    def isPluginEnabled(self, name):
        return name in self.enabled


class Case(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Wiz ñ "))
        self.addCleanup(shutil.rmtree, self.root, True)


class SubPackage(Case):
    def test_lists_every_file_path(self):
        tree = make_tree({"00 Core": ["core.esp", "meshes/a.nif"]})
        package = runner.MO2SubPackage(tree.find("00 Core"))
        self.assertEqual(package.name, "00 Core")
        self.assertEqual(sorted(f.replace("\\", "/") for f in package.files),
                         ["00 Core/INI Tweaks", "00 Core/core.esp", "00 Core/meshes", "00 Core/meshes/a.nif"])

    def test_severity_prints_to_stderr(self):
        err = io.StringIO()
        with redirect_stderr(err):
            runner.MO2SeverityContext(None).warning("cuidado ñ")
        self.assertEqual(err.getvalue(), "cuidado ñ\n")


class Manager(Case):
    def manager(self, tree, **kwargs):
        self.org = Organizer(self.root, **kwargs)
        return runner.MO2ManagerModInterface(tree, self.org)

    def test_subpackages(self):
        tree = mobase.private.makeTree()
        for path in ("00 Core/a.esp", "01 Valid/b.esp", "02 Tweaks/INI Tweaks/x.ini", "03 Plain/INI/y.ini",
                     "04 Docs/readme.txt", "05 Documentation/r.txt", "Docs/r.txt", "06 Other/z.txt",
                     "x Docs/r.txt", "Loose/q.txt"):
            tree.addFile(path)
        tree.addFile("wizard.txt")
        names = lambda m: [p.name for p in m.subpackages]
        self.assertEqual(names(self.manager(tree, checker=Checker({"01 Valid"}))),
                         ["01 Valid", "02 Tweaks", "03 Plain", "04 Docs", "05 Documentation"])
        # without a data checker only INI folders and numbered docs count
        self.assertEqual(names(self.manager(tree)), ["02 Tweaks", "03 Plain", "04 Docs", "05 Documentation"])

    def test_versions(self):
        manager = self.manager(mobase.private.makeTree())
        self.assertEqual(manager.compareGameVersion("0.9"), 1)
        self.assertEqual(manager.compareGameVersion("1.0.0"), 0)
        self.assertEqual(manager.compareGameVersion("2.0"), -1)
        self.assertEqual(manager.compareSEVersion("1.0"), 1)  # no script extender
        manager = self.manager(mobase.private.makeTree(), extender=Extender("2.0.0"))
        self.assertEqual(manager.compareSEVersion("1.0"), 1)
        self.assertEqual(manager.compareSEVersion("2.0.0"), 0)
        self.assertEqual(manager.compareSEVersion("3.0"), -1)
        self.assertEqual(manager.compareGEVersion("1"), 1)
        self.assertEqual(manager.compareWBVersion("1"), 1)

    def test_plugins(self):
        manager = self.manager(mobase.private.makeTree())
        self.assertEqual(manager.getPluginLoadOrder("A.esp"), 3)
        self.assertEqual(manager.getPluginLoadOrder("none.esp"), -1)
        self.assertEqual(manager.getPluginLoadOrder("none.esp", 99), 99)
        self.assertEqual(manager.getPluginLoadOrder("A.esp", 99), 3)
        self.assertEqual(manager.getPluginStatus("A.esp"), 2)
        self.assertEqual(manager.getPluginStatus("B.esp"), 0)
        self.assertEqual(manager.getPluginStatus("none.esp"), -1)

    def test_files(self):
        manager = self.manager(mobase.private.makeTree())
        data = self.root / "Meshes ñ"  # next to Data
        data.mkdir()
        (data / "a.nif").write_bytes(b"x")
        # a path that leaves the game's Data folder is looked up on the disk
        self.assertTrue(manager.dataFileExists("..\\Meshes ñ\\a.nif"))
        self.assertFalse(manager.dataFileExists("..\\Meshes ñ\\b.nif"))
        self.assertEqual(manager.getFilename("..\\Meshes ñ\\a.nif"), "a.nif")
        self.assertEqual(manager.getFilename("..\\Meshes ñ"), "")
        self.assertEqual(manager.getFolder("..\\Meshes ñ"), "Meshes ñ")
        self.assertEqual(manager.getFolder("..\\Meshes ñ\\a.nif"), "")
        self.assertEqual(manager.getFolder("..\\gone"), "")
        self.assertEqual(manager.getFilename("..\\gone"), "")
        # others go through the VFS
        self.org.found[""] = [str(self.root / "OtherPlugin.esp"), str(self.root / "[Patch] Plugin.esp")]
        self.org.found["Sub"] = [str(data / "a.nif")]
        # a file whose name only ends the same is another file
        self.assertFalse(manager.dataFileExists("plugin.esp"))
        self.org.found[""].append(str(self.root / "Plugin.esp"))
        self.assertTrue(manager.dataFileExists("plugin.esp"))
        self.assertTrue(manager.dataFileExists("[patch] plugin.esp"))
        self.assertTrue(manager.dataFileExists("Sub/A.nif", "plugin.esp"))
        self.assertFalse(manager.dataFileExists("plugin.esp", "missing.esp"))
        self.assertEqual(self.org.last_search, "")
        self.assertEqual(manager.getFilename("Sub/A.nif"), "a.nif")
        self.assertEqual(manager.getFilename("missing.esp"), "")
        self.assertTrue(manager.dataFileExists())

    def test_make_interpreter(self):
        org = Organizer(self.root)
        interpreter = runner.make_interpreter(make_tree({"00 Core": ["core.esp"]}), org)
        self.assertTrue(hasattr(interpreter, "make_top_level_context"))


class FakeMod:
    def __init__(self, settings=None):
        self.settings = dict(settings or {})
        self.cleared = 0

    def pluginSettings(self, name):
        return dict(self.settings)

    def clearPluginSettings(self, name):
        self.cleared += 1
        self.settings.clear()

    def setPluginSetting(self, name, key, value):
        self.settings[key] = value


class FakeDialog:
    """The window as install() uses it, with the user's answers set by the test."""

    instances = []
    configure = None

    def __init__(self, organizer, interpreter, context, name, images, options, parent):
        self.args = (organizer, interpreter, context, name, images, options, parent)
        self.scriptButtonClicked = mock.Mock()
        self.result = QDialog.DialogCode.Accepted
        self.manual = False
        self.chosen = ["00 Core"]
        self.rename = {}
        self.enabled = {}
        self.ini = {}
        self.options = {"Pick one": ["High"]}
        FakeDialog.instances.append(self)
        if FakeDialog.configure:
            FakeDialog.configure(self)

    def exec(self):
        return self.result

    def name(self):
        return "Chosen ñ"

    def subpackages(self):
        return self.chosen

    def renames(self):
        return self.rename

    def plugins(self):
        return self.enabled

    def tweaks(self):
        return self.ini

    def selectedOptions(self):
        return self.options

    def isManualRequested(self):
        return self.manual


class Installer(Case):
    def setUp(self):
        super().setUp()
        self.org = Organizer(self.root, checker=Checker())
        self.plugin = installer_module.WizardInstaller()
        self.plugin.init(self.org)

    def test_info_and_settings(self):
        plugin = self.plugin
        self.assertEqual(plugin.name(), "BAIN Wizard Installer")
        self.assertTrue(plugin.localizedName() and plugin.description())
        self.assertEqual(plugin.author(), "Holt59")
        self.assertEqual(plugin.version().canonicalString()[:5], "1.0.2")
        self.assertTrue(plugin.isActive())
        self.assertEqual(plugin.priority(), 120)
        self.assertFalse(plugin.isManualInstaller())
        self.assertEqual([s.key for s in plugin.settings()], ["enabled", "prefer_fomod", "prefer_omod", "priority"])

    def test_start_reads_the_saved_choices(self):
        self.plugin.onInstallationStart("a.7z", False, None)
        self.assertEqual(self.plugin._installerOptions, {})
        self.assertFalse(self.plugin._installerUsed)
        mod = FakeMod({
            "select0-description": "Pick one", "select0-option1": "Low", "select0-option0": "High",
            "select1-description": "Pick ñ", "select2-option0": "orphan", "other": "x",
        })
        self.plugin.onInstallationStart("a.7z", True, mod)
        self.assertEqual(self.plugin._installerOptions, {"Pick one": ["High", "Low"], "Pick ñ": []})

    def test_end_saves_the_choices_only_after_a_wizard_install(self):
        mod = FakeMod({"old": 1})
        self.plugin._installerOptions = {"Pick one": ["High"], "Two": []}
        self.plugin._installerUsed = True
        for result, used, new in ((mobase.InstallResult.FAILED, True, mod), (mobase.InstallResult.SUCCESS, False, mod),
                                  (mobase.InstallResult.SUCCESS, True, None)):
            self.plugin._installerUsed = used
            self.plugin.onInstallationEnd(result, new)
            self.assertEqual(mod.cleared, 0)
        self.plugin._installerUsed = True
        self.plugin.onInstallationEnd(mobase.InstallResult.SUCCESS, mod)
        self.assertEqual(mod.settings, {"select0-description": "Pick one", "select0-option0": "High",
                                        "select1-description": "Two"})

    def test_fomod_flag(self):
        self.assertFalse(self.plugin._hasFomodInstaller())
        self.org.enabled = {"Fomod Installer"}
        self.assertTrue(self.plugin._hasFomodInstaller())

    def test_entries_to_extract(self):
        tree = make_tree({"00 Core": ["a.PNG", "b.jpg", "c.txt", "d.ini", "e.esp"]})
        names = sorted(e.name() for e in self.plugin._getEntriesToExtract(tree))
        self.assertEqual(names, ["a.PNG", "b.jpg", "d.ini"])
        self.assertEqual([e.name() for e in self.plugin._getEntriesToExtract(tree, ["esp"])], ["e.esp"])

    def test_archive_support(self):
        plugin = self.plugin
        self.assertFalse(plugin.isArchiveSupported(mobase.private.makeTree()))
        self.assertTrue(plugin.isArchiveSupported(make_tree({"00 Core": ["a.esp"]})))
        nested = mobase.private.makeTree()
        nested.addFile("Mod/wizard.txt")
        self.assertTrue(plugin.isArchiveSupported(nested))
        two = mobase.private.makeTree()
        two.addFile("A/wizard.txt")
        two.addFile("B/x.txt")
        self.assertFalse(plugin.isArchiveSupported(two))
        # a single folder that has no wizard
        lone = mobase.private.makeTree()
        lone.addFile("Mod/x.txt")
        self.assertFalse(plugin.isArchiveSupported(lone))
        # a single file that is not a wizard
        single = mobase.private.makeTree()
        single.addFile("x.txt")
        self.assertFalse(plugin.isArchiveSupported(single))

    def test_archive_support_with_fomod(self):
        tree = make_tree({"00 Core": ["a.esp"]})
        tree.addFile("fomod/ModuleConfig.xml")
        self.assertTrue(self.plugin.isArchiveSupported(tree))  # no FOMOD installer to prefer
        self.org.enabled = {"Fomod Installer"}
        self.org.settings["prefer_fomod"] = True
        self.assertFalse(self.plugin.isArchiveSupported(tree))
        self.org.settings["prefer_fomod"] = False
        self.assertTrue(self.plugin.isArchiveSupported(tree))

    # --- install -------------------------------------------------------------

    def archive(self):
        tree = make_tree({"00 Core": ["core.esp", "pic.png", "Cfg/Game.ini"], "01 High": ["high.esp", "sub/h.jpg", "Cfg/Game.ini"]})
        return tree

    def prepare(self, tree=None, paths=None):
        """An install() with fake extraction: every extracted file is made on disk."""
        tree = tree if tree is not None else self.archive()
        self.extracted = []
        out = self.root / "out"
        out.mkdir(exist_ok=True)

        def extract(entries, silent):
            self.extracted = list(entries)
            made = []
            for i, entry in enumerate(entries):
                path = out / f"{i}_{entry.name()}"
                if entry.name() == "wizard.txt":
                    path.write_text("Return\n", encoding="utf-8")
                else:
                    path.write_text("; from " + entry.path().replace(chr(92), "/") + chr(10) + "set a to 1" + chr(10),
                                    encoding="utf-8")
                made.append(str(path))
            return paths(made) if paths else made

        created = {}

        def create_file(entry):
            path = self.root / "made" / entry.path().replace("/", "_").replace("\\", "_")
            path.parent.mkdir(exist_ok=True)
            created[entry.path()] = path
            return str(path)

        self.created = created
        manager = mock.Mock()
        manager.extractFiles.side_effect = extract
        manager.createFile.side_effect = create_file
        FakeDialog.instances = []
        patcher = mock.patch.multiple(installer_module.WizardInstaller, _manager=lambda s: manager,
                                      _parentWidget=lambda s: None)
        patcher.start()
        self.addCleanup(patcher.stop)
        patch_dialog = mock.patch.object(dialog_module, "WizardInstallerDialog", FakeDialog)
        patch_dialog.start()
        self.addCleanup(patch_dialog.stop)
        # the test tree refuses to replace a file that exists, as MO2's does not
        original = mobase.IFileTree.addFile

        def add_file(tree_, path, replace_if_exists=False):
            existing = tree_.find(path)
            if replace_if_exists and existing is not None:
                existing.detach()
            return original(tree_, path, replace_if_exists)

        mobase.IFileTree.addFile = add_file
        self.addCleanup(setattr, mobase.IFileTree, "addFile", original)
        self.plugin._installerOptions = {}
        self.name = mobase.GuessedString("Mod")
        return tree

    def name_text(self):
        return "Chosen ñ" if "Chosen ñ" in self.name.variants() else "Mod"

    def install(self, tree):
        return self.plugin.install(self.name, tree, "1.0", 5)

    def test_not_attempted(self):
        tree = self.prepare(mobase.private.makeTree())
        self.assertIs(self.install(tree), mobase.InstallResult.NOT_ATTEMPTED)
        tree = self.prepare()
        self.org.checker = None
        self.assertIs(self.install(tree), mobase.InstallResult.NOT_ATTEMPTED)

    def test_failed_extraction(self):
        tree = self.prepare(paths=lambda made: made[:-1])
        self.assertIs(self.install(tree), mobase.InstallResult.FAILED)

    def answer(self, function):
        FakeDialog.configure = staticmethod(function)
        self.addCleanup(setattr, FakeDialog, "configure", None)

    def test_cancel_and_manual(self):
        tree = self.prepare()
        self.answer(lambda dlg: setattr(dlg, "result", QDialog.DialogCode.Rejected))
        self.assertIs(self.install(tree), mobase.InstallResult.CANCELED)
        self.assertEqual(str(self.name_text()), "Mod")

        def manual(dlg):
            dlg.result = QDialog.DialogCode.Rejected
            dlg.manual = True

        self.answer(manual)
        self.assertIs(self.install(tree), mobase.InstallResult.MANUAL_REQUESTED)
        self.assertEqual(str(self.name_text()), "Chosen ñ")

    def test_script_button_opens_the_script(self):
        tree = self.prepare()
        self.install(tree)
        dlg = FakeDialog.instances[-1]
        callback = dlg.scriptButtonClicked.connect.call_args[0][0]
        with mock.patch("os.startfile", create=True) as start:
            callback()
        self.assertTrue(start.call_args[0][0].endswith("wizard.txt"))

    def test_the_dialog_gets_the_images_but_not_the_ini_files(self):
        tree = self.prepare()
        self.install(tree)
        images = FakeDialog.instances[-1].args[4]
        self.assertEqual(sorted(str(k).replace("\\", "/") for k in images),
                         ["00 Core/pic.png", "01 High/sub/h.jpg"])

    def test_images_of_an_archive_with_a_top_folder(self):
        # the script names them from its own folder, not from the archive's
        tree = mobase.private.makeTree()
        for path in ("Mod/wizard.txt", "Mod/00 Core/core.esp", "Mod/images/a.png", "Mod/images/b.INI"):
            tree.addFile(path)
        self.prepare(tree)
        self.install(tree)
        images = FakeDialog.instances[-1].args[4]
        self.assertEqual([str(k).replace("\\", "/") for k in images], ["images/a.png"])

    def tweaked(self, files, ini, chosen=("00 Core",)):
        """The INI files install() makes: their path in the mod and their text."""
        tree = self.prepare(make_tree({"00 Core": list(files)}))

        def choose(dlg):
            dlg.chosen, dlg.ini = list(chosen), ini

        self.answer(choose)
        self.result = self.install(tree)
        return {k.replace("\\", "/"): v.read_text(encoding="utf-8") for k, v in self.created.items()}

    def test_tweaks_of_a_file_that_is_not_an_ini(self):
        # only images and .ini files are extracted before the questions
        made = self.tweaked(["cfg/Mod.cfg"], {"cfg/Mod.cfg": [WizardINISettingEdit("cfg/Mod.cfg", "S", "k", 1)]})
        self.assertEqual(made, {"cfg/Mod.cfg": "; from cfg/Mod.cfg\nset a to 1\n\n[S]\nk = 1\n"})

    def test_a_file_that_cannot_be_extracted_fails_the_install(self):
        tree = self.prepare(make_tree({"00 Core": ["Mod.cfg"]}),
                            paths=lambda made: made if len(made) > 1 or made[0].endswith("wizard.txt") else [])
        self.answer(lambda dlg: setattr(dlg, "ini", {"Mod.cfg": [WizardINISettingEdit("Mod.cfg", "S", "k", 1)]}))
        self.assertIs(self.install(tree), mobase.InstallResult.FAILED)

    def test_one_file_named_in_several_ways(self):
        both = [WizardINISettingEdit("New.ini", "S", "a", 1), WizardINISettingEdit("new.ini", "S", "b", 2)]
        # the state gives every tweak of a file under each spelling of its name
        made = self.tweaked([], {
            "New.ini": both, "new.ini": both,
            "INI Tweaks/NEW.ini": [WizardINISettingEdit("INI Tweaks/NEW.ini", "S", "c", 3)],
        })
        self.assertEqual(made, {"INI Tweaks/New.ini": "[S]\na = 1\nb = 2\nc = 3"})

    def test_tweaks_of_a_file_in_ini_tweaks_named_without_the_folder(self):
        made = self.tweaked(["INI Tweaks/Mine.ini"], {"Mine.ini": [WizardINISettingEdit("Mine.ini", "S", "k", 1)]})
        self.assertEqual(made, {"INI Tweaks/Mine.ini": "; from 00 Core/INI Tweaks/Mine.ini\nset a to 1\n\n[S]\nk = 1\n"})

    def test_accepted_builds_the_tree(self):
        tree = self.prepare()

        def choose(dlg):
            dlg.chosen = ["00 Core", "01 High", "99 Missing"]
            dlg.rename = {"core.esp": "core2.esp", "nope.esp": "x.esp"}
            dlg.enabled = {"high.esp": False, "core2.esp": True, "ghost.esp": False}
            dlg.ini = {
                "Cfg/Game.ini": [WizardINISettingEdit("Cfg/Game.ini", "set", "a", 2, "c")],
                "Other ñ.ini": [WizardINISettingEdit("Other ñ.ini", "S", "a", 1),
                                WizardINISetting("Other ñ.ini", "S", "b")],
                "INI Tweaks/Mine.ini": [WizardINISettingEdit("INI Tweaks/Mine.ini", "set", "x", 1)],
            }

        self.answer(choose)
        result = self.install(tree)
        paths = sorted(e.path().replace("\\", "/") for e in self._walk(result))
        self.assertIn("core2.esp", paths)
        self.assertIn("optional/high.esp", paths)
        self.assertNotIn("core.esp", paths)
        self.assertEqual(str(self.name_text()), "Chosen ñ")
        self.assertTrue(self.plugin._installerUsed)
        self.assertEqual(self.plugin._installerOptions, {"Pick one": ["High"]})
        # the tweak of a file the archive had is merged into it; the others are new files in INI Tweaks
        made = {k.replace("\\", "/"): v for k, v in self.created.items()}
        self.assertIn("Cfg/Game.ini", made)
        # the file the archive had is the one of the sub-package that won
        self.assertTrue(made["Cfg/Game.ini"].read_text().startswith("; from 01 High/Cfg/Game.ini" + chr(10)))
        self.assertIn("INI Tweaks/Other ñ.ini", made)
        self.assertIn("INI Tweaks/Mine.ini", made)
        self.assertEqual(made["INI Tweaks/Other ñ.ini"].read_text(), "[S]\na = 1\n# b - disabled")
        self.assertEqual(made["INI Tweaks/Mine.ini"].read_text(), "; Generated by Mod Organizer 2 via Wizard\nset x to 1")

    def _walk(self, tree):
        found = []

        def visit(path, entry):
            if entry.isFile():
                found.append(entry)
            return mobase.IFileTree.WalkReturn.CONTINUE

        tree.walk(visit, "/")
        return found


if __name__ == "__main__":
    unittest.main()
