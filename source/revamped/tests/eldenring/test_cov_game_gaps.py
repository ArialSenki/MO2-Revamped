"""The launch questions when MO2 can't read or keep the user's answer, the
executable searches on odd code, and a Seamless Co-op copy that can't be
made for The Convergence."""

from __future__ import annotations

import json
import os
import stat
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from PyQt6 import sip
from PyQt6.QtWidgets import QComboBox

from basic_games.games import game_eldenring_mo2 as er
from basic_games.games.eldenring import checks, environment, programs, reforged_ui

from fake_organizer import FakeModList, FakeOrganizer, appdata_folder, game_for
from test_cov_game_checks import CODE, DATA, call_site, make_pe, write
from test_cov_game_fakes import private_temp, quiet_ui
from test_reforged_ui import FakeRun, UiCase, reforged_mod, write_images
from test_reforged_ui import quiet_ui as reforged_quiet_ui


def break_persistence(organizer: FakeOrganizer) -> None:
    def boom(*args, **kwargs):
        raise RuntimeError("MO2 can't store it")

    organizer.persistent = boom
    organizer.setPersistent = boom


class PersistenceFails(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        break_persistence(self.organizer)

    def game(self):
        return game_for(self.organizer)

    def exe(self, data: bytes) -> str:
        path = self.organizer.game_dir / "Game" / "eldenring.exe"
        path.write_bytes(data)
        return str(path)

    def test_file_loader_choice(self):
        self.organizer.add_mod("Loose", ["parts/a.partsbnd.dcx"])
        game = self.game()
        app = self.exe(make_pe([(CODE, b"\0" * 0x100)], b"Gr v1.99.0#1\0dantelion"))
        with quiet_ui(checks, answer=0, check=True) as box, mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(game._file_loader_ready(app))
        self.assertIn("1.99", box.shown[0][2])
        self.assertIn("file loader choice", warn.call_args[0][0])

    def test_regulation_choice(self):
        self.organizer.add_mod("First", ["regulation.bin"])
        self.organizer.add_mod("Second", ["regulation.bin"])
        app = str(self.organizer.game_dir / "Game" / "eldenring.exe")
        with quiet_ui(checks, answer=0, check=True), mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(self.game()._regulation_conflict_ready(app))
        self.assertIn("regulation.bin choice", warn.call_args[0][0])

    def test_steam_cloud_choice(self):
        game = self.game()
        tool = str(self.organizer.base / "tools" / "launcher.exe")
        (self.organizer.base / er.EldenRingMo2Game.LaunchMethodsFilename).write_text(
            json.dumps({"methods": {os.path.normcase(os.path.abspath(tool)): "swap"}}), encoding="utf-8")
        with quiet_ui(checks, answer=0, check=True), mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(game._steam_cloud_swap_ready(tool))
        self.assertIn("Steam Cloud choice", warn.call_args[0][0])

    def test_save_extension_choice_and_game_version(self):
        game = self.game()
        app = self.exe(make_pe([(DATA, b"\0" * 32)], b"Gr v1.99.0#1\0dantelion"))
        # This test breaks persistence, so supply the resolved extension
        # directly rather than requiring a previously saved DLL approval.
        with mock.patch.object(game, "_mod_save_extension", return_value=("err", "ELDEN RING Reforged")), \
                quiet_ui(checks, answer=0, check=True) as box, mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(game._save_extension_ready(app))
        self.assertIn("1.99", box.shown[0][2])
        self.assertIn("save extension choice", warn.call_args[0][0])

    def test_convergence_seamless_copy(self):
        game = self.game()
        app = str(self.organizer.game_dir / "Game" / "eldenring.exe")
        self.organizer.settings[er.EldenRingMo2Game.NativeDllSetting] = False
        self.assertTrue(game._convergence_seamless_ready(app))
        self.organizer.settings[er.EldenRingMo2Game.NativeDllSetting] = True
        game._seamless_load_dll = lambda: setattr(game, "_convergence_seamless_error", "disk full")
        with quiet_ui(checks) as box:
            self.assertFalse(game._convergence_seamless_ready(app))
        self.assertIn("disk full", box.shown[0][2])
        game._seamless_load_dll = lambda: setattr(game, "_convergence_seamless_error", "")
        self.assertTrue(game._convergence_seamless_ready(app))


class ReforgedPersistenceFails(UiCase):
    def setUp(self):
        super().setUp()
        break_persistence(self.organizer)
        self.game = game_for(self.organizer)
        self.app = str(self.organizer.game_dir / "Game" / "eldenring.exe")

    def test_skipped_choice(self):
        reforged_mod(self.organizer)
        with reforged_quiet_ui(checks, answer=1, check=True), mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(self.game._reforged_ui_images_ready(self.app))
        self.assertIn("UI images choice", warn.call_args[0][0])

    def test_conflict_choice(self):
        root = reforged_mod(self.organizer)
        write_images(root / "menu/hi")
        self.organizer.add_mod("The Convergence", ["menu/hi/00_Solo.tpfbhd", "menu/hi/00_Solo.tpfbdt"])
        with reforged_quiet_ui(checks, answer=0, check=True), mock.patch.object(checks, "qWarning") as warn:
            self.assertTrue(self.game._reforged_ui_images_ready(self.app))
        self.assertIn("UI images choice", warn.call_args[0][0])


class OddCode(unittest.TestCase):
    cls = er.EldenRingMo2Game

    def test_jump_loops_end_the_search(self):
        code = bytearray(call_site(0x200))
        # a jump to itself: nine hops later the search gives up
        code[0x200] = 0xE9
        struct.pack_into("<i", code, 0x201, -5)
        self.assertIs(self.cls.file_loader_found(write(make_pe([(CODE, bytes(code))]))), False)

    def test_argument_setups_at_the_end_and_through_loops(self):
        setup = b"\x4C\x8B\xC0\x33\xD2\x48\x89\x44\x24\x20\x49\x8B\xC8"
        code = bytearray(0x300)
        # a setup whose call would be past the section
        code[0x300 - len(setup) - 1:0x300 - 1] = setup
        code[0x300 - 1] = 0xE8
        self.assertIs(self.cls.file_loader_found(write(make_pe([(CODE, bytes(code))]))), False)
        # a call into a jump loop
        code = bytearray(0x300)
        code[0x10:0x10 + len(setup)] = setup
        call = 0x10 + len(setup)
        code[call] = 0xE8
        struct.pack_into("<i", code, call + 1, 0x200 - (call + 5))
        code[0x200] = 0xE9
        struct.pack_into("<i", code, 0x201, -5)
        self.assertIs(self.cls.file_loader_found(write(make_pe([(CODE, bytes(code))]))), False)


class BackupsAndOverwrite(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.game = game_for(self.organizer)
        self.tmp = Path(tempfile.mkdtemp(prefix="er-gap-"))

    def test_route_saves_skip_links_and_unreadable_entries(self):
        route = self.tmp / "route"
        (route / "76561198000000001").mkdir(parents=True)
        (route / "76561198000000001" / "ER0000.sl2").write_bytes(b"x")
        target = self.tmp / "elsewhere"
        target.mkdir()
        (target / "ER0000.sl2").write_bytes(b"y")
        done = subprocess.run(["cmd", "/c", "mklink", "/J", str(route / "linked"), str(target)],
                              capture_output=True)
        try:
            files = self.game._route_save_files(route)
            self.assertEqual([f.name for f in files], ["ER0000.sl2"])
            self.assertEqual(len(files), 1)
            self.assertEqual(done.returncode, 0)
        finally:
            subprocess.run(["cmd", "/c", "rmdir", str(route / "linked")], capture_output=True)
        real = Path.is_symlink

        def is_symlink(path):
            if path.name == "76561198000000001":
                raise OSError("denied")
            return real(path)

        with mock.patch.object(Path, "is_symlink", is_symlink):
            self.assertEqual(self.game._route_save_files(route), [])
        self.assertFalse(self.game._is_link_or_junction(route / "missing"))

    def test_reparse_file_and_entries_that_cant_be_removed(self):
        file = self.tmp / "link.txt"
        file.write_bytes(b"x")
        real_lstat = os.lstat
        info = real_lstat(file)
        fake = os.stat_result((stat.S_IFREG | 0o644,) + tuple(info)[1:], {"st_file_attributes": 0x400})
        with mock.patch("os.lstat", return_value=fake), mock.patch("os.unlink") as unlink:
            self.assertEqual(self.game._remove_overwrite_entry(file), 1)
        unlink.assert_called_once()
        overwrite = Path(self.organizer.overwritePath())
        (overwrite / "stuck.txt").write_bytes(b"x")
        kept: list[str] = []
        with mock.patch.object(type(self.game), "_remove_overwrite_entry", side_effect=OSError("open elsewhere")):
            self.game._clear_overwrite_contents(overwrite)

    def test_online_launchers_that_cant_be_searched(self):
        self.organizer.add_mod("Reforged", [LAUNCHER])
        with mock.patch.object(Path, "glob", side_effect=OSError("denied")):
            self.assertEqual(self.game._online_launchers(), [])

    def test_the_program_list_follows_installs_and_toggles(self):
        self.organizer.add_mod("Reforged", [LAUNCHER])
        captured = {}

        def keep(kind):
            def register(modlist, callback):
                captured[kind] = callback
                return True

            return register

        selector = QComboBox()
        self.addCleanup(sip.delete, selector)
        selector.addItem("ELDEN RING (MO2)")
        syncs = []
        with mock.patch.object(FakeModList, "onModStateChanged", keep("state")),                 mock.patch.object(FakeModList, "onModInstalled", keep("installed")),                 mock.patch.object(FakeModList, "onModRemoved", keep("removed")),                 quiet_ui(programs):
            self.game._follow_reforged_online_programs(selector)
        with mock.patch.object(type(self.game), "_sync_reforged_online_programs", lambda g: syncs.append(1)),                 quiet_ui(programs):
            captured["state"]({"Reforged": 1})
            captured["state"]({"Other": 1})
            self.game._online_launchers_found = ["x"]
            captured["installed"]()
        self.assertIsNone(self.game._online_launchers_found)
        # the toggle of a Reforged mod and the install each queue one look at the list
        self.assertTrue(self.game._online_programs_sync_queued)


LAUNCHER = "_ReforgedOnline/internals/launcher/ReforgedLauncher.exe"


class EnvironmentGaps(unittest.TestCase):
    def setUp(self):
        appdata_folder()
        self.organizer = FakeOrganizer()
        self.before = dict(os.environ)
        self.addCleanup(self.restore)

    def restore(self):
        for key in set(os.environ) - set(self.before):
            os.environ.pop(key, None)
        os.environ.update(self.before)

    def test_copy_with_a_temp_path_too_long(self):
        long_temp = "C:\\" + "t" * 250
        with mock.patch("tempfile.gettempdir", return_value=long_temp):
            self.assertIsNone(environment._bridge_readable_copy("C:/x/a.ini"))

    def test_profile_path_that_stays_too_long(self):
        game = game_for(self.organizer)
        deep = self.organizer.profile_dir
        while len(str(deep)) < 270:
            deep = deep / "a-long-folder-name"
        os.makedirs("\\\\?\\" + str(deep), exist_ok=True)
        ini = deep / "eldenring_mo2_startup.ini"
        with open("\\\\?\\" + str(ini), "w", encoding="utf-8") as stream:
            stream.write("[Startup]\n")
        with mock.patch.object(environment, "_bridge_readable_copy", return_value=None),                 mock.patch.object(environment, "qWarning") as warn:
            game._activate_profile_config_environment(ini, [])
        self.assertTrue(any("259" in call[0][0] for call in warn.call_args_list))
        game._restore_profile_config_environment()

    def test_sound_folders_in_the_environment_and_their_limits(self):
        self.organizer.add_mod("Voices", ["sd/a.fsb"])
        game = game_for(self.organizer)
        ini = self.organizer.write_profile_ini("[Startup]\n")
        game._activate_profile_config_environment(ini, [])
        self.assertIn("Voices", os.environ[game.SoundFoldersEnvironment])
        game._restore_profile_config_environment()
        # a mod the list names but MO2 can't give
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            self.assertEqual(game._active_sound_folders(), [])
        # no Overwrite to ask
        with mock.patch.object(self.organizer, "overwritePath", side_effect=RuntimeError("closing")):
            self.assertEqual(len(game._active_sound_folders()), 1)
        # more folders than the environment holds
        long_name = "v" * 100  # the folder itself under 260 characters
        self.organizer.add_mod(long_name, ["sd/b.fsb"])
        with mock.patch.object(FakeModList, "allModsByProfilePriority", return_value=[long_name] * 400),                 mock.patch.object(environment, "qWarning") as warn:
            self.assertEqual(game._active_sound_folders(), [])
        self.assertIn("too many mods", warn.call_args[0][0])

    def test_the_compat_library_is_loaded_when_it_is_there(self):
        folder = Path(tempfile.mkdtemp(prefix="er-games-"))
        game = game_for(self.organizer)
        (folder / game.Me3Compat).write_bytes(b"MZ")
        with mock.patch.object(environment, "GAMES_DIR", folder):
            load = game._me3_compat_load([])
        self.assertTrue(load.library().endswith(game.Me3Compat))

    def test_an_earlier_initializer_value_comes_back(self):
        game = game_for(self.organizer)
        os.environ[game.NativeInitializerEnvironment] = "earlier"
        ini = self.organizer.write_profile_ini("[Startup]\n")
        game._activate_profile_config_environment(ini, [{"library": "C:/x/a.dll", "initializer": "Init"}])
        game._restore_profile_config_environment()
        self.assertEqual(os.environ[game.NativeInitializerEnvironment], "earlier")
