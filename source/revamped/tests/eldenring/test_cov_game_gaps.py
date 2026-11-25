"""The launch questions when MO2 can't read or keep the user's answer, the
executable searches on odd code, and a Seamless Co-op copy that can't be
made for The Convergence."""

from __future__ import annotations

import json
import os
import struct
import unittest
from unittest import mock

from basic_games.games import game_eldenring_mo2 as er
from basic_games.games.eldenring import checks, reforged_ui

from fake_organizer import FakeOrganizer, appdata_folder, game_for
from test_cov_game_checks import CODE, DATA, call_site, make_pe, write
from test_cov_game_fakes import quiet_ui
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
        self.organizer.add_mod("Reforged", ["DLLs/reforged.dll"])
        game = self.game()
        app = self.exe(make_pe([(DATA, b"\0" * 32)], b"Gr v1.99.0#1\0dantelion"))
        with quiet_ui(checks, answer=0, check=True) as box, mock.patch.object(checks, "qWarning") as warn:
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
