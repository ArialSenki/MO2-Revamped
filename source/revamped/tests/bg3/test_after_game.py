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
from unittest import mock
from pathlib import Path

from basic_games.games.baldursgate3 import after_game
from paktools import meta_lsx, write_pak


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

    def addCategory(self, name: str) -> None:
        self.categories = getattr(self, "categories", []) + [name]

    def setVersion(self, version) -> None:
        self.version = version.canonicalString()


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
        self.action = "add"
        self.saved: dict = {}
        self.se_errors = []
        self.import_since = None

    def documentsDirectory(self):
        return Dir(self.docs)

    def gameDirectory(self):
        return Dir(self.game_dir)

    def setting(self, key):
        if key == "import_game_installed_mods":
            return self.import_on
        if key == after_game.ACTION_SETTING:
            return self.saved.get(key, self.action)
        return None

    def set_setting(self, key, value):
        self.saved[key] = value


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
        # A concurrent game session must not leak its real logs into this test.
        local = mock.patch.dict(os.environ, {"LOCALAPPDATA": str(self.base / "Local")})
        local.start()
        self.addCleanup(local.stop)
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

    def test_errors_in_local_app_data(self):
        local = self.base / "local"
        folders = after_game.se_log_folders(self.game.docs, self.game.game_dir, local)
        self.assertEqual(folders[-1], local / "BG3ScriptExtender")
        write(local / "BG3ScriptExtender" / "Extender.log", "[+  17.42s] ERROR ConditionFixer: rogue\nok\n")
        write(local / "BG3ScriptExtender" / "Extender.prev.log", "[+  1.00s] ERROR older start", age=3600)
        # the DLL cache under it isn't read
        write(local / "BG3ScriptExtender" / "ScriptExtender" / "cache.log", "ERROR not a log of this start")
        self.assertEqual(
            after_game.se_errors([local / "BG3ScriptExtender"], self.since),
            ["Extender.log: [+  17.42s] ERROR ConditionFixer: rogue"],
        )
        invalidated = []
        self.game.invalidate_problems = lambda: invalidated.append(1)
        old = os.environ.get("LOCALAPPDATA")
        os.environ["LOCALAPPDATA"] = str(local)
        try:
            errors = after_game.report_se_errors(self.game, self.since)
        finally:
            if old is None:
                del os.environ["LOCALAPPDATA"]
            else:
                os.environ["LOCALAPPDATA"] = old
        self.assertEqual(errors, ["Extender.log: [+  17.42s] ERROR ConditionFixer: rogue"])
        self.assertEqual(invalidated, [1])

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

    def test_named_as_the_mod_is(self):
        mods = self.game.overwrite_path / "Mods"
        write_pak(
            mods / "eqlngerie_7b25c953-f727-cab3-3-hobi.pak",
            {"Mods/EqLingerie/meta.lsx": meta_lsx("Equal Lingerie: Underwear?", "7b25c953", "EqLingerie")},
        )
        write(mods / "NoMeta.pak", "not a package")
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.list.active, ["Equal Lingerie Underwear", "NoMeta"])
        self.assertTrue(
            (self.base / "mods" / "Equal Lingerie Underwear" / "eqlngerie_7b25c953-f727-cab3-3-hobi.pak").is_file()
        )
        # what the pak says of itself, in the mod's meta.ini, read as MO2 does
        from PyQt6.QtCore import QSettings

        meta = QSettings(
            str(self.base / "mods" / "Equal Lingerie Underwear" / "meta.ini"),
            QSettings.Format.IniFormat,
        )
        self.assertEqual(meta.value("version"), "1.0.0.0")
        self.assertEqual(meta.value("comments"), "mod.io, by Tester")
        self.assertEqual(meta.value("notes"), "A test mod")
        self.assertFalse((self.base / "mods" / "NoMeta" / "meta.ini").exists() and
                         "notes" in (self.base / "mods" / "NoMeta" / "meta.ini").read_text())

    def test_downloaded_again_updates_its_mod(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "A.pak", "first")
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        write(mods / "A.pak", "again")
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(list(self.organizer.mods), ["A"])
        self.assertEqual((self.base / "mods" / "A" / "A.pak").read_text(), "again")
        self.assertEqual(self.organizer.list.active, ["A", "A"])

    def test_an_update_gives_its_mod_the_new_version(self):
        mods = self.game.overwrite_path / "Mods"
        old = meta_lsx("Camp", "c2", "Camp", version64=36028797018963968 + 5)
        write_pak(mods / "Camp.pak", {"Mods/Camp/meta.lsx": old})
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        new = meta_lsx("Camp", "c2", "Camp", version64=36028797018963968 + 6)
        write_pak(mods / "Camp.pak", {"Mods/Camp/meta.lsx": new})
        after_game.after_game(self.game, self.organizer, self.since, self.fail_schedule, str)
        self.assertEqual(self.organizer.modList().getMod("Camp").version, "1.0.0.6")

    def test_modio_page_summary_and_category(self):
        mods = self.game.overwrite_path / "Mods"
        meta = meta_lsx("Better Camp", "c1", "BetterCamp", raw_description="")
        meta = meta.replace(b'<attribute id="UUID"', b'<attribute id="PublishHandle" type="uint64" value="4242"/><attribute id="UUID"')
        write_pak(mods / "BetterCamp.pak", {"Mods/BetterCamp/meta.lsx": meta})
        asked = []

        def fetch(url):
            asked.append(url)
            if "/tags" in url:
                return {"data": [{"name": "Category", "tags": ["Gameplay", "Visual"]},
                                 {"name": "Platform", "tags": ["Windows"]}]}
            if "/mods/4242" in url:
                return {"name": "Better Camp", "profile_url": "https://mod.io/g/baldursgate3/m/better-camp",
                        "summary": "Camp, but better", "submitted_by": {"username": "camper"},
                        "modfile": {"version": "2.0"},
                        "tags": [{"name": "Windows"}, {"name": "Gameplay"}]}
            return {"data": [{"id": 6715}]}

        made = after_game.import_paks(self.organizer, [mods / "BetterCamp.pak"], str, "KEY", fetch)
        self.assertEqual(made, ["Better Camp"])
        self.assertTrue(all("api_key=KEY" in u for u in asked))
        self.assertTrue(any("/games/6715/mods/4242" in u for u in asked))
        self.assertEqual(self.organizer.mods["Better Camp"].categories, ["Gameplay"])
        from PyQt6.QtCore import QSettings

        ini = QSettings(str(self.base / "mods" / "Better Camp" / "meta.ini"), QSettings.Format.IniFormat)
        self.assertEqual(ini.value("url"), "https://mod.io/g/baldursgate3/m/better-camp")
        self.assertEqual(ini.value("notes"), "Camp, but better")
        self.assertEqual(ini.value("comments"), "mod.io, by Tester")

    def test_modio_unreachable_or_without_key(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "A.pak", "x")
        calls = []
        self.assertEqual(after_game.import_paks(self.organizer, [mods / "A.pak"], str, "", calls.append), ["A"])
        self.assertEqual(calls, [])
        from basic_games.games.baldursgate3 import modio

        def down(url):
            raise OSError("no network")

        self.assertEqual(modio.lookup("KEY", [(1, "a"), (2, "b")], down), {})
        import urllib.error

        def refused(url):
            raise urllib.error.HTTPError(url, 401, "Unauthorized", None, None)

        self.assertEqual(modio.lookup("KEY", [(1, "a")], refused), {})

    def test_modio_found_by_name_when_the_handle_isnt_its_id(self):
        from basic_games.games.baldursgate3 import modio
        import urllib.error

        asked = []

        def fetch(url):
            asked.append(url)
            if "/mods/4827901" in url:
                raise urllib.error.HTTPError(url, 404, "Not Found", None, None)
            if "/mods?" in url:
                return {"data": [
                    {"id": 1, "name": "Mantis' Face Preset Collection II"},
                    {"id": 77, "name": "Mantis' Face Preset Collection I",
                     "profile_url": "https://mod.io/g/baldursgate3/m/mantis-i", "tags": []},
                ]}
            if "/tags" in url:
                return {"data": []}
            return {"data": [{"id": 6715}]}

        found = modio.lookup("KEY", [(4827901, "Mantis' Face Preset Collection I"), (0, "")], fetch)
        self.assertEqual(list(found), [0])
        self.assertEqual(found[0]["id"], 77)
        self.assertEqual(found[0]["url"], "https://mod.io/g/baldursgate3/m/mantis-i")
        self.assertTrue(any("name-lk=Mantis" in u for u in asked))

    def test_asked_and_the_choice_kept(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "A.pak", "x")
        self.game.action = "ask"
        asked = []

        def ask(game, titles):
            asked.append(titles)
            return "overwrite", True

        after_game.finish_given_back(self.game, self.organizer, self.since, str, ask)
        self.assertEqual(asked, [["A"]])
        self.assertTrue((mods / "A.pak").is_file())
        self.assertEqual(self.organizer.list.active, [])
        self.assertEqual(self.game.saved, {after_game.ACTION_SETTING: "overwrite"})
        # not asked again
        after_game.finish_given_back(self.game, self.organizer, self.since, str, ask)
        self.assertEqual(len(asked), 1)

    def test_asked_once_without_keeping(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "A.pak", "x")
        self.game.action = "ask"
        after_game.finish_given_back(
            self.game, self.organizer, self.since, str, lambda g, t: ("add", False)
        )
        self.assertEqual(self.organizer.list.active, ["A"])
        self.assertEqual(self.game.saved, {})

    def test_removed(self):
        mods = self.game.overwrite_path / "Mods"
        write(mods / "A.pak", "x")
        self.game.action = "remove"
        trashed = []
        original = after_game._to_trash
        after_game._to_trash = lambda path: trashed.append(path.name) and False
        try:
            after_game.finish_given_back(self.game, self.organizer, self.since, str)
        finally:
            after_game._to_trash = original
        self.assertEqual(trashed, ["A.pak"])
        self.assertFalse((mods / "A.pak").exists())
        self.assertEqual(self.organizer.list.active, [])

    def test_unknown_action_asks(self):
        write(self.game.overwrite_path / "Mods" / "A.pak", "x")
        self.game.action = "nonsense"
        asked = []
        after_game.finish_given_back(
            self.game, self.organizer, self.since, str,
            lambda g, t: (asked.append(t), ("overwrite", False))[1],
        )
        self.assertEqual(asked, [["A"]])

    def test_clean_mod_name(self):
        self.assertEqual(after_game.clean_mod_name('  A<b>:c/d\e|f?g*h"i.. '), "Abcdefghi")
        self.assertEqual(after_game.clean_mod_name("x" * 150), "x" * 100)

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
