"""The BG3 plugin's remaining branches: unreadable folders and files, a load
order cut short or cancelled, the load order window, odd YAML and odd
installer layouts, non-ASCII log lines."""

from __future__ import annotations

import json
import os
import struct
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

import mobase
from PyQt6.QtCore import QDir
from PyQt6.QtWidgets import QApplication, QMessageBox

from basic_games.games.baldursgate3 import loadorder, mini_yaml, modsettings, saves, util
from basic_games.games.baldursgate3 import launch as launch_module
from basic_games.games.baldursgate3 import lspk, paks
from basic_games.games.baldursgate3.layout import BG3ModDataChecker
from basic_games.games.baldursgate3.plugins import diagnose, order_view
from harness import make_tree
from paktools import write_pak
from test_cov_launch import LaunchBase
from test_cov_lslib import FakeBox, RetrieverBase, export_zip
from basic_games.games.baldursgate3 import lslib
from test_plugin import PluginBase, UA


class FakeCache:
    """read_mods' cache: what it knows and what an earlier start read."""

    def __init__(self, info=None, stale=None, error=None):
        self._info, self._stale, self._error = info, stale, error

    def get(self, pak):
        return None

    def stale(self, pak):
        return self._stale

    def info(self, pak, divine):
        if self._error:
            raise self._error
        return self._info


class ReadModsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-gap-"))
        (self.tmp / "A.pak").write_bytes(b"x")

    def test_canceled_between_paks(self):
        answers = iter([False, True])
        with self.assertRaises(loadorder.Canceled):
            loadorder.read_mods([("A", self.tmp)], FakeCache({}), None, canceled=lambda: next(answers))

    def test_needs_lslib_uses_what_an_earlier_start_read(self):
        info = {"kind": "override"}
        cache = FakeCache(stale=info, error=loadorder.NeedsLSLib("x"))
        entry = loadorder.read_mods([("A", self.tmp)], cache, None)[0]
        self.assertEqual(entry.needs_lslib, ["A.pak"])
        self.assertEqual(entry.stale, ["A.pak"])
        # an override: no module of its own
        self.assertEqual(entry.overrides, ["A.pak"])
        # nothing known from before: it is only listed as needing LSLib
        entry = loadorder.read_mods([("A", self.tmp)], FakeCache(error=loadorder.NeedsLSLib("x")), None)[0]
        self.assertEqual(entry.needs_lslib, ["A.pak"])
        self.assertEqual(entry.stale, [])
        self.assertEqual(entry.modules, [])

    def test_plan_of_needs_and_problems(self):
        entry = loadorder.ModEntry("M", self.tmp)
        entry.needs_lslib = ["A.pak", "B.pak"]
        entry.stale = ["B.pak"]
        base = dict(modsettings.GUSTAVX)
        entry.modules = [dict(base, mod="M", pak="A.pak")]
        plan = loadorder.make_plan([entry], None)
        # a base module in a mod is never added twice, and a stale pak is
        # not asked for again
        self.assertEqual(plan.needs_lslib, [("M", "A.pak")])
        self.assertTrue(plan.problems())
        self.assertFalse(loadorder.Plan().problems())

    def test_write_with_a_backup_folder_that_cant_be_made(self):
        profile = self.tmp / "modsettings.lsx"
        profile.write_text("old order", encoding="utf-8")
        blocker = self.tmp / "backups"
        blocker.write_text("a file in the way")
        self.assertTrue(loadorder.write(profile, "new order", blocker))
        self.assertEqual(profile.read_text(encoding="utf-8"), "new order")

    def test_changed_since(self):
        folder = self.tmp / "ws"
        (folder / "sub").mkdir(parents=True)
        (folder / "sub" / "f.txt").write_text("x")
        future = time.time() + 1000
        past = time.time() - 1000
        # the folder itself is newer than the pak
        self.assertTrue(loadorder.changed_since(folder, past))
        for p in (folder / "sub" / "f.txt", folder / "sub", folder):
            os.utime(p, (past - 50, past - 50))
        self.assertFalse(loadorder.changed_since(folder, past))
        os.utime(folder / "sub" / "f.txt", (future, future))
        self.assertTrue(loadorder.changed_since(folder, past))
        os.utime(folder / "sub" / "f.txt", (past - 50, past - 50))
        with mock.patch("os.path.getmtime", side_effect=OSError("gone")):
            self.assertTrue(loadorder.changed_since(folder, past))

    def test_debug_summary(self):
        logged = []
        with mock.patch.object(loadorder, "log_debug", logged.append):
            loadorder.debug_summary(loadorder.Plan())
        self.assertIn("0 modules", logged[0])


class LayoutTest(PluginBase):
    def test_wrapper_needs_one_folder(self):
        checker = BG3ModDataChecker()
        two = make_tree(["A/bin/x.dll", "B/bin/y.dll"])
        self.assertIsNone(checker._wrapper(two))
        # a file in the way of the folder: nothing to unwrap
        self.assertIsNone(checker._wrapper(make_tree(["only.dll"])))

    def test_mapped_folder_is_data(self):
        checker = BG3ModDataChecker()
        self.assertIs(checker.dataLooksValid(make_tree(["Root/Data/x.txt"])), mobase.ModDataChecker.VALID)
        self.assertIs(checker._check(make_tree(["SE_CONFIG/x.json"])), mobase.ModDataChecker.VALID)

    def test_unfold_folders_are_read_inside(self):
        from basic_games.basic_features import GlobPatterns
        from basic_games.basic_features.basic_mod_data_checker import BasicModDataChecker

        checker = BG3ModDataChecker()
        BasicModDataChecker.__init__(checker, GlobPatterns(unfold=["wrap"], valid=["bin"]))
        self.assertIs(checker._check(make_tree(["wrap/bin/x.dll"])), mobase.ModDataChecker.VALID)
        # an unfold name that is a file is not a mod
        self.assertIs(checker._check(make_tree(["wrap"])), mobase.ModDataChecker.INVALID)

    def test_wrapper_named_like_a_game_folder_is_not_unwrapped(self):
        checker = BG3ModDataChecker()
        self.assertIsNone(checker._wrapper(make_tree(["Public/Mod/x.txt"])))

    def test_top_level_data_folder_is_mapped(self):
        self.install()
        root = self.organizer.add_mod("D", ["Data/Public/D/x.txt"])
        mapped = {Path(m.source): Path(m.destination) for m in self.game.mapper().mappings()}
        self.assertIn(root / "Data", mapped)


class UtilTest(unittest.TestCase):
    def test_non_ascii_log_goes_through_logging(self):
        with self.assertLogs("mo2revamped", level="DEBUG") as logs:
            util.log_info("José's mod Ánimo")
        self.assertIn("José", logs.output[0])
        util.log_info("plain ascii")

    def test_root_builder_check_survives_a_broken_organizer(self):
        class Broken:
            def isPluginEnabled(self, name):
                raise RuntimeError("not ready")

        self.assertFalse(util.root_builder_enabled(Broken()))


class SavesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-saves-"))

    def test_preview_of_a_folder_that_is_gone(self):
        self.assertIsNone(saves.preview_of(self.tmp / "nope" / "Save.lsv"))

    def test_list_skips_a_save_it_cannot_stat(self):
        for name in ("A", "B"):
            (self.tmp / "Story" / name).mkdir(parents=True)
            (self.tmp / "Story" / name / "Save.lsv").write_bytes(b"x")
        real = Path.stat

        def stat(path, *args, **kwargs):
            if path.parent.name == "B" and path.suffix == ".lsv":
                raise OSError("being written")
            return real(path, *args, **kwargs)

        with mock.patch.object(Path, "stat", stat):
            listed = saves.list_saves(self.tmp / "Story")
        self.assertEqual([Path(s.getFilepath()).parent.name for s in listed], ["A"])
        # the info of a save that vanished
        self.assertIsNone(saves.save_info(self.tmp / "gone.lsv"))

    def test_list_and_info_of_odd_saves(self):
        folder = self.tmp / "Story" / "Hero__Camp"
        folder.mkdir(parents=True)
        lsv = folder / "Hero__Camp.lsv"
        write_pak(lsv, {"SaveInfo.json": json.dumps(["not", "a", "record"]).encode()})
        self.assertIsNone(saves.save_info(lsv))
        game = saves.BG3SaveGame(lsv)
        self.assertEqual(game.getName(), saves.folder_parts(lsv)[1])
        self.assertEqual(game.allFiles(), [game.getFilepath()])


class PakInfoTest(unittest.TestCase):
    def test_override_logged_once(self):
        tmp = Path(tempfile.mkdtemp(prefix="bg3-ov-"))
        pak = tmp / "Over.pak"
        write_pak(pak, {"Public/x.txt": b"x"})
        cache = paks.PakCache(tmp / "cache.json")
        logged = []
        with mock.patch.object(paks, "log_info", logged.append):
            info = cache.info(pak, None)
        self.assertEqual(info.get("kind"), "override")
        self.assertTrue(any("loads as an override" in line for line in logged))


class ModSettingsTest(unittest.TestCase):
    def test_odd_files(self):
        self.assertEqual(modsettings.parse("<save><region id='x'/></save>").modules, [])
        text = (
            "<save><region id='ModuleSettings'><node id='root'><children>"
            "<node id='Mods'><children>"
            "<node id='Other'/>"
            "<node id='ModuleShortDesc'><attribute id='UUID' type='guid' value=''/></node>"
            "</children></node></children></node></region></save>"
        )
        self.assertEqual(modsettings.parse(text).modules, [])


class MiniYamlTest(unittest.TestCase):
    def test_scalars_and_bad_text(self):
        out: list[str] = []
        mini_yaml._emit("x", 2, out)
        self.assertEqual(out, ["  x"])
        self.assertEqual(mini_yaml.dumps(5), "5\n")
        self.assertEqual(mini_yaml.dumps("x"), "x\n")
        for text in ('"\\u12"', 'a: "\\u12"', "k:\n  a: 1\n  - 2", "- 1\nx: 2", "a:\n  b: 1\n c: 2"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                mini_yaml.loads(text)
        self.assertEqual(mini_yaml.loads("k: a: b"), {"k": "a: b"})
        self.assertEqual(mini_yaml.loads("k:\nj: 1"), {"k": None, "j": 1})
        self.assertIsNone(mini_yaml._Block([(0, "a", "a")]).node(2))
        self.assertIsNone(mini_yaml._Block([]).node(0))


class LspkTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-lspk-"))

    def good(self) -> bytes:
        path = self.tmp / "good.pak"
        write_pak(path, {"x.txt": b"hello"})
        return path.read_bytes()

    def test_lz4_match_past_the_block(self):
        # token: 0 literals, match length 4+15..., offset 1 into an empty output
        with self.assertRaises(lspk.Damaged):
            lspk.lz4_block(bytes([0x10, 0x61, 0x01, 0x00, 0x0F, 0xFF, 0x01, 0x00]), 3)

    def test_cut_files(self):
        data = self.good()
        header = struct.unpack_from("<4sI", data)
        self.assertEqual(header[0], b"LSPK")
        # a package cut at every length: always Damaged or Unsupported, never a crash
        for cut in range(0, len(data), 7):
            path = self.tmp / "cut.pak"
            path.write_bytes(data[:cut])
            try:
                package = lspk.Package(path)
                for entry in package.entries:
                    package.read(entry)
            except (lspk.Damaged, lspk.Unsupported):
                pass
        # a file whose offset lies beyond the end
        package = lspk.Package(self.tmp / "good.pak")
        entry = package.entries[0]
        entry.offset = 10**6
        with self.assertRaises(lspk.Damaged):
            package.read(entry)
        entry.offset = 0
        entry.size_on_disk = entry.size = os.path.getsize(self.tmp / "good.pak") + 5
        with self.assertRaises(lspk.Damaged):
            package.read(entry)


class LspkRacesTest(unittest.TestCase):
    """A file that is shorter than its size said (cut while it was read)."""

    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="bg3-lspk-race-"))
        self.path = self.tmp / "p.pak"
        write_pak(self.path, {"x.txt": b"hello"})

    def lying_size(self):
        real = os.fstat

        def fake(fd):
            return mock.Mock(st_size=real(fd).st_size + 10**6)

        return mock.patch("os.fstat", fake)

    def test_handler_of_odd_numbers(self):
        for error in (struct.error("x"), OverflowError("x"), MemoryError()):
            with mock.patch.object(lspk.Package, "_read_index", side_effect=error),                     self.assertRaises(lspk.Damaged):
                lspk.Package(self.path)

    def test_file_list_cut_short(self):
        data = bytearray(self.path.read_bytes())
        list_offset = struct.unpack_from("<IQ", data, 4)[1]
        # nothing after the list offset: the 8 bytes of the list's head aren't there
        self.path.write_bytes(bytes(data[:list_offset]))
        with self.lying_size(), self.assertRaises(lspk.Damaged):
            lspk.Package(self.path)
        # a head that promises more list than the file holds
        num, compressed = struct.unpack_from("<ii", data, list_offset)
        struct.pack_into("<ii", data, list_offset, num, compressed + 500)
        self.path.write_bytes(bytes(data))
        with self.lying_size(), self.assertRaises(lspk.Damaged):
            lspk.Package(self.path)

    def test_file_cut_short(self):
        package = lspk.Package(self.path)
        entry = package.entries[0]
        entry.offset = os.path.getsize(self.path) - 2
        entry.size_on_disk = entry.size = 5
        with self.lying_size(), self.assertRaises(lspk.Damaged):
            package.read(entry)


class OrderViewTest(LaunchBase):
    def test_rows_with_every_note(self):
        plan = loadorder.Plan()
        plan.base = [dict(modsettings.GUSTAVX)]
        plan.modules = [{"name": "M", "mod": "ModA", "uuid": "u", "version64": 0}]
        plan.external = [{"name": "E", "uuid": "e"}]
        plan.older = [("ModA (M)", "Lib", "2.0", "1.0")]
        plan.conflicts = [("ModA (M)", "Other")]
        plan.needs_se = ["ModA"]
        rows = order_view.rows(plan)
        self.assertEqual(len(rows), 3)
        self.assertIn("needs the Script Extender", rows[1][3])

    def test_the_window_in_each_state(self):
        class Launch:
            plan = None
            reading = False

            def quick_plan(self):
                return self.plan

            def read_in_background(self):
                return self.reading

        class Game:
            def __init__(self):
                self.l = Launch()

            def launch(self):
                return self.l

        game = Game()
        organizer = mock.MagicMock()
        dialog = order_view.LoadOrderDialog(game, organizer)
        self.assertFalse(dialog._fix.isEnabled())
        self.assertIn("couldn't be worked out", dialog._summary.text())
        plan = loadorder.Plan()
        plan.modules = [{"name": "M", "mod": "ModA", "uuid": "u", "version64": 0}]
        plan.older = [("ModA", "Lib", "2.0", "1.0")]
        plan.conflicts = [("ModA", "Other")]
        plan.late_mods = [("ModA", "Dep")]
        game.l.plan = plan
        game.l.reading = True
        dialog._refresh()
        self.assertIn("still being read", dialog._summary.text())
        self.assertTrue(dialog._fix.isEnabled())
        # asking and answering no leaves the list; yes moves and refreshes
        with mock.patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.No):
            dialog._move_up()
        organizer.modList().setPriority.assert_not_called()
        with mock.patch.object(QMessageBox, "question", return_value=QMessageBox.StandardButton.Yes), \
                mock.patch.object(order_view, "fix_order") as fix:
            dialog._move_up()
        fix.assert_called_once()


class DiagnoseTimerTest(LaunchBase):
    def test_poll_later_schedules(self):
        self.install()
        check = diagnose.BG3LoadOrderCheck()
        self.assertTrue(check.init(self.organizer))
        with mock.patch("PyQt6.QtCore.QTimer.singleShot") as single:
            check._poll_later()
        single.assert_called_once()
        check._game = lambda: None
        check._poll()


class LaunchGapsTest(LaunchBase):
    def test_canceled_reading_stops_the_game(self):
        self.install()
        launch = self.game.launch()
        with mock.patch.object(type(launch), "_read", return_value=None):
            self.assertFalse(self.run_game())
        # LSLib declined for a pak that needs it: the game doesn't start either
        with mock.patch.object(type(launch), "_read", return_value=[]),                 mock.patch.object(type(launch), "_fix_lslib_needs", return_value=False):
            self.assertFalse(self.run_game())

    def test_game_parts(self):
        game_dir = self.install()
        self.game.forced_dlls = lambda: []
        self.assertEqual(self.game.executableForcedLoads(), [])
        self.organizer.setPluginSetting("Baldur's Gate 3 Plugin", "force_load_dlls", True)
        self.assertEqual(self.game.executableForcedLoads(), [])
        story = self.tmp / "Saves" / "Story" / "Hero__Camp"
        story.mkdir(parents=True)
        write_pak(story / "Hero__Camp.lsv", {"x": b"x"})
        listed = self.game.listSaves(QDir(str(self.tmp / "Saves")))
        self.assertEqual(len(listed), 1)
        self.game._base_dlls = None
        with mock.patch.object(Path, "glob", side_effect=OSError("locked")):
            self.assertEqual(self.game.base_dlls(), set())

    def test_pack_when_the_pak_time_cant_be_read(self):
        root = self.organizer.add_mod("W", ["Packed/Mods/Packed/meta.lsx"])
        game = self.game
        pak = loadorder.workspace_pak(game.overwrite_path, "W", root / "Packed")
        pak.parent.mkdir(parents=True, exist_ok=True)
        pak.write_bytes(b"old")

        class Divine:
            packed = []

            def pack(self, folder, target):
                self.packed.append(folder)
                return False

            def read(self, target):
                raise ValueError("unreadable")

        divine = Divine()
        entry = self.entry("W", workspaces=[root / "Packed"])
        with mock.patch.object(loadorder, "changed_since", side_effect=OSError("gone")):
            game.launch()._pack(entry, root / "Packed", divine)
        self.assertEqual(divine.packed, [root / "Packed"])

    def test_crash_check_folders_that_cant_be_read_or_moved(self):
        self.install()
        check = self.organizer.overwrite / "ModCrashSanityCheck"
        check.mkdir(parents=True)
        (check / "x").write_text("crash")
        real_iterdir = Path.iterdir

        def iterdir(path):
            if path.name == "ModCrashSanityCheck":
                raise OSError("locked")
            return real_iterdir(path)

        with mock.patch.object(Path, "iterdir", iterdir):
            self.game.launch().clear_crash_check()
        self.assertTrue((check / "x").exists())
        logged = []
        with mock.patch("shutil.move", side_effect=OSError("in use")), \
                mock.patch.object(launch_module, "log_warning", logged.append):
            self.game.launch().clear_crash_check()
        self.assertTrue(any("couldn't move" in line for line in logged))

    def test_logs_that_cant_be_listed_or_moved_and_odd_level_caches(self):
        self.install()
        overwrite = self.organizer.overwrite
        (overwrite / "a.log").write_text("log")
        launch = self.game.launch()
        exe = str(Path(self.game.gameDirectory().absolutePath(), "bin/bg3.exe"))
        real_rglob = Path.rglob

        def rglob(path, pattern):
            if path == overwrite and pattern == "*":
                raise OSError("locked")
            return real_rglob(path, pattern)

        with mock.patch.object(Path, "rglob", rglob):
            self.game._on_finished_run(exe, 0)
        self.assertTrue((overwrite / "a.log").exists())
        logged = []
        with mock.patch.object(Path, "replace", side_effect=OSError("in use")), \
                mock.patch.object(launch_module, "log_debug", logged.append):
            self.game._on_finished_run(exe, 0)
        self.assertIn("in use", logged)
        # a level cache folder that vanishes while it is looked at
        (overwrite / "LevelCache" / "X").mkdir(parents=True)
        self.organizer.setPluginSetting(
            "Baldur's Gate 3 Plugin", "delete_levelcache_folders_older_than_x_days", 1)
        real_stat = Path.stat

        def stat(path, *a, **k):
            if path.parent.name == "LevelCache":
                raise OSError("gone")
            return real_stat(path, *a, **k)

        with mock.patch.object(Path, "stat", stat):
            launch._clean_level_cache()
        self.assertTrue((overwrite / "LevelCache" / "X").exists())

    def test_dotnet_box_links_and_events(self):
        launch_module.process_events()
        labels = [mock.MagicMock()]

        class LinkBox(FakeBox):
            def findChildren(self, kind):
                return labels

        self.install()
        exe = self.tmp / "BG3MM" / "BG3ModManager.exe"
        exe.parent.mkdir()
        exe.write_bytes(b"MZ")
        exe.with_name("BG3ModManager.runtimeconfig.json").write_text(json.dumps(
            {"runtimeOptions": {"framework": {"name": "Microsoft.WindowsDesktop.App", "version": "99.0.0"}}}))
        with mock.patch.object(launch_module, "QMessageBox", LinkBox):
            launch_module.check_dotnet_before_run(self.game, str(exe))
        labels[0].setOpenExternalLinks.assert_called_with(True)


class LSLibGapsTest(RetrieverBase):
    def test_local_archive_that_fails_in_a_way_of_its_own(self):
        export_zip(self.utils.tools_dir / "ExportTool-v1.20.3.zip")
        self.retriever._install_tools = mock.Mock(side_effect=RuntimeError("odd"))
        FakeBox.accept = False
        self.assertFalse(self.retriever.download_lslib_if_missing())
        # unusable, not damaged: the archive stays
        self.assertTrue((self.utils.tools_dir / "ExportTool-v1.20.3.zip").exists())

    def test_download_that_does_not_install(self):
        asset = {"name": "ExportTool-v2.0.zip", "browser_download_url": "https://github.com/x"}
        self.retriever._latest_asset = lambda: asset
        self.retriever._download = lambda a, p: export_zip(p) and True
        self.retriever._install_tools = lambda *a: False
        self.assertFalse(self.retriever.download_lslib_if_missing())

    def test_damaged_archive_that_cannot_be_removed(self):
        archive = self.tmp / "a.zip"
        archive.write_bytes(b"x")
        with mock.patch.object(Path, "unlink", side_effect=OSError("locked")),                 mock.patch.object(lslib, "qWarning") as warn:
            lslib._remove_damaged(archive)
        self.assertIn("locked", warn.call_args[0][0])

    def test_member_through_a_junction_leaves_the_folder(self):
        import subprocess

        root = self.tmp / "tools"
        outside = self.tmp / "outside"
        root.mkdir()
        outside.mkdir()
        done = subprocess.run(["cmd", "/c", "mklink", "/J", str(root / "link"), str(outside)],
                              capture_output=True)
        if done.returncode != 0:
            self.skipTest("no junctions here")
        self.assertIsNone(lslib._safe_member("link/x.dll", root))
        self.assertEqual(lslib._safe_member("sub/x.dll", root), Path("sub/x.dll"))
