"""After the game (baldursgate3/after_game.py): the Script Extender's errors
of the run, and the paks the game's mod manager installed made mods of the
profile once they are in Overwrite (on a real deployment, once it is given
back)."""

from __future__ import annotations

import os
import shutil
import tempfile
import time
import unittest
from pathlib import Path

from basic_games.games.baldursgate3 import after_game


class Dir:
    def __init__(self, path: Path):
        self.path = path

    def absolutePath(self) -> str:
        return str(self.path)


class Mod:
    def __init__(self, name: str, path: Path):
        self._name, self._path = name, path

    def name(self) -> str:
        return self._name

    def absolutePath(self) -> str:
        return str(self._path)

    def isOverwrite(self) -> bool:
        return False

    def isSeparator(self) -> bool:
        return False


class ModList:
    def __init__(self, organizer):
        self.organizer = organizer
        self.active: list[str] = []

    def getMod(self, name):
        return self.organizer.mods.get(name)

    def allModsByProfilePriority(self):
        return list(self.organizer.mods)

    def setActive(self, name, active):
        # as MO2: the profile knows a new mod only after a refresh
        if name not in self.organizer.known:
            return False
        if active:
            self.active.append(name)
        return True


class Organizer:
    def __init__(self, base: Path):
        self.base = base
        self.mods: dict[str, Mod] = {}
        self.list = ModList(self)
        self.refreshed = 0
        self.known: set[str] = set()

    def modsPath(self) -> str:
        return str(self.base / "mods")

    def modList(self):
        return self.list

    def createMod(self, name):
        name = str(name)
        mod = Mod(name, self.base / "mods" / name)
        Path(mod.absolutePath()).mkdir(parents=True, exist_ok=True)
        self.mods[name] = mod
        return mod

    def refresh(self):
        self.refreshed += 1
        self.known = set(self.mods)


class Game:
    def __init__(self, base: Path):
        self.docs = base / "docs"
        self.game_dir = base / "game"
        self.overwrite_path = base / "overwrite"
        self.import_on = True
        self.se_errors = []
        self.import_since = None

    def documentsDirectory(self):
        return Dir(self.docs)

    def gameDirectory(self):
        return Dir(self.game_dir)

    def setting(self, key):
        return self.import_on if key == "import_game_installed_mods" else None


def write(path: Path, text: str, age: float = 0.0) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")
    if age:
        t = time.time() - age
        os.utime(path, (t, t))
    return path


class AfterGameTest(unittest.TestCase):
    def setUp(self):
        self.base = Path(tempfile.mkdtemp(prefix="bg3-after-"))
        self.game = Game(self.base)
        self.organizer = Organizer(self.base)
        self.since = time.time() - 60

    def tearDown(self):
        shutil.rmtree(self.base, ignore_errors=True)

    def test_se_log_folders_with_the_configured_one(self):
        write(self.game.game_dir / "bin" / "ScriptExtenderSettings.json", '{"LogDirectory": "SELogs"}')
        folders = after_game.se_log_folders(self.game.docs, self.game.game_dir)
        self.assertEqual(folders[:2], [self.game.docs / "Script Extender" / "LogFiles",
                                       self.game.docs / "Script Extender" / "Logs"])
        self.assertEqual(folders[2], self.game.game_dir / "bin" / "SELogs")
        write(self.game.game_dir / "bin" / "ScriptExtenderSettings.json", "not json")
        self.assertEqual(len(after_game.se_log_folders(self.game.docs, self.game.game_dir)), 2)

    def test_errors_of_this_run_only(self):
        logs = self.game.docs / "Script Extender" / "LogFiles"
        write(logs / "old.log", "[E] an error of an earlier run", age=3600)
        write(
            logs / "Extender Runtime.log",
            "[I] loaded\n[E] Script error in Mods/X/Bootstrap.lua\nall fine\n"
            "Lua error: attempt to index nil\n",
        )
        errors = after_game.report_se_errors(self.game, self.since)
        self.assertEqual(
            errors,
            [
                "Extender Runtime.log: [E] Script error in Mods/X/Bootstrap.lua",
                "Extender Runtime.log: Lua error: attempt to index nil",
            ],
        )
        self.assertEqual(self.game.se_errors, errors)

    def test_paks_of_the_run_become_mods(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "Packed_workspace.pak", "packed before the start", age=3600)
        write(mods / "ModioThing.pak", "from mod.io")
        write(mods / "Taken.pak", "from mod.io too")
        self.organizer.createMod("Taken")
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.list.active, ["ModioThing", "Taken (2)"])
        self.assertTrue((self.base / "mods" / "ModioThing" / "ModioThing.pak").is_file())
        self.assertTrue((self.base / "mods" / "Taken (2)" / "Taken.pak").is_file())
        self.assertTrue((mods / "Packed_workspace.pak").is_file())
        self.assertFalse((mods / "ModioThing.pak").exists())
        self.assertEqual(self.organizer.refreshed, 1)

    def test_nothing_with_the_setting_off(self):
        write(self.game.overwrite_path / "Mods" / "ModioThing.pak", "x")
        self.game.import_on = False
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.list.active, [])

    def test_waits_for_the_deployment_to_be_given_back(self):
        write(self.game.overwrite_path / "Mods" / "ModioThing.pak", "x")
        journal = self.base / "state" / "journal.jsonl"
        write(journal, "{}")
        scheduled = []
        original = after_game.deployment_in_place
        after_game.deployment_in_place = lambda game: journal.exists()
        try:
            after_game.after_game(
                self.game, self.organizer, self.since,
                lambda ms, f: scheduled.append(f), str,
            )
            self.assertEqual(len(scheduled), 1)
            self.assertEqual(self.organizer.list.active, [])
            journal.unlink()
            scheduled.pop()()
            self.assertEqual(self.organizer.list.active, ["ModioThing"])
            # still in place after the wait: left for the next start
            write(journal, "{}")
            delays = []
            after_game.after_game(
                self.game, self.organizer, self.since, lambda ms, f: delays.append(ms), str,
                waited=after_game.GIVE_BACK_WAIT_SECONDS,
            )
            self.assertEqual(self.game.import_since, self.since)
            # the game may run long after MO2 stopped waiting: never given up
            self.assertEqual(delays, [after_game._SLOW_POLL_MS])
        finally:
            after_game.deployment_in_place = original

    def test_workspace_paks_packed_at_the_start_stay(self):
        mod = self.organizer.createMod("My Mod")
        write(Path(mod.absolutePath()) / "Work" / "Mods" / "Work" / "meta.lsx", "<save/>")
        mods = self.game.overwrite_path / "Mods"
        # packed by MO2 after the start time was taken
        write(mods / "My_Mod_Work.pak", "packed")
        write(mods / "ModioThing.pak", "from mod.io")
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.list.active, ["ModioThing"])
        self.assertTrue((mods / "My_Mod_Work.pak").is_file())

    def test_an_earlier_pending_import_comes_too(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "FirstRun.pak", "x", age=600)
        self.game.import_since = time.time() - 900
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.list.active, ["FirstRun"])
        self.assertIsNone(self.game.import_since)

    @staticmethod
    def fail_schedule(ms, f):
        raise AssertionError("nothing to wait for")


if __name__ == "__main__":
    unittest.main()
