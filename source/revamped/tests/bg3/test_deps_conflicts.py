"""The load order sorted by dependencies, the warnings it gives, and pak
conflicts (the files two mods' paks both hold)."""

from __future__ import annotations

import json
import shutil
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

from basic_games.games.baldursgate3 import conflicts, loadorder, modsettings
from basic_games.games.baldursgate3.plugins.order_view import LoadOrderDialog, mod_rows
from paktools import write_pak
from test_paks import U, entry, module
from test_plugin import UA, UB, UC, PluginBase


def uuids(plan) -> list[str]:
    return [m["name"] for m in plan.modules]


class Sort(unittest.TestCase):
    def test_an_order_already_right_stays(self):
        mods = [module("B", U["B"]), module("A", U["A"], deps=[("B", U["B"], 0)]), module("C", U["C"])]
        self.assertEqual([m["name"] for m in loadorder.sort_by_dependencies(mods)], ["B", "A", "C"])

    def test_needed_mod_moves_just_before_the_first_that_needs_it(self):
        mods = [
            module("X", U["D"]),
            module("A", U["A"], deps=[("B", U["B"], 0)]),
            module("Y", U["E"]),
            module("B", U["B"], deps=[("C", U["C"], 0)]),
            module("Z", U["F"]),
            module("C", U["C"]),
        ]
        order = [m["name"] for m in loadorder.sort_by_dependencies(mods)]
        # only B and C move; the others keep their order
        self.assertEqual(order, ["X", "C", "B", "A", "Y", "Z"])

    def test_cycle_doesnt_hang_and_stays_reported(self):
        plan = loadorder.make_plan(
            [
                entry("a", module("A", U["A"], deps=[("B", U["B"], 0)])),
                entry("b", module("B", U["B"], deps=[("A", U["A"], 0)])),
            ],
            None,
        )
        self.assertEqual(sorted(uuids(plan)), ["A", "B"])
        self.assertEqual(len(plan.late), 1)

    def test_same_pak_name_two_mods_only_the_winner_listed(self):
        # the game's Mods folder holds one Patch.pak: the higher priority
        # mod's; the other's module isn't there and isn't written
        plan = loadorder.make_plan(
            [
                entry("Low", dict(module("Low", U["A"]), pak="Patch.pak")),
                entry("High", dict(module("High", U["B"]), pak="patch.PAK")),
            ],
            None,
        )
        self.assertEqual(uuids(plan), ["High"])
        self.assertEqual(plan.shadowed, [("Low", "Patch.pak", "High")])
        self.assertEqual(plan.left_out, [])
        # the same module in both: the duplicate case, no shadowing
        plan = loadorder.make_plan(
            [
                entry("Old", dict(module("Mod", U["A"]), pak="Mod.pak")),
                entry("New", dict(module("Mod", U["A"]), pak="Mod.pak")),
            ],
            None,
        )
        self.assertEqual(plan.shadowed, [])
        self.assertEqual(len(plan.duplicates), 1)

    def test_the_uninstaller_case_fixes_itself(self):
        # "Mod Uninstaller needs Mod Configuration Menu, which loads after it"
        plan = loadorder.make_plan(
            [
                entry("Mod Uninstaller", module("Mod Uninstaller", U["A"], deps=[("Mod Configuration Menu", U["B"], 0)])),
                entry("Other", module("Other", U["C"])),
                entry("Mod Configuration Menu", module("Mod Configuration Menu", U["B"])),
            ],
            None,
        )
        self.assertEqual(plan.late, [])
        self.assertEqual(uuids(plan), ["Mod Configuration Menu", "Mod Uninstaller", "Other"])
        self.assertEqual(plan.late_mods, [("Mod Uninstaller", "Mod Configuration Menu")])
        self.assertEqual(plan.reordered[0][1], "Mod Configuration Menu")
        self.assertIn('"Mod Configuration Menu"', plan.text().split("Mod Uninstaller")[0])

    def test_no_sort_keeps_mo2s_order(self):
        plan = loadorder.make_plan(
            [entry("a", module("A", U["A"], deps=[("B", U["B"], 0)])), entry("b", module("B", U["B"]))],
            None,
            sort=False,
        )
        self.assertEqual(uuids(plan), ["A", "B"])
        self.assertEqual(len(plan.late), 1)
        self.assertEqual(plan.reordered, [])

    def test_gustavdev_is_outdated_only_on_gustavx(self):
        gustavdev = ("GustavDev", loadorder.GUSTAVDEV_UUID, 0)
        mods = [entry("old", module("Old", U["A"], deps=[gustavdev, gustavdev]))]
        self.assertEqual(loadorder.make_plan(mods, None).outdated, [("old (Old)", "GustavDev")])
        before_patch7 = modsettings.ModSettings()
        before_patch7.modules = [{"uuid": loadorder.GUSTAVDEV_UUID, "name": "GustavDev", "folder": "GustavDev"}]
        self.assertEqual(loadorder.make_plan(mods, before_patch7).outdated, [])


class FileLists(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-conf-"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def pak(self, name: str, files: list[str]) -> Path:
        return write_pak(self.tmp / name, {f: b"x" for f in files})

    def test_read_once_and_again_after_a_change(self):
        pak = self.pak("A.pak", ["Mods/A/meta.lsx", "Public/Game/X.lsf", "Public/Game/Y.lsf"])
        cache = conflicts.FileListCache(self.tmp / "files.json")
        self.assertEqual(cache.files(pak), ["Public/Game/X.lsf", "Public/Game/Y.lsf"])
        cache.save()
        again = conflicts.FileListCache(self.tmp / "files.json")
        real = conflicts.lspk.Package
        conflicts.lspk.Package = lambda p: self.fail("read again")
        try:
            self.assertEqual(again.files(pak), ["Public/Game/X.lsf", "Public/Game/Y.lsf"])
        finally:
            conflicts.lspk.Package = real
        time.sleep(0.01)
        self.pak("A.pak", ["Public/Game/Z.lsf"])
        self.assertEqual(again.files(pak), ["Public/Game/Z.lsf"])

    def test_unreadable_and_gone(self):
        bad = self.tmp / "Bad.pak"
        bad.write_bytes(b"nope")
        cache = conflicts.FileListCache(self.tmp / "files.json")
        self.assertIsNone(cache.files(bad))
        self.assertIsNone(cache.files(self.tmp / "Gone.pak"))
        cache.save()
        bad.unlink()
        cache._dirty = True
        cache.save()
        self.assertEqual(json.loads((self.tmp / "files.json").read_text())["paks"], {})

    def test_a_pak_another_program_has_open_is_read_later(self):
        pak = self.pak("A.pak", ["X"])
        cache = conflicts.FileListCache(self.tmp / "files.json")
        with mock.patch.object(conflicts.lspk, "Package", side_effect=PermissionError("in use")):
            self.assertIsNone(cache.files(pak))
        cache.save()
        # known while this MO2 runs, so MO2's refresh doesn't read it every time
        self.assertEqual(cache.known(pak), (True, None))
        # neither the file nor the next check keep it as unreadable
        self.assertEqual(conflicts.FileListCache(self.tmp / "files.json").known(pak), (False, None))
        self.assertEqual(cache.files(pak), ["X"])
        self.assertEqual(cache.known(pak), (True, ["X"]))

    def test_corrupt_cache_file(self):
        (self.tmp / "files.json").write_text("{nope")
        pak = self.pak("A.pak", ["X"])
        self.assertEqual(conflicts.FileListCache(self.tmp / "files.json").files(pak), ["X"])

    def test_one_name_per_path_whatever_its_case(self):
        pak = self.pak("A.pak", ["Public/a.txt", "PUBLIC/A.TXT", "public\\b.txt"])
        self.assertEqual(conflicts.FileListCache(self.tmp / "f.json").files(pak), ["Public/a.txt", "public/b.txt"])

    def test_conflicts_by_file_and_mod(self):
        a = self.pak("A.pak", ["Public/Game/X.lsf", "Public/Game/Y.lsf", "Mods/A/meta.lsx"])
        b = self.pak("B.pak", ["Public/Game/X.lsf", "Mods/B/meta.lsx"])
        b2 = self.pak("B2.pak", ["Public/Game/Y.lsf"])
        c = self.pak("C.pak", ["Public/Game/X.lsf"])
        bad = self.tmp / "Bad.pak"
        bad.write_bytes(b"nope")
        cache = conflicts.FileListCache(self.tmp / "files.json")
        found = conflicts.find_conflicts([("a", a), ("b", b), ("b", b2), ("c", c), ("d", bad)], cache)
        self.assertEqual(found.unread, [("d", "Bad.pak")])
        self.assertEqual(
            found.rows(),
            [("public/game/x.lsf", "c", ["a", "b"]), ("public/game/y.lsf", "b", ["a"])],
        )
        self.assertEqual(found.of_mod("a"), ({}, {"b": 2, "c": 1}))
        self.assertEqual(found.of_mod("c"), ({"a": 1, "b": 1}, {}))
        rows = mod_rows(found)
        self.assertEqual([r[0] for r in rows], ["a", "b", "c"])
        self.assertEqual(rows[1], ("b", "a (2)", "c (1)"))

    def test_250_paks_stay_fast(self):
        paks = [
            ("m%d" % i, self.pak(f"P{i}.pak", [f"Public/Game/Shared/{(i * 7 + j) % 3000}.lsf" for j in range(300)]))
            for i in range(250)
        ]
        file = self.tmp / "files.json"
        start = time.perf_counter()
        cold = conflicts.find_conflicts(paks, conflicts.FileListCache(file))
        conflicts.FileListCache(file).save()
        cold_time = time.perf_counter() - start
        cache = conflicts.FileListCache(file)
        for _, pak in paks:
            cache.files(pak)
        cache.save()
        start = time.perf_counter()
        warm = conflicts.find_conflicts(paks, conflicts.FileListCache(file))
        warm_time = time.perf_counter() - start
        print(f"\n250 paks: {cold_time:.2f} s cold, {warm_time:.2f} s from the cache, {len(warm.rows())} files")
        self.assertEqual(len(cold.rows()), len(warm.rows()))
        self.assertLess(warm_time, 3.0)

    def test_one_mods_two_paks_arent_a_conflict(self):
        a = self.pak("A.pak", ["X"])
        a2 = self.pak("A2.pak", ["X"])
        found = conflicts.find_conflicts([("a", a), ("a", a2)], conflicts.FileListCache(self.tmp / "f.json"))
        self.assertEqual(found.rows(), [])
        self.assertEqual(found.wins, {})

    def test_load_order_paks(self):
        e1 = entry("one", module("A", U["A"]))
        e1.paks = [self.tmp / "A.pak", self.tmp / "zz.pak"]
        e1.modules[0]["pak"] = "A.pak"
        e1.overrides = ["zz.pak"]
        e2 = entry("two", module("B", U["B"]))
        e2.paks = [self.tmp / "B.pak", self.tmp / "aa.pak"]
        e2.modules[0]["pak"] = "B.pak"
        e2.overrides = ["aa.pak", "missing.pak"]
        plan = loadorder.make_plan([e1, e2], None)
        plan.modules.append(dict(module("Q", U["C"]), mod="gone", pak="Q.pak"))
        order = conflicts.load_order_paks(plan, [e1, e2])
        self.assertEqual(
            [(m, p.name) for m, p in order],
            [("one", "A.pak"), ("two", "B.pak"), ("two", "aa.pak"), ("one", "zz.pak")],
        )


class Window(PluginBase):
    def test_conflicts_tab(self):
        self.install()
        a = self.pak_mod("ModA", UA)
        b = self.pak_mod("ModB", UB, deps=[("ModA", UA)])
        self.pak_mod("ModC", UC)
        # the same override file in both
        write_pak(a / "OverA.pak", {"Public/Game/GUI/x.dds": b"a"})
        write_pak(b / "OverB.pak", {"Public/Game/GUI/x.dds": b"b"})
        launch = self.game.launch()
        launch.quick_plan()
        launch.read_in_background()
        launch._background.join(10)
        dialog = LoadOrderDialog(self.game, self.organizer)
        tab = dialog._conflicts_tab
        self.assertEqual(tab._files.rowCount(), 0)
        dialog._tabs.setCurrentIndex(1)
        self.assertEqual(tab._files.rowCount(), 1)
        self.assertEqual(tab._files.item(0, 1).text(), "ModB")
        self.assertEqual(tab._mods.rowCount(), 2)
        tab._mods.selectRow(0)
        self.assertEqual(tab._files.rowCount(), 1)
        tab._filter.setText("nothing like it")
        self.assertEqual(tab._files.rowCount(), 0)
        # worked out once
        tab.load()
        self.assertEqual(tab._mods.rowCount(), 2)
        self.assertTrue((self.game.plugin_data_path / "pak_files_cache.json").is_file())
        dialog.close()

    def test_conflicts_failure_is_shown(self):
        self.install()
        from basic_games.games.baldursgate3.plugins import order_view

        real_paks, real_of = order_view.paks_now, order_view.conflicts_of
        try:
            for paks, of in ((lambda game: None, real_of), (lambda game: [], lambda *a: None)):
                order_view.paks_now, order_view.conflicts_of = paks, of
                dialog = LoadOrderDialog(self.game, self.organizer)
                dialog._tabs.setCurrentIndex(1)
                self.assertIn("couldn't", dialog._conflicts_tab._summary.text())
        finally:
            order_view.paks_now, order_view.conflicts_of = real_paks, real_of

    def test_archive_contents_for_mo2(self):
        self.install()
        a = self.pak_mod("ModA", UA)
        b = self.pak_mod("ModB", UB, deps=[("ModC", UC)])
        c = self.pak_mod("ModC", UC)
        write_pak(a / "Mods" / "OverA.pak", {"Public/Game/GUI/x.dds": b"a"})
        launch = self.game.launch()
        launch.quick_plan()
        launch.read_in_background()
        launch._background.join(10)
        mods = [["ModA", str(a)], ["ModB", str(b)], ["ModC", str(c)]]
        asked = []
        self.game.pak_lists_read = lambda: asked.append(1)
        # the file lists aren't read on MO2's thread: a thread reads them and
        # asks MO2 for one more refresh
        self.assertEqual(self.game.archiveContents(mods), [])
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        self.assertEqual(asked, [1])
        self.assertTrue((self.game.plugin_data_path / "pak_files_cache.json").is_file())
        answer = [x for x in self.game.archiveContents(mods) if "archive" in x]
        # the load order (C before B, which needs it), then the overrides
        self.assertEqual(
            [(x["mod"], x["archive"], x["order"]) for x in answer],
            [("ModA", "ModA.pak", 0), ("ModC", "ModC.pak", 1), ("ModB", "ModB.pak", 2), ("ModA", "Mods/OverA.pak", 3)],
        )
        # where the game reads them: Data/
        self.assertIn("Data/Public/Game/GUI/x.dds", answer[3]["files"])
        self.assertNotIn("Data/Mods/ModA/meta.lsx", answer[0]["files"])
        self.assertTrue(all(f.startswith("Data/") for x in answer for f in x["files"]))
        # nothing new read, no refresh asked
        self.game.archiveContents(mods)
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        self.assertEqual(asked, [1])
        # a pak no one read yet (not even its metadata): read in the thread,
        # then it's there on the refresh it asks for
        d = self.pak_mod("ModD", "10000000-0000-0000-0000-000000000009")
        self.assertEqual(len(self.game.archiveContents([["ModD", str(d)]])), 0)
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        self.assertEqual(asked, [1, 1])
        self.assertEqual(
            [x["mod"] for x in self.game.archiveContents([["ModD", str(d)]]) if "archive" in x],
            ["ModD"],
        )
        # a pak that can't be read is asked for once, then left alone
        bad = self.tmp / "mods" / "Bad"
        bad.mkdir(parents=True)
        (bad / "Bad.pak").write_bytes(b"not a pak")
        self.game.archiveContents([["Bad", str(bad)]])
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        self.game.archiveContents([["Bad", str(bad)]])
        for thread in list(conflicts._reading.values()):
            thread.join(10)
        self.assertEqual(asked, [1, 1, 1])
        # bad input never raises
        self.assertEqual(self.game.archiveContents([[1]]), [])
        self.assertEqual(self.game.archiveContents(None), [])

    def test_loose_folders_move_where_the_mapper_puts_them(self):
        self.install()
        mod = self.tmp / "mods" / "Loose"
        for folder in (
            "Data/Public/x",
            "Public/Game",
            "localization/English",
            "Mods/LooseMod/GUI",
            "Root/Data/Generated",
            "Root/bin",
            "bin",
            "Script Extender",
            "Smaller Lutes/Generated",
            "Smaller Lutes/readme",
            "Workspace/Mods/W",
        ):
            (mod / folder).mkdir(parents=True, exist_ok=True)
        (mod / "Workspace" / "Mods" / "W" / "meta.lsx").write_text("<save/>")
        moves = conflicts.data_moves("Loose", mod, map_root=True)
        self.assertEqual(
            sorted((m["folder"], m["to"]) for m in moves),
            [
                ("Mods/LooseMod", "Data/Mods/LooseMod"),
                ("Public", "Data/Public"),
                ("Root/Data", "Data"),
                ("Smaller Lutes/Generated", "Data/Generated"),
                ("localization", "Data/localization"),
            ],
        )
        self.assertEqual({m["mod"] for m in moves}, {"Loose"})
        # Root Builder places Root/ itself
        self.assertNotIn("Root/Data", [m["folder"] for m in conflicts.data_moves("Loose", mod, map_root=False)])
        # MO2's refresh gets them with the paks
        answer = self.game.archiveContents([["Loose", str(mod)]])
        self.assertIn({"mod": "Loose", "folder": "Public", "to": "Data/Public"}, answer)

    def test_known_never_reads(self):
        self.install()
        a = self.pak_mod("ModA", UA)
        cache = self.game.pak_file_lists()
        self.assertIs(cache, self.game.pak_file_lists())
        self.assertEqual(cache.known(a / "ModA.pak"), (False, None))
        self.assertEqual(cache.known(a / "Gone.pak"), (True, None))
        cache.files(a / "ModA.pak")
        known, files = cache.known(a / "ModA.pak")
        self.assertTrue(known)
        self.assertIn("Public/ModA/Stats/Generated/Data/x.txt", files)

    def test_conflicts_of_survives_an_error(self):
        class Broken:
            def files(self, pak):
                raise RuntimeError("no")

        self.assertIsNone(conflicts.conflicts_of([("a", Path("a.pak"))], Broken()))

    def test_paks_now_survives_an_error(self):
        self.install()
        real = self.game.active_mods
        self.game.active_mods = lambda: 1 / 0
        try:
            self.assertIsNone(conflicts.paks_now(self.game))
        finally:
            self.game.active_mods = real


if __name__ == "__main__":
    unittest.main()
