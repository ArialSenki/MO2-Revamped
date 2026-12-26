"""The real deployment's declaration (cyberpunk2077/deploy.py) and what the
plugin does around a start on it: off by default, the targets the core gets, the
starts that keep the VFS, the script cache never mistaken for a game update."""

from __future__ import annotations

import ctypes
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PyQt6.QtCore import QDir

from basic_games.games import game_cyberpunk2077 as plugin_module
from basic_games.games.cyberpunk2077 import deploy
from fake_organizer import FakeOrganizer
from test_plugin import make_game_dir


class DeployTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="cp77-deploy-"))
        self.organizer = FakeOrganizer(self.tmp / "instance")
        self.game = plugin_module.Cyberpunk2077Game()
        # never the settings folder of the game installed here
        documents = QDir(str(self.tmp / "Local" / "CD Projekt Red" / "Cyberpunk 2077"))
        self.game.documentsDirectory = lambda: documents
        self.organizer.game = self.game
        self.assertTrue(self.game.init(self.organizer))
        self.profile = self.tmp / "instance" / "profiles" / "Default"
        self.profile.mkdir(parents=True)
        deploy._told.clear()

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp, ignore_errors=True)

    def install(self) -> Path:
        game_dir = make_game_dir(self.tmp)
        self.organizer.game_dir = game_dir
        self.game.setGamePath(game_dir)
        return game_dir

    def run_game(self) -> bool:
        exe = Path(self.game.gameDirectory().absolutePath(), self.game.binaryName())
        return self.game._on_about_to_run(str(exe), QDir(str(exe.parent)), "--launcher-skip -modded")

    @property
    def state(self) -> Path:
        return self.organizer.base / "deploy" / "cyberpunk2077"

    def test_supported_and_off_by_default(self) -> None:
        # asked without a profile, with or without the game
        answer = self.game.deploymentTargets("")
        self.assertIs(answer["default"], False)
        self.assertIn("bin/x64/Cyberpunk2077.exe", answer["executables"])
        self.assertNotIn("targets", answer)

    def test_nothing_without_the_game(self) -> None:
        self.assertIsNone(self.game.deploymentTargets(str(self.profile)))

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_targets(self) -> None:
        game_dir = self.install()
        self.organizer.add_mod("CET", ["bin/x64/version.dll"])
        answer = self.game.deploymentTargets(str(self.profile))
        targets = {t["id"]: t for t in answer["targets"]}
        self.assertEqual(list(targets), ["archive", "mods", "bin", "engine", "r6", "red4ext"])
        for name, target in targets.items():
            self.assertEqual(Path(target["path"]), game_dir / name)
            self.assertEqual(target["from"], [name, f"root/{name}"])
            # new files go to the same place in Overwrite as with the VFS
            self.assertEqual(target["capture"], name)
            self.assertNotIn("rules", target)
        self.assertEqual(targets["archive"]["technique"], "link")
        self.assertEqual(targets["mods"]["technique"], "link")
        for name in ("bin", "engine", "r6", "red4ext"):
            self.assertEqual(targets[name]["technique"], "copy")
            for only_read in ("*.archive", "*.reds", "*.yaml", "*.ogg"):
                self.assertIn(only_read, targets[name]["link"])
            # what mods keep their settings in, and libraries, are copies
            for written in ("*.lua", "*.json", "*.sqlite3", "*.ini", "*.redscripts", "*.dll"):
                self.assertNotIn(written, targets[name]["link"])
        # REDmod writes to Overwrite, before the game's files are placed
        self.assertEqual(answer["vfs"], ["tools/redmod/bin/redMod.exe"])
        # the lock isn't inside a target
        self.assertFalse(Path(answer["lock"]).is_relative_to(game_dir))

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_rest_of_root(self) -> None:
        game_dir = self.install()
        self.organizer.add_mod("A", ["root/dxgi.dll", "root/bin/x64/winmm.dll", "root/reshade/x.fx"])
        self.organizer.add_mod("B", ["root/DXGI.dll", "root/note.txt.mohidden"])
        self.organizer.add_mod("Off", ["root/off.dll"], active=False)
        root = self.game.deploymentTargets(str(self.profile))["targets"][-1]
        self.assertEqual((root["id"], Path(root["path"])), ("root", game_dir))
        files = {f["path"].casefold(): Path(f["source"]) for f in root["files"]}
        self.assertEqual(set(files), {"dxgi.dll", "reshade/x.fx"})
        self.assertEqual(files["dxgi.dll"].parent, self.organizer.mods / "B" / "root")
        # what the game writes in its own folder is the game's
        self.assertEqual(root["rules"], [{"pattern": "*", "action": "leave"}])

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_profile_saves_keep_the_vfs(self) -> None:
        self.install()
        (self.profile / "settings.ini").write_text("[General]\nLocalSaves=true\n")
        with mock.patch.object(deploy, "log_info") as log:
            self.assertIsNone(self.game.deploymentTargets(str(self.profile)))
            self.assertIsNone(self.game.deploymentTargets(str(self.profile)))
            self.assertEqual(log.call_count, 1)
        (self.profile / "settings.ini").write_text("[General]\nLocalSaves=false\n")
        self.assertIsNotNone(self.game.deploymentTargets(str(self.profile)))

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_profile_settings(self) -> None:
        self.install()
        documents = Path(self.game.documentsDirectory().absolutePath())
        ids = lambda: [t["id"].split("-")[0] for t in self.game.deploymentTargets(str(self.profile))["targets"]]
        # the game's own settings: not deployed
        self.assertNotIn("settings", ids())
        (self.profile / "settings.ini").write_text("[General]\nLocalSettings=true\n")
        # on, but no file in the profile yet
        self.assertNotIn("settings", ids())
        mine = self.profile / "UserSettings.json"
        mine.write_text('{"mine": 1}')
        answer = self.game.deploymentTargets(str(self.profile))
        target = answer["targets"][-1]
        self.assertEqual(Path(target["path"]), documents)
        # MO2 refuses the start when the lock is inside any target, this one too
        for t in answer["targets"]:
            self.assertFalse(Path(answer["lock"]).is_relative_to(t["path"]), t["id"])
        self.assertEqual(target["id"], deploy.settings_target(mine))
        self.assertEqual(target["files"], [{"path": "UserSettings.json", "source": str(mine)}])
        self.assertEqual((target["technique"], target["capture"]), ("copy", "-"))
        # the copy the game changed, collected aside: the profile's at the next start
        tid = deploy.settings_target(mine)
        old = self.state / "collected" / "20261215-010000" / tid / "UserSettings.json"
        new = self.state / "collected" / "20261215-020000" / tid / "UserSettings.json"
        # another profile's: never this one's
        other = self.state / "collected" / "20261215-030000" / deploy.settings_target(self.tmp / "Other" / "UserSettings.json") / "UserSettings.json"
        other.parent.mkdir(parents=True)
        other.write_text('{"other": 1}')
        for f, text in ((old, '{"old": 1}'), (new, '{"game": 2}')):
            f.parent.mkdir(parents=True)
            f.write_text(text)
        os.utime(mine, (1_000_000, 1_000_000))
        with mock.patch.object(plugin_module, "log_info") as log:
            self.assertIn("settings", ids())
            self.assertEqual(log.call_count, 1)
        self.assertEqual(mine.read_text(), '{"game": 2}')
        self.assertFalse(old.exists() or new.exists() or new.parent.exists())
        self.assertTrue(other.exists())
        # a change made to the profile's afterwards wins
        new.parent.mkdir(parents=True)
        new.write_text('{"game": 3}')
        os.utime(new, (1_000_000, 1_000_000))
        self.assertIn("settings", ids())
        self.assertEqual(mine.read_text(), '{"game": 2}')
        self.assertFalse(new.exists())
        # nothing collected: nothing to do
        self.assertFalse(deploy.take_back_settings(self.state, mine))
        self.assertFalse(deploy.take_back_settings(self.tmp / "none", mine))

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_empty_profile_settings(self) -> None:
        # what MO2 makes in a new profile when the game has no settings yet:
        # the game takes an empty file for a damaged one
        self.install()
        documents = Path(self.game.documentsDirectory().absolutePath())
        (self.profile / "settings.ini").write_text("[General]\nLocalSettings=true\n")
        mine = self.profile / "UserSettings.json"
        mine.touch()
        (documents / "UserSettings.json").unlink(missing_ok=True)
        answer = lambda: self.game.deploymentTargets(str(self.profile))["targets"][-1]
        target = answer()
        self.assertEqual(target["id"], deploy.settings_target(mine))
        self.assertEqual(target["files"], [])
        # the one the game makes is collected for the profile, nothing else is
        self.assertEqual(
            target["rules"],
            [{"pattern": "UserSettings.json", "action": "capture"}, {"pattern": "*", "action": "leave"}],
        )
        # the game has its own by now, but it is some profile's while a deployment is in place
        documents.mkdir(parents=True, exist_ok=True)
        (documents / "UserSettings.json").write_text('{"game": 1}')
        self.state.mkdir(parents=True, exist_ok=True)
        journal = self.state / "journal.jsonl"
        journal.write_text("{}")
        self.assertEqual(answer()["files"], [])
        journal.unlink()
        target = answer()
        self.assertEqual(target["files"], [{"path": "UserSettings.json", "source": str(mine)}])
        self.assertEqual(mine.read_text(), '{"game": 1}')
        # only an empty one is filled
        (documents / "UserSettings.json").write_text('{"game": 2}')
        answer()
        self.assertEqual(mine.read_text(), '{"game": 1}')

    def test_profile_settings_taken_back_for_the_vfs(self) -> None:
        self.install()
        (self.profile / "settings.ini").write_text("[General]\nLocalSettings=true\n")
        self.organizer.profile_path = self.profile
        changed = self.state / "collected" / "20261215-020000" / deploy.settings_target(self.profile / "UserSettings.json") / "UserSettings.json"
        changed.parent.mkdir(parents=True)
        changed.write_text('{"game": 2}')
        self.assertTrue(self.run_game())
        self.assertEqual((self.profile / "UserSettings.json").read_text(), '{"game": 2}')

    @mock.patch.object(deploy, "under_wine", new=lambda: False)
    def test_another_profiles_root_files(self) -> None:
        self.install()
        self.organizer.add_mod("Current", ["root/current.dll"])
        self.organizer.add_mod("Low", ["root/x.dll", "root/low.txt"])
        self.organizer.add_mod("High", ["root/x.dll"])
        self.organizer.add_mod("Sep_separator", [])
        other = self.tmp / "instance" / "profiles" / "Other"
        other.mkdir(parents=True)
        (other / "modlist.txt").write_text(
            "# made by MO2\n+High\n+Sep_separator\n-Current\n+Low\n+Gone\n*Foreign\n"
        )
        root = self.game.deploymentTargets(str(other))["targets"][-1]
        files = {f["path"]: Path(f["source"]).parent.parent.name for f in root["files"]}
        self.assertEqual(files, {"x.dll": "High", "low.txt": "Low"})
        self.assertEqual(plugin_module._profile_mod_paths(self.tmp / "none", self.organizer.mods), [])

    def test_wine_keeps_the_vfs(self) -> None:
        self.install()
        with mock.patch("ctypes.WinDLL", return_value=object()):
            self.assertFalse(deploy.under_wine())
        wine = hasattr(ctypes.WinDLL("ntdll"), "wine_get_version")
        self.assertEqual(deploy.under_wine(), wine)
        self.assertEqual(self.game.deploymentTargets(str(self.profile)) is None, wine)
        with mock.patch.object(deploy, "under_wine", return_value=True):
            self.assertIsNone(self.game.deploymentTargets(str(self.profile)))

    def test_caches_left_alone_while_in_place(self) -> None:
        game_dir = self.install()
        self.assertTrue(self.run_game())
        compiled = self.organizer.overwrite / "r6/cache/final.redscripts"
        self.assertTrue(compiled.is_file())
        compiled.write_bytes(b"compiled by the last run")
        self.state.mkdir(parents=True)
        (self.state / "journal.jsonl").write_text("{}")
        # the game folder has the mods' compiled cache now: not an update
        (game_dir / "r6/cache/final.redscripts").write_bytes(b"compiled again")
        self.assertTrue(self.run_game())
        self.assertEqual(compiled.read_bytes(), b"compiled by the last run")

    def test_backup_not_yet_in_the_tree(self) -> None:
        # just given back: redscript's backup is in Overwrite on disk, and MO2's
        # tree doesn't have it yet
        game_dir = self.install()
        self.assertTrue(self.run_game())
        cache = self.organizer.overwrite / "r6/cache"
        (cache / "final.redscripts").write_bytes(b"compiled")
        shutil.copy2(game_dir / "r6/cache/final.redscripts", cache / "final.redscripts.bk")
        (cache / "redscript.ts").write_bytes(b"time of the last compile")
        stale = {str(game_dir / "r6/cache" / n) for n in ("final.redscripts", "tweakdb.bin", "gone.bin")}
        with mock.patch.object(
            self.organizer, "findFiles",
            side_effect=lambda folder, name: [f for f in stale if name in ("*", Path(f).name)],
        ):
            self.assertTrue(self.run_game())
        self.assertEqual((cache / "final.redscripts").read_bytes(), b"compiled")
        self.assertTrue((cache / "redscript.ts").is_file())
        # a real update is still seen
        (game_dir / "r6/cache/final.redscripts").write_bytes(b"a new patch")
        self.assertTrue(self.run_game())
        self.assertEqual((cache / "final.redscripts").read_bytes(), b"a new patch")

    def test_old_replaced_files_pruned(self) -> None:
        self.install()
        for n in range(5):
            file = self.state / "replaced" / f"20261214-00000{n}-000" / "r6" / "final.redscripts"
            file.parent.mkdir(parents=True)
            file.write_text("old")
        self.assertTrue(self.run_game())
        left = sorted(os.listdir(self.state / "replaced"))
        self.assertEqual([n[14] for n in left], ["2", "3", "4"])
