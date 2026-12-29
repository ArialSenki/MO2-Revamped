"""What the first coverage rounds left of after_game, deploy, launch, conflicts
and the game plugin: the folders and files that can't be read, the mods MO2
lists but a start leaves alone, the mod manager's paks that can't be moved,
and the plugin's callbacks when something under them fails."""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games import game_baldursgate3 as plugin_module
from basic_games.games.baldursgate3 import after_game, conflicts, deploy as deploy_module
from basic_games.games.baldursgate3 import launch as launch_module
from basic_games.games.baldursgate3 import loadorder
from paktools import meta_lsx, mod_pak, write_pak
import test_after_game as base
from test_plugin import NAME, UA, UB, PluginBase


def raising_for(original, names: set[str], error: Exception):
    """A replacement for a Path method that fails for the files in `names`."""

    def replacement(self, *args, **kwargs):
        if self.name in names:
            raise error
        return original(self, *args, **kwargs)

    return replacement


class Separator(base.Mod):
    def isSeparator(self) -> bool:
        return True


class Overwrite(base.Mod):
    def isOverwrite(self) -> bool:
        return True


class AfterGameGaps(unittest.TestCase):
    def setUp(self):
        self.base = Path(tempfile.mkdtemp(prefix="bg3-final-"))
        self.game = base.Game(self.base)
        self.organizer = base.Organizer(self.base)
        self.since = time.time() - 60
        self.warned: list[str] = []
        patcher = mock.patch.object(after_game, "log_warning", self.warned.append)
        patcher.start()
        self.addCleanup(patcher.stop)

    def tearDown(self):
        shutil.rmtree(self.base, ignore_errors=True)

    # the Script Extender's logs

    def test_a_log_that_cant_be_read_doesnt_hide_the_others(self):
        locked, open_ = self.base / "locked", self.base / "open"
        base.write(locked / "Extender.log", "[E] never read")
        base.write(open_ / "Extender.log", "[E] Script error in Mods/X/Bootstrap.lua")
        base.write(open_ / "Locked.log", "[E] a log another program holds")
        real = Path.read_text
        # the folder that can't be listed
        listing = Path.is_file

        def is_file(path):
            if path.parent == locked:
                raise PermissionError("denied")
            return listing(path)

        with mock.patch.object(Path, "is_file", is_file):
            self.assertEqual(
                after_game.se_errors([locked, open_], self.since),
                [
                    "Extender.log: [E] Script error in Mods/X/Bootstrap.lua",
                    "Locked.log: [E] a log another program holds",
                ],
            )
        # the log that can't be read
        with mock.patch.object(Path, "read_text", raising_for(real, {"Locked.log"}, OSError("in use"))):
            self.assertEqual(
                after_game.se_errors([open_], self.since),
                ["Extender.log: [E] Script error in Mods/X/Bootstrap.lua"],
            )

    # the mods' workspaces and paks

    def workspace(self, name: str, mod_class) -> base.Mod:
        mod = mod_class(name, self.base / "mods" / name)
        base.write(self.base / "mods" / name / "Work" / "Mods" / "Work" / "meta.lsx", "<save/>")
        self.organizer.mods[name] = mod
        return mod

    def test_workspace_names_come_from_real_mods_only(self):
        self.workspace("Sep", Separator)
        self.workspace("Over", Overwrite)
        self.workspace("My Mod", base.Mod)
        names = after_game.workspace_pak_names(self.organizer, self.game.overwrite_path)
        self.assertEqual(names, {"my_mod_work.pak"})

    def test_workspace_names_when_mo2_cant_list_the_mods(self):
        class Broken:
            def modList(self):
                raise RuntimeError("not ready")

        self.assertEqual(after_game.workspace_pak_names(Broken(), self.game.overwrite_path), set())
        self.assertIn("couldn't list the mods' workspaces: not ready", self.warned)

    def test_mod_holding_a_pak_skips_separators_and_survives_errors(self):
        for name, mod_class in (("Sep", Separator), ("Over", Overwrite), ("Real", base.Mod)):
            mod = mod_class(name, self.base / "mods" / name)
            base.write(self.base / "mods" / name / "X.pak", "x")
            self.organizer.mods[name] = mod
        self.assertEqual(after_game._mod_with_pak(self.organizer, "X.pak"), "Real")

        class Broken:
            def modList(self):
                raise RuntimeError("not ready")

        self.assertIsNone(after_game._mod_with_pak(Broken(), "X.pak"))
        self.assertIn("couldn't look for the mods' paks: not ready", self.warned)

    def test_free_name_goes_past_the_taken_ones(self):
        self.organizer.createMod("Camp")
        self.organizer.createMod("Camp (2)")
        self.assertEqual(after_game._free_mod_name(self.organizer, "Camp"), "Camp (3)")

    def test_new_paks_of_a_folder_that_cant_be_listed(self):
        base.write(self.game.overwrite_path / "Mods" / "A.pak", "x")
        with mock.patch.object(Path, "glob", side_effect=PermissionError("denied")):
            self.assertEqual(after_game.new_paks(self.game.overwrite_path, self.since), [])

    def test_a_version_that_cant_be_set_is_only_logged(self):
        mod = self.organizer.createMod("Camp")

        def refuse(version):
            raise RuntimeError("read only")

        mod.setVersion = refuse
        after_game._set_version(self.organizer, "Camp", {"version64": 36028797018963968 + 1})
        self.assertEqual(self.warned, ["couldn't give Camp its new version: read only"])

    # importing the paks of the run

    def test_an_owner_that_cant_take_the_pak_leaves_it_in_overwrite(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "first")
        after_game.import_paks(self.organizer, [mods / "A.pak"], str)
        base.write(mods / "A.pak", "again")
        with mock.patch.object(shutil, "move", side_effect=PermissionError("in use")):
            made = after_game.import_paks(self.organizer, [mods / "A.pak"], str)
        self.assertEqual(made, [])
        self.assertEqual((mods / "A.pak").read_text(), "again")
        self.assertTrue(any("couldn't update the mod A with A.pak" in w for w in self.warned))

    def test_a_mod_mo2_wont_make_leaves_the_pak_in_overwrite(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "x")
        self.organizer.createMod = lambda name: None
        self.assertEqual(after_game.import_paks(self.organizer, [mods / "A.pak"], str), [])
        self.assertTrue((mods / "A.pak").is_file())
        self.assertEqual(self.warned, ["couldn't make a mod for A.pak; it stays in Overwrite"])

    def test_a_pak_that_cant_move_into_its_new_mod(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "x")
        with mock.patch.object(shutil, "move", side_effect=PermissionError("in use")):
            self.assertEqual(after_game.import_paks(self.organizer, [mods / "A.pak"], str), [])
        self.assertTrue((mods / "A.pak").is_file())
        self.assertEqual(self.organizer.list.active, [])
        self.assertTrue(any("couldn't move A.pak into the mod A" in w for w in self.warned))

    def test_the_mod_is_made_even_when_its_info_cant_be_written(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "x")
        with mock.patch.object(after_game, "write_mod_info", side_effect=RuntimeError("disk full")):
            made = after_game.import_paks(self.organizer, [mods / "A.pak"], str)
        self.assertEqual(made, ["A"])
        self.assertTrue((self.base / "mods" / "A" / "A.pak").is_file())
        self.assertTrue(any("couldn't write what A.pak says of itself: disk full" in w for w in self.warned))

    def test_a_mod_mo2_cant_activate_is_named(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "x")
        # MO2 doesn't know the new mod after the refresh
        self.organizer.refresh = lambda: None
        after_game.import_paks(self.organizer, [mods / "A.pak"], str)
        self.assertEqual(self.organizer.list.active, [])
        self.assertIn("couldn't activate the mod A; activate it in the mod list", self.warned)

    def test_a_category_mo2_refuses_is_only_logged(self):
        mods = self.game.overwrite_path / "Mods"
        meta = meta_lsx("Better Camp", "c1", "BetterCamp", raw_description="")
        meta = meta.replace(
            b'<attribute id="UUID"', b'<attribute id="PublishHandle" type="uint64" value="4242"/><attribute id="UUID"'
        )
        write_pak(mods / "BetterCamp.pak", {"Mods/BetterCamp/meta.lsx": meta})

        def fetch(url):
            if "/tags" in url:
                return {"data": [{"name": "Category", "tags": ["Gameplay"]}]}
            if "/mods/4242" in url:
                return {"name": "Better Camp", "tags": [{"name": "Gameplay"}], "modfile": {"version": "2.0"}}
            return {"data": [{"id": 6715}]}

        def refuse(mod, name):
            raise RuntimeError("no such category")

        with mock.patch.object(base.Mod, "addCategory", refuse):
            made = after_game.import_paks(self.organizer, [mods / "BetterCamp.pak"], str, "KEY", fetch)
        self.assertEqual(made, ["Better Camp"])
        self.assertIn("couldn't give Better Camp the category Gameplay: no such category", self.warned)

    # what is done with them

    def test_a_choice_that_cant_be_kept_is_still_followed(self):
        mods = self.game.overwrite_path / "Mods"
        base.write(mods / "A.pak", "x")
        self.game.action = "ask"

        def refuse(key, value):
            raise RuntimeError("settings locked")

        self.game.set_setting = refuse
        after_game.finish_given_back(
            self.game, self.organizer, self.since, str, lambda g, t: ("add", True)
        )
        self.assertEqual(self.organizer.list.active, ["A"])
        self.assertIn("couldn't keep the choice: settings locked", self.warned)

    def test_the_recycle_bin_gets_the_pak_itself(self):
        from PyQt6.QtCore import QFile

        sent = []
        with mock.patch.object(QFile, "moveToTrash", lambda path: sent.append(path) or True):
            self.assertTrue(after_game._to_trash(self.base / "A.pak"))
        with mock.patch.object(QFile, "moveToTrash", lambda path: False):
            self.assertFalse(after_game._to_trash(self.base / "A.pak"))
        self.assertEqual(sent, [str(self.base / "A.pak")])

    def test_a_pak_that_cant_be_removed_is_named(self):
        pak = base.write(self.base / "A.pak", "x")
        informed: list[str] = []
        with mock.patch.object(after_game, "_to_trash", return_value=False), \
                mock.patch.object(Path, "unlink", side_effect=PermissionError("in use")), \
                mock.patch.object(after_game, "log_info", informed.append):
            after_game.remove_paks([pak])
        self.assertTrue(pak.is_file())
        self.assertEqual(self.warned, ["couldn't remove A.pak: in use"])
        self.assertEqual(informed, [])


class Question:
    """The dialog the game's mod manager's question is, answered by a test."""

    instances: list = []
    click = "add"

    class Icon:
        Question = 1

    class ButtonRole:
        AcceptRole, RejectRole, DestructiveRole = 0, 1, 2

    def __init__(self, parent=None):
        self.parent, self.buttons, self.text, self.more = parent, {}, "", ""
        Question.instances.append(self)

    def setIcon(self, icon):
        pass

    def setWindowTitle(self, title):
        self.title = title

    def setText(self, text):
        self.text = text

    def setInformativeText(self, text):
        self.more = text

    def addButton(self, label, role):
        button = object()
        self.buttons[role] = button
        return button

    def setDefaultButton(self, button):
        self.default = button

    def setEscapeButton(self, button):
        self.escape = button

    def setCheckBox(self, box):
        self.box = box

    def exec(self):
        self.box.setChecked(Question.remember)

    def clickedButton(self):
        return {"add": self.buttons[0], "overwrite": self.buttons[1], "remove": self.buttons[2], "none": None}[
            Question.click
        ]

    remember = False


class AskAboutPaksTest(unittest.TestCase):
    def ask(self, titles, click="add", remember=False):
        from PyQt6 import QtWidgets

        Question.instances, Question.click, Question.remember = [], click, remember
        with mock.patch.object(QtWidgets, "QMessageBox", Question):
            return after_game.ask_about_paks(types_game(), titles)

    def test_each_button_is_an_answer(self):
        self.assertEqual(self.ask(["A"], "add"), ("add", False))
        self.assertEqual(self.ask(["A"], "remove", remember=True), ("remove", True))
        self.assertEqual(self.ask(["A"], "overwrite"), ("overwrite", False))
        # closing the window is leaving them in Overwrite
        self.assertEqual(self.ask(["A"], "none"), ("overwrite", False))

    def test_the_mods_are_listed_up_to_fifteen(self):
        self.ask([f"Mod {i}" for i in range(20)])
        text = Question.instances[0].text
        self.assertIn("Mod 14", text)
        self.assertNotIn("Mod 15", text)
        self.assertTrue(text.endswith("and 5 more"))
        self.ask(["Only"])
        self.assertNotIn("more", Question.instances[0].text)
        self.assertIn("Only", Question.instances[0].text)


def types_game():
    class Game:
        main_window = None

    return Game()


class DeployGaps(PluginBase):
    def test_loose_folders_one_level_down_go_to_data(self):
        mod = self.tmp / "mod"
        base.write(mod / "Extra" / "Public" / "Loose" / "a.txt", "a")
        base.write(mod / "Extra" / "Notes" / "b.txt", "b")
        files = deploy_module.data_files([mod], self.tmp / "overwrite")
        self.assertEqual([f["path"] for f in files], ["Public/Loose/a.txt"])

    def junction(self, link: Path, target: Path) -> None:
        target.mkdir(parents=True, exist_ok=True)
        done = subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], capture_output=True)
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_a_junction_into_mo2s_own_state_isnt_the_users(self):
        state = self.tmp / "state"
        own = state / "deployed-mods"
        (own).mkdir(parents=True)
        (own / "Mine.pak").write_bytes(b"pak")
        mods = self.tmp / "docs" / "Mods"
        mods.parent.mkdir()
        self.junction(mods, own)
        self.assertEqual(deploy_module.user_paks(mods, state), [])
        # a junction to somewhere else is the user's folder
        elsewhere = self.tmp / "elsewhere"
        (elsewhere).mkdir()
        (elsewhere / "Theirs.pak").write_bytes(b"pak")
        other = self.tmp / "docs2" / "Mods"
        other.parent.mkdir()
        self.junction(other, elsewhere)
        self.assertEqual([p.name for p in deploy_module.user_paks(other, state)], ["Theirs.pak"])
        # a junction that can't be resolved isn't taken for theirs
        with mock.patch.object(os.path, "realpath", side_effect=OSError("broken")):
            self.assertEqual(deploy_module.user_paks(other, state), [])

    def test_user_paks_of_a_folder_that_cant_be_listed(self):
        mods = self.tmp / "Mods"
        mods.mkdir()
        (mods / "A.pak").write_bytes(b"pak")
        with mock.patch.object(Path, "iterdir", side_effect=PermissionError("denied")):
            self.assertEqual(deploy_module.user_paks(mods), [])

    def test_staging_the_users_paks_when_the_profile_cant_be_written(self):
        profile = self.tmp / "profile"
        staged = profile / deploy_module.USER_PAKS
        staged.mkdir(parents=True)
        (staged / "Gone.pak").write_bytes(b"old")
        with mock.patch.object(Path, "unlink", side_effect=PermissionError("in use")):
            self.assertEqual(deploy_module.stage_user_paks([], profile), [])
        self.assertTrue((staged / "Gone.pak").is_file())

    def test_a_pak_that_cant_be_copied_is_left_out(self):
        profile = self.tmp / "profile"
        theirs = self.tmp / "theirs"
        theirs.mkdir()
        for name in ("A.pak", "B.pak"):
            (theirs / name).write_bytes(b"pak")
        real = shutil.copy2

        def copy(src, dest, *a, **k):
            if Path(src).name == "A.pak":
                raise PermissionError("in use")
            return real(src, dest, *a, **k)

        with mock.patch.object(shutil, "copy2", copy):
            staged = deploy_module.stage_user_paks([theirs / "A.pak", theirs / "B.pak"], profile)
        self.assertEqual([p.name for p in staged], ["B.pak"])

    def test_native_mods_check_without_the_setting_or_with_an_error(self):
        class Game:
            def setting(self, key):
                return False

        self.assertFalse(deploy_module.needs_forced_loads(Game()))

        class Broken:
            def setting(self, key):
                raise RuntimeError("settings gone")

        warned = []
        with mock.patch.object(deploy_module, "log_warning", warned.append):
            self.assertFalse(deploy_module.needs_forced_loads(Broken()))
        self.assertEqual(warned, ["couldn't check the native mods: settings gone"])

    def test_modsettings_taken_back_in_the_odd_cases(self):
        self.install()
        self.assertFalse(deploy_module.take_back_modsettings(self.game))
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_text("<save>the game's</save>", encoding="utf-8")
        # the profile has none yet: the game's becomes its
        self.assertFalse(self.game.modsettings_path.exists())
        self.assertTrue(deploy_module.take_back_modsettings(self.game))
        self.assertIn("the game's", self.game.modsettings_path.read_text(encoding="utf-8"))
        # a copy that can't be written
        real.write_text("<save>changed again</save>", encoding="utf-8")
        warned = []
        with mock.patch.object(loadorder, "write", side_effect=PermissionError("in use")), \
                mock.patch.object(deploy_module, "log_warning", warned.append):
            self.assertFalse(deploy_module.take_back_modsettings(self.game))
        self.assertEqual(warned, ["couldn't take back the game's modsettings.lsx: in use"])
        self.assertIn("the game's", self.game.modsettings_path.read_text(encoding="utf-8"))

    def test_collected_copies_in_the_odd_cases(self):
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        since = after_game.now()
        collected = deploy_module.state_dir(self.game) / "collected"
        # a stamp folder without the game's file isn't a copy
        (collected / "20261206-000000-000").mkdir(parents=True)
        self.assertFalse(after_game.take_back_collected(self.game, since))
        # a newer copy that can't be written to the profile
        new = collected / "20261207-000000-000" / "profile" / "modsettings.lsx"
        new.parent.mkdir(parents=True)
        new.write_bytes(self.game.modsettings_path.read_bytes().replace(b"</save>", b"<!-- x --></save>"))
        warned = []
        with mock.patch.object(loadorder, "write", side_effect=PermissionError("in use")), \
                mock.patch.object(after_game, "log_warning", warned.append):
            self.assertFalse(after_game.take_back_collected(self.game, since))
        self.assertEqual(warned, ["couldn't take back the game's modsettings.lsx: in use"])


class LaunchWarnings(PluginBase):
    def test_a_pak_hidden_by_another_and_a_late_dependency_are_logged(self):
        self.install()
        # the same pak name in two mods: the higher one is the game's
        low = self.organizer.add_mod("Low", [])
        high = self.organizer.add_mod("High", [])
        mod_pak(low / "Patch.pak", "Low", UA)
        mod_pak(high / "Patch.pak", "High", UB)
        # two mods that need each other: one has to load late
        self.pak_mod("Ping", "10000000-0000-0000-0000-000000000011", deps=[("Pong", "10000000-0000-0000-0000-000000000012")])
        self.pak_mod("Pong", "10000000-0000-0000-0000-000000000012", deps=[("Ping", "10000000-0000-0000-0000-000000000011")])
        warned = []
        with mock.patch.object(launch_module, "log_warning", warned.append):
            self.assertTrue(self.run_game())
        self.assertIn(
            "Low: Patch.pak isn't loaded, High has a pak of the same name "
            "(the one the game gets); its module is left out of the load order",
            warned,
        )
        late = [w for w in warned if "which loads after it" in w]
        self.assertEqual(len(late), 1)
        self.assertRegex(late[0], r"^(Ping|Pong) needs (Pong|Ping), which loads after it$")


class PakListsReading(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-final-"))
        self.cache = conflicts.FileListCache(self.tmp / "files.json")
        self.addCleanup(shutil.rmtree, self.tmp, True)

    def test_the_cache_that_cant_be_saved_says_so(self):
        pak = write_pak(self.tmp / "A.pak", {"Public/x.txt": b"x"})
        self.cache.files(pak)
        warned = []
        with mock.patch.object(conflicts, "write_atomically", side_effect=PermissionError("in use")), \
                mock.patch.object(conflicts, "log_warning", warned.append):
            self.cache.save()
        self.assertEqual(len(warned), 1)
        self.assertIn("couldn't save the pak file list cache", warned[0])
        self.assertIn("in use", warned[0])

    def test_only_one_reading_at_a_time(self):
        release = threading.Event()
        busy = threading.Thread(target=release.wait, daemon=True)
        busy.start()
        conflicts._reading[id(self.cache)] = busy
        called = []
        try:
            conflicts._read_later(self.cache, [self.tmp / "A.pak"], on_done=lambda: called.append(1))
            self.assertIs(conflicts._reading[id(self.cache)], busy)
        finally:
            release.set()
            busy.join(5)
        self.assertEqual(called, [])

    def test_what_is_known_isnt_read_and_what_fails_is_left_for_later(self):
        known = write_pak(self.tmp / "Known.pak", {"Public/k.txt": b"x"})
        fine = write_pak(self.tmp / "Fine.pak", {"Public/f.txt": b"x"})
        broken = write_pak(self.tmp / "Broken.pak", {"Public/b.txt": b"x"})
        self.cache.files(known)
        reads = []
        real = self.cache.files

        def files(pak):
            reads.append(pak.name)
            if pak.name == "Broken.pak":
                raise RuntimeError("unreadable")
            return real(pak)

        self.cache.files = files
        refreshed = []
        conflicts._read_later(self.cache, [known, broken, fine], on_done=lambda: refreshed.append(1))
        conflicts._reading[id(self.cache)].join(10)
        self.assertEqual(reads, ["Broken.pak", "Fine.pak"])
        # MO2 refreshes because one was read
        self.assertEqual(refreshed, [1])
        self.assertTrue(self.cache.known(fine)[0])

    def test_a_refresh_that_fails_after_reading_is_only_logged(self):
        pak = write_pak(self.tmp / "A.pak", {"Public/x.txt": b"x"})
        warned = []

        def refresh():
            raise RuntimeError("MO2 is closing")

        with mock.patch.object(conflicts, "log_warning", warned.append):
            conflicts._read_later(self.cache, [pak], on_done=refresh)
            conflicts._reading[id(self.cache)].join(10)
        self.assertEqual(warned, ["couldn't ask MO2 to show the paks just read: MO2 is closing"])


class ArchiveContentsGaps(PluginBase):
    def test_paks_without_files_and_paks_outside_their_mod(self):
        self.install()
        empty = self.organizer.add_mod("Empty", [])
        empty.mkdir(parents=True, exist_ok=True)
        # only a meta.lsx: nothing the game reads
        write_pak(empty / "Empty.pak", {"Mods/Empty/meta.lsx": meta_lsx("Empty", UA)})
        full = self.pak_mod("Full", UB)
        mods = [["Empty", str(empty)], ["Full", str(full)]]
        launch = self.game.launch()
        launch.quick_plan()
        launch.read_in_background()
        launch._background.join(10)
        self.game.archiveContents(mods)
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        listed = [x["mod"] for x in self.game.archiveContents(mods) if "archive" in x]
        self.assertEqual(listed, ["Full"])
        # a pak the plan names under a mod whose folder it isn't under: its name alone
        elsewhere = self.tmp / "elsewhere" / "Out.pak"
        write_pak(elsewhere, {"Public/Game/o.txt": b"o"})
        cache = self.game.pak_file_lists()
        cache.files(elsewhere)
        with mock.patch.object(conflicts, "load_order_paks", return_value=[("Full", elsewhere)]):
            answer = [x for x in self.game.archiveContents(mods) if "archive" in x]
        self.assertEqual([(x["mod"], x["archive"]) for x in answer], [("Full", "Out.pak")])


class GamePluginGaps(PluginBase):
    def test_what_the_game_remembers_of_the_paks_it_looks_for(self):
        self.organizer.persist[(NAME, "import_since")] = "not a time"
        self.assertIsNone(self.game.import_since)
        self.game.import_since = 12.5
        self.assertEqual(self.game.import_since, 12.5)

        def refuse(*args):
            raise TypeError("no float")

        self.organizer.setPersistent = refuse
        informed = []
        with mock.patch.object(plugin_module, "log_info", informed.append):
            self.game.import_since = 99.0
        self.assertEqual(informed, ["couldn't keep when the game's paks are looked for: no float"])
        self.assertEqual(self.game.import_since, 12.5)

    def test_the_thread_that_read_paks_asks_for_a_refresh(self):
        emitted = []

        class Notice:
            class read:
                emit = staticmethod(lambda: emitted.append(1))

        self.game._pak_notice = Notice()
        self.game.pak_lists_read()
        self.assertEqual(emitted, [1])
        del self.game._pak_notice
        self.game.pak_lists_read()
        self.assertEqual(emitted, [1])

    def test_the_refresh_for_the_paks_just_read(self):
        asked = []
        self.organizer.refresh = lambda save=True: asked.append(save)
        self.game._refresh_for_paks()
        self.assertEqual(asked, [False])
        # another game is managed now: nothing to refresh
        self.organizer.game = object()
        self.game._refresh_for_paks()
        self.assertEqual(asked, [False])
        self.organizer.game = self.game

        def refuse(save=True):
            raise RuntimeError("MO2 is closing")

        self.organizer.refresh = refuse
        warned = []
        with mock.patch.object(plugin_module, "log_warning", warned.append):
            self.game._refresh_for_paks()
        self.assertEqual(warned, ["couldn't refresh for the paks just read: MO2 is closing"])

    def test_the_modio_update_check_in_the_odd_cases(self):
        from basic_games.games.baldursgate3 import modio_mods

        checked = []
        with mock.patch.object(modio_mods, "check_updates_in_background", lambda *a: checked.append(a)):
            self.organizer.game = object()
            self.game._check_modio_updates()
            self.assertEqual(checked, [])
            self.organizer.game = self.game
            self.game._check_modio_updates()
            self.assertEqual(len(checked), 1)
        warned = []
        with mock.patch.object(modio_mods, "check_updates_in_background", side_effect=RuntimeError("offline")), \
                mock.patch("basic_games.games.baldursgate3.util.log_warning", warned.append):
            self.game._check_modio_updates()
        self.assertEqual(warned, ["mod.io updates couldn't be checked: offline"])

    def test_paks_a_deployment_still_holds_wait(self):
        self.install()
        self.game.import_since = time.time() - 60
        done = []
        with mock.patch.object(after_game, "deployment_in_place", return_value=True), \
                mock.patch.object(after_game, "finish_given_back", lambda *a: done.append(a)):
            self.game._import_pending()
        self.assertEqual(done, [])
        self.assertIsNotNone(self.game.import_since)

    def test_no_pak_lists_without_the_game(self):
        self.assertEqual(self.game.archiveContents([["A", str(self.tmp)]]), [])

    def test_an_after_game_that_fails_doesnt_stop_the_end_of_the_run(self):
        self.install()
        self.assertTrue(self.run_game())
        warned = []
        exe = str(Path(self.game.gameDirectory().absolutePath(), "bin/bg3.exe"))
        with mock.patch.object(after_game, "after_game", side_effect=RuntimeError("boom")), \
                mock.patch.object(plugin_module, "log_warning", warned.append):
            self.game._on_finished_run(exe, 0)
        self.assertEqual(warned, ["after the game: boom"])
        self.assertIsNone(self.game._run_started)

    def test_the_removal_reminder_never_gets_in_the_way(self):
        informed = []
        self.game._removal_watch = None
        watch = mock.Mock()
        watch.removed.side_effect = RuntimeError("no reminder")
        self.game._removal_watch = watch
        self.organizer.game = object()
        self.game._on_mod_removed("Other")
        watch.removed.assert_not_called()
        self.organizer.game = self.game
        with mock.patch.object(plugin_module, "log_info", informed.append):
            self.game._on_mod_removed("Gone")
        self.assertEqual(informed, ["after Gone was removed: no reminder"])
        # an installed mod the reminder can't look at is read all the same
        watch.installed.side_effect = RuntimeError("no reminder")
        read = []
        self.game.launch = lambda: mock.Mock(unread=[], read_in_background=lambda: read.append(1))
        mod = mock.Mock()
        mod.absolutePath.return_value = str(self.tmp)
        self.game._on_mod_installed(mod)
        self.assertEqual(read, [1])


if __name__ == "__main__":
    unittest.main()
