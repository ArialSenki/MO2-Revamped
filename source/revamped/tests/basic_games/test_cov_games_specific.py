"""The third-party games with logic of their own: mod data checkers, save
parsers, file mappings, detection. Every folder is made by the test, every
user folder redirected there (see games_rig)."""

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
from PyQt6.QtCore import QDir, QFileInfo

from basic_games.basic_features import basic_save_game_info as info
from games_rig import GAMES, Rig, game_classes, load_named
from harness import make_tree, tree_paths

VALID, FIXABLE, INVALID = mobase.ModDataChecker.VALID, mobase.ModDataChecker.FIXABLE, mobase.ModDataChecker.INVALID


def game_class(module_name: str, class_name: str):
    return getattr(load_named(module_name), class_name)


def checker_of(rig: Rig):
    return rig.feature(mobase.ModDataChecker)


class Msfs(unittest.TestCase):
    def test_data_directory(self) -> None:
        with Rig(game_class("game_msfs2020", "MSFS2020Game")) as rig:
            roaming = rig.home / "APPDATA" / "Microsoft Flight Simulator"
            # no UserCfg.opt: the default folder
            self.assertEqual(
                Path(rig.game.dataDirectory().absolutePath()), roaming / "Packages" / "Community"
            )
            roaming.mkdir(parents=True)
            cfg = roaming / "UserCfg.opt"
            cfg.write_text('{\nSomething 1\nInstalledPackagesPath "D:\\Päckchen"\n}\n', encoding="utf-8")
            # a line that doesn't name the path: the default
            self.assertEqual(
                Path(rig.game.dataDirectory().absolutePath()), roaming / "Packages" / "Community"
            )
            cfg.write_text('{\nInstalledPackagesPath = "D:\\Päckchen"\n}\n', encoding="utf-8")
            self.assertEqual(
                Path(rig.game.dataDirectory().absolutePath()), Path("D:/Päckchen/Community")
            )
            cfg.write_bytes(b'InstalledPackagesPath = "D:\\Bad\xff"\n')
            self.assertTrue(rig.game.dataDirectory().absolutePath().endswith("/Community"))


class Control(unittest.TestCase):
    def test_forced_loads_without_the_base_method(self) -> None:
        with Rig(game_class("game_control", "ControlGame")) as rig:
            with mock.patch(
                "basic_games.basic_game.BasicGame.executableForcedLoads", side_effect=AttributeError("old MO2")
            ):
                forced = rig.game.executableForcedLoads()
            self.assertEqual(len(forced), 2 * len(rig.game.executables()))
            self.assertEqual({f.library() for f in forced}, {"iphlpapi.dll", "xinput1_4.dll"})


class Gta(unittest.TestCase):
    def test_mods_folder_made_with_its_parents(self) -> None:
        for name, cls in (
            ("game_gta-3-de", "GTA3DefinitiveEditionGame"),
            ("game_gta-san-andreas-de", None),
            ("game_gta-vice-city-de", None),
        ):
            module = load_named(name)
            cls = game_classes(module)[0]
            with Rig(cls) as rig:
                mods = Path(rig.game.dataDirectory().absolutePath())
                self.assertFalse(mods.exists())
                rig.game.initializeProfile(QDir(str(rig.base)), mobase.ProfileSetting.MODS)
                self.assertTrue(mods.is_dir())
                # already there: no error
                rig.game.initializeProfile(QDir(str(rig.base)), mobase.ProfileSetting.MODS)
                checker = checker_of(rig)
                self.assertEqual(checker.dataLooksValid(make_tree(["X.PAK"])), VALID)
                self.assertEqual(checker.dataLooksValid(make_tree(["x.txt", "dir/"])), INVALID)
                self.assertEqual(checker.dataLooksValid(make_tree([])), INVALID)


class Kcd(unittest.TestCase):
    def test_profile_files_and_mods_folder(self) -> None:
        with Rig(game_class("game_kingdomcomedeliverance", "KingdomComeDeliveranceGame")) as rig:
            documents = Path(rig.game.documentsDirectory().absolutePath())
            documents.mkdir(parents=True, exist_ok=True)
            mods = Path(rig.game.dataDirectory().absolutePath())
            rig.game.initializeProfile(QDir(str(rig.base)), mobase.ProfileSetting.CONFIGURATION)
            for name in rig.game.iniFiles():
                self.assertTrue((documents / name).is_file())
            self.assertTrue(mods.is_dir())
            # an existing .cfg is left as it is
            (documents / "user.cfg").write_text("keep", encoding="utf-8")
            rig.game.initializeProfile(QDir(str(rig.base)), mobase.ProfileSetting.CONFIGURATION)
            self.assertEqual((documents / "user.cfg").read_text(encoding="utf-8"), "keep")


class MountAndBlade(unittest.TestCase):
    def test_checker(self) -> None:
        with Rig(game_class("game_mountandblade2", "MountAndBladeIIGame")) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["Native/SubModule.xml"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Zzz/SubModule.txt"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Zzz/bin/x.dll", "x.txt"])), INVALID)


class DarkMessiah(unittest.TestCase):
    def test_save_preview(self) -> None:
        with Rig(game_class("game_darkmessiahofmightandmagic", "DarkMessiahOfMightAndMagicGame")) as rig:
            save = rig.touch("SAVE/slot 1 ü.sav")
            read = rig.game._read_save_tga
            self.assertIsNone(read(save))  # no .tga
            header = b"\0" * 8 + struct.pack("<HHHHBB", 0, 0, 2, 1, 24, 0)
            rig.touch("SAVE/slot 1 ü.tga", header + b"\x01\x02\x03" * 2)
            image = read(save)
            self.assertEqual((image.width(), image.height()), (2, 1))
            rig.touch("SAVE/slot 1 ü.tga", header[:16] + struct.pack("<BB", 32, 0) + b"abcd" * 2)
            self.assertIsNone(read(save))  # not 24 bits
            rig.touch("SAVE/slot 1 ü.tga", b"short")
            self.assertIsNone(read(save))  # cut short
            # a header bigger than its pixels: Qt read past the end of the data
            big = b"\0" * 8 + struct.pack("<HHHHBB", 0, 0, 64, 64, 24, 0)
            rig.touch("SAVE/slot 1 ü.tga", big + b"\x01\x02\x03" * 2)
            self.assertIsNone(read(save))
            # rows of 3 bytes: each row starts right after the one before (Qt
            # took rows as 4-byte aligned without being told the line length)
            tall = b"\0" * 8 + struct.pack("<HHHHBB", 0, 0, 1, 2, 24, 0)
            rig.touch("SAVE/slot 1 ü.tga", tall + b"\x01\x02\x03\x04\x05\x06")
            image = read(save)
            self.assertEqual((image.width(), image.height()), (1, 2))
            self.assertEqual(image.pixelColor(0, 1).getRgb()[:3], (4, 5, 6))


class Kerbal(unittest.TestCase):
    def test_saves(self) -> None:
        cls = game_class("game_kerbalspaceprogram", "KerbalSpaceProgramGame")
        with Rig(cls) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("persistent.sfs", root=saves / "My Save")
            [save] = rig.game.listSaves(QDir(str(saves)))
            self.assertEqual(save.getName(), "persistent")
            self.assertEqual(save.getSaveGroupIdentifier(), "My Save")
            self.assertEqual(save.allFiles(), [save.getFilepath()])
            # a banner next to the save's folder is part of the save
            banner = rig.touch("persistent.png", root=saves / "My Save" / "banners")
            self.assertEqual(save.allFiles(), [save.getFilepath(), banner.as_posix()])
            # the preview the info feature asks for is that same file
            widget = rig.feature(info.BasicGameSaveGameInfo).getSaveGameWidget(None)
            self.assertEqual(Path(widget._get_preview(Path(save.getFilepath()))), banner)


class Zeus(unittest.TestCase):
    def test_checker_and_fix(self) -> None:
        with Rig(game_class("game_zeusandposeidon", "ZeusAndPoseidonGame")) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["Camp/Camp.pak", "Camp.pak"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Camp/Camp.pak"])), FIXABLE)
            self.assertEqual(checker.dataLooksValid(make_tree(["Camp/other.pak"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["a/x", "b/y"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["only.txt"])), INVALID)
            fixed = checker.fix(make_tree(["Camp/Camp.pak"]))
            self.assertEqual(tree_paths(fixed), ["Camp.pak", "Camp/Camp.pak"])
            # nothing to fix: a file first, or no pak in the folder
            self.assertIsNone(checker.fix(make_tree(["a.txt"])))
            self.assertIsNone(checker.fix(make_tree(["Camp/other.pak"])))


class Divinity(unittest.TestCase):
    def test_checker_and_mappings(self) -> None:
        cls = game_class("game_divinityoriginalsinee", "DivinityOriginalSinEnhancedEditionGame")
        with Rig(cls) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["Public/x"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["docs_mod/Mods/x"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["A.PAK"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["x.txt", "Other/y"])), INVALID)
            self.assertEqual(rig.game.primarySources(), ["divinityoriginalsin"])

            files = {
                "DOCS_MOD": [str(rig.base / "mods/m/DOCS_MOD/a.txt")],
                "DOCS_MOD\\Sub": [str(rig.base / "mods/m/DOCS_MOD/Sub/b.txt")],
            }
            folders = {"DOCS_MOD": ["Sub"], "DOCS_MOD\\Sub": []}
            calls = []

            def find_files(path, filter):
                calls.append(path)
                self.assertTrue(filter("anything"))
                return files.get(path, [])

            rig.organizer.findFiles = find_files
            rig.organizer.listDirectories = lambda path: folders.get(path, [])
            mapping = rig.game.mappings()
            self.assertEqual([m.source for m in mapping], files["DOCS_MOD"] + files["DOCS_MOD\\Sub"])
            docs = rig.game.documentsDirectory().absoluteFilePath("Mods")
            self.assertEqual(
                [Path(m.destination) for m in mapping], [Path(docs) / "a.txt", Path(docs) / "Sub" / "b.txt"]
            )
            self.assertTrue(all(m.createTarget and not m.isDirectory for m in mapping))


class FinalFantasy7(unittest.TestCase):
    def test_mappings(self) -> None:
        with Rig(game_class("game_finalfantasy7remake", "FinalFantasy7RemakeGame")) as rig:
            self.assertEqual(rig.game.mappings()[0].isDirectory, True)
            # no active mod: only the overwrite mapping
            self.assertEqual(len(rig.game.mappings()), 1)
            for name in ("modA", "modB"):
                rig.organizer.add_mod(name, ["readme.txt"])
            rig.organizer.mods.joinpath("modA/x.pak").write_bytes(b"1")
            rig.organizer.mods.joinpath("modA/skip.txt").write_bytes(b"1")
            rig.organizer.mods.joinpath("modB/Folder").mkdir()
            rig.organizer.add_mod("modC", ["readme.txt"], active=False)
            mappings = rig.game.mappings()
            self.assertEqual(len(mappings), 3)
            mods = Path(rig.gamedir) / "End" / "Content" / "Paks" / "~mods"
            self.assertEqual(Path(mappings[0].destination), mods)
            self.assertEqual(Path(mappings[1].destination), mods / "0_x.pak")
            self.assertEqual(Path(mappings[2].destination), mods / "1_Folder")
            self.assertTrue(mappings[2].isDirectory)
            # ten active mods: two digits
            for i in range(8):
                rig.organizer.add_mod(f"mod{i}", ["readme.txt"])
                (rig.organizer.mods / f"mod{i}" / f"p{i}.pak").write_bytes(b"1")
            names = [Path(m.destination).name for m in rig.game.mappings()[1:]]
            self.assertIn("00_x.pak", names)
            self.assertIn("09_p7.pak", names)


class MasterDuel(unittest.TestCase):
    def test_user_data_and_mappings(self) -> None:
        with Rig(game_class("game_masterduel", "MasterDuelGame")) as rig:
            local = rig.gamedir / "LocalData"
            # the game has not made its folders yet
            self.assertEqual(Path(rig.game.userDataDir()), local)
            (rig.gamedir / "LocalData").mkdir()
            self.assertEqual(Path(rig.game.userDataDir()), local)
            self.assertIsNone(rig.game._userDataDirCached)
            (local / "a1b2c3d4").mkdir()
            self.assertEqual(Path(rig.game.userDataDir()), local / "a1b2c3d4")
            self.assertEqual(Path(rig.game.dataDirectory().absolutePath()), local / "a1b2c3d4")
            # cached
            (local / "a1b2c3d4").rmdir()
            self.assertEqual(Path(rig.game.userDataDir()), local / "a1b2c3d4")
            [executable] = rig.game.executables()
            self.assertEqual(executable.arguments(), ["-popupwindow"])
            # mods with an AssetBundle folder, active ones only
            rig.organizer.add_mod("bundle", ["AssetBundle/x.bin"])
            rig.organizer.add_mod("plain", ["y.bin"])
            rig.organizer.add_mod("off", ["AssetBundle/z.bin"], active=False)
            self.assertEqual(rig.game.getUnityDataMods(), ["bundle"])
            [mapping] = rig.game.mappings()
            self.assertEqual(Path(mapping.source), rig.organizer.mods / "bundle" / "AssetBundle")
            self.assertTrue(mapping.destination.endswith("masterduel_Data/StreamingAssets/AssetBundle"))
            self.assertTrue(mapping.isDirectory and not mapping.createTarget)


class Subnautica(unittest.TestCase):
    def setUp(self) -> None:
        self.module = load_named("game_subnautica")
        self.cls = self.module.SubnauticaGame

    def test_checker(self) -> None:
        for qmods in (False, True):
            checker = self.module.SubnauticaModDataChecker(use_qmods=qmods)
            target = "QMods" if qmods else "BepInEx/plugins"
            self.assertEqual(checker.dataLooksValid(make_tree(["BepInEx/plugins/a.dll"])), VALID)
            # a folder with a dll in it is moved where the setting says
            tree = make_tree(["MyMod/mod.dll", "MyMod/config.json"])
            self.assertEqual(checker.dataLooksValid(tree), FIXABLE)
            self.assertEqual(
                tree_paths(checker.fix(tree)),
                sorted([f"{target}/MyMod/mod.dll", f"{target}/MyMod/config.json"]),
            )
            self.assertEqual(checker.dataLooksValid(make_tree(["MyMod/readme.md"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["a.dll", "b.dll"])), INVALID)
            # a root folder inside the tree is judged with its parent
            nested = make_tree(["BepInExPack_Subnautica/BepInEx/plugins/a.dll", "readme.txt"])
            self.assertEqual(checker.dataLooksValid(nested), FIXABLE)
            inner = nested.find("BepInExPack_Subnautica")
            self.assertEqual(checker.dataLooksValid(inner), FIXABLE)
            # an unrelated tree is fixed without a move
            plain = make_tree(["BepInEx/a.dll", "notes.txt"])
            self.assertEqual(tree_paths(checker.fix(plain)), ["BepInEx/a.dll"])
        merged = self.module.SubnauticaModDataChecker(
            self.module.GlobPatterns(valid=["extra"]), use_qmods=False
        )
        self.assertEqual(merged.dataLooksValid(make_tree(["extra/x"])), VALID)

    def test_settings_switch_the_checker(self) -> None:
        with Rig(self.cls) as rig:
            self.assertEqual([s.key for s in rig.game.settings()], ["use_qmods"])
            tree = make_tree(["MyMod/mod.dll"])
            self.assertEqual(tree_paths(checker_of(rig).fix(tree)), ["BepInEx/plugins/MyMod/mod.dll"])
            rig.game._settings_change_callback(rig.game.name(), "use_qmods", False, True)
            self.assertEqual(
                tree_paths(checker_of(rig).fix(make_tree(["MyMod/mod.dll"]))), ["QMods/MyMod/mod.dll"]
            )
            before = checker_of(rig)
            rig.game._settings_change_callback("Other plugin", "use_qmods", False, False)
            rig.game._settings_change_callback(rig.game.name(), "other", False, False)
            self.assertIs(checker_of(rig), before)

    def test_saves_and_executables(self) -> None:
        with Rig(self.cls) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("slot000/test.bin", root=saves)
            extra = rig.home / "USERPROFILE" / "Appdata" / "LocalLow" / "Unknown Worlds" / "Subnautica" / "Subnautica" / "SavedGames"
            rig.touch("slot001/test.bin", root=extra)
            names = sorted(s.getName() for s in rig.game.listSaves(QDir(str(saves))))
            self.assertEqual(names, ["slot000", "slot001"])
            first, second = rig.game.executables()
            self.assertEqual(first.arguments(), ["-vrmode none"])
            self.assertTrue(second.title().endswith("VR"))
            [forced] = rig.game.executableForcedLoads()
            self.assertEqual(forced.library(), "winhttp.dll")

    def test_mappings(self) -> None:
        with Rig(self.cls) as rig:
            rig.organizer.managedGame = lambda: rig.game
            # a mod with a plugin folder, a file, a blacklisted _ROOT and a name the game has
            rig.organizer.add_mod("modA", ["BepInEx/plugins/a.dll", "winhttp.dll", "_ROOT/x", "doorstop_config.ini"])
            rig.touch("doorstop_config.ini")  # the game has it: not overwritten
            rig.organizer.add_mod("off", ["Other/x"], active=False)
            rig.touch("qmodmanager-config.json")  # the game made this one already
            mappings = rig.game.mappings()
            by_destination = {Path(m.destination).name: m for m in mappings}
            self.assertNotIn("doorstop_config.ini", [m.source for m in mappings if "modA" in m.source])
            self.assertNotIn("_ROOT", by_destination)
            self.assertIn("winhttp.dll", by_destination)
            self.assertNotIn("qmodmanager-config.json", by_destination)
            # extra overwrites: the file and the folder (made in Overwrite)
            self.assertIn("qmodmanager_log-Subnautica.txt", by_destination)
            self.assertTrue(by_destination["BepInEx_Shim_Backup"].isDirectory)
            self.assertTrue((rig.organizer.overwrite / "BepInEx_Shim_Backup").is_dir())
            # the mod's BepInEx folder also maps Overwrite's
            self.assertTrue((rig.organizer.overwrite / "BepInEx").is_dir())
            self.assertTrue(all(m.createTarget for m in mappings if "overwrite" in m.source.lower()))


class Witcher(unittest.TestCase):
    @staticmethod
    def save_bytes(area1="Prologue", area2=None, magic=b"RGMH", version=1, storm="Lightning Storm") -> bytes:
        def fixed(text: str) -> bytes:
            return text.encode("utf-16-le").ljust(2048, b"\0")

        return (
            magic
            + struct.pack("<I", version)
            + b"\0" * 8 + b"\0" * 8 + b"\0" * 16
            + fixed(storm)
            + fixed(area1)
            + fixed(area2 if area2 is not None else area1)
        )

    def test_witcher_1_saves(self) -> None:
        module = load_named("game_witcher1")
        with Rig(module.Witcher1Game) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("good ü.TheWitcherSave", self.save_bytes("Kaer Morhen"), root=saves)
            rig.touch("badmagic.TheWitcherSave", self.save_bytes(magic=b"XXXX"), root=saves)
            rig.touch("badversion.TheWitcherSave", self.save_bytes(version=2), root=saves)
            rig.touch("nostorm.TheWitcherSave", self.save_bytes(storm="Thunder"), root=saves)
            rig.touch("areas.TheWitcherSave", self.save_bytes("A", "B"), root=saves)
            rig.touch("empty.TheWitcherSave", b"", root=saves)
            rig.touch("odd.TheWitcherSave", self.save_bytes()[:-1], root=saves)
            [save] = rig.game.listSaves(QDir(str(saves)))
            self.assertEqual(save.getName(), "Kaer Morhen")
            with self.assertRaises(ValueError):
                module.Witcher1SaveGame(saves / "badmagic.TheWitcherSave")
            with self.assertRaises(ValueError):
                module.Witcher1SaveGame(saves / "badversion.TheWitcherSave")
            with self.assertRaises(ValueError):
                module.Witcher1SaveGame(saves / "nostorm.TheWitcherSave")
            with self.assertRaises(ValueError):
                module.Witcher1SaveGame(saves / "areas.TheWitcherSave")
            [executable] = rig.game.executables()
            self.assertEqual(executable.title(), "The Witcher")

    def test_witcher_2_save_files(self) -> None:
        module = load_named("game_witcher2")
        with tempfile.TemporaryDirectory() as folder:
            saves = Path(folder) / "gamesaves ü"
            saves.mkdir()
            (saves / "Quick ü.sav").write_bytes(b"save")
            save = module.Witcher2SaveGame(saves / "Quick ü.sav")
            # full paths: MO2 deletes and transfers these, and a bare name was
            # taken relative to MO2's own folder
            self.assertEqual(save.allFiles(), [str(saves / "Quick ü.sav")])
            (saves / "Quick ü_640x360.bmp").write_bytes(b"BM")
            self.assertEqual(
                save.allFiles(),
                [str(saves / "Quick ü.sav"), str(saves / "Quick ü_640x360.bmp")],
            )


class BladeAndSorcery(unittest.TestCase):
    def test_saves(self) -> None:
        module = load_named("game_bladeandsorcery")
        with Rig(module.BaSGame) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            data = {
                "mode": {"saveData": {"gameModeId": "Sandbox"}},
                "customization": {"creatureId": "PlayerDefaultFemale", "ethnicGroupId": "Nord"},
                "playTime": "12:34:56.5",
            }
            rig.touch("one.chr", json.dumps(data).encode(), root=saves)
            male = dict(data, customization={"creatureId": "PlayerDefaultMale", "ethnicGroupId": "Dane"})
            rig.touch("two ü.chr", json.dumps(male).encode(), root=saves)
            rig.touch("broken.chr", b"{ nope", root=saves)
            rig.touch("missing.chr", json.dumps({"mode": {}}).encode(), root=saves)
            rig.touch("time.chr", json.dumps(dict(data, playTime="soon")).encode(), root=saves)
            found = {s.getName(): s for s in rig.game.listSaves(QDir(str(saves)))}
            self.assertEqual(sorted(found), ["Female Nord - Sandbox", "Male Dane - Sandbox"])
            save = found["Female Nord - Sandbox"]
            self.assertEqual(save.getElapsed(), "12.0 hours, 34 minutes, 56 seconds")
            self.assertEqual(save.getGameMode(), "Sandbox")
            self.assertGreater(save.getCreationTime().toSecsSinceEpoch(), 1_000_000_000)
            self.assertGreater(save.getModifiedTime().toSecsSinceEpoch(), 1_000_000_000)
            meta = module.bas_parse_metadata(Path(save.getFilepath()), save)
            self.assertEqual(
                list(meta), ["Character", "Game Mode", "Created At", "Last Saved", "Session Duration"]
            )
            self.assertEqual(meta["Character"], "Female Nord")


class Darkest(unittest.TestCase):
    @staticmethod
    def binary_save(names: list[tuple[str, str]], header_length=64, meta1_pad=0, meta2_pad=0) -> bytes:
        n = len(names)
        meta1_offset = 64
        meta2_offset = meta1_offset + 16 * 0 + meta1_pad
        data_offset = meta2_offset + 12 * n + meta2_pad
        data = b""
        entries = b""
        for name, value in names:
            raw = name.encode()
            offset = len(data)
            field = (len(raw) + 1) << 2
            entries += struct.pack("<III", 0, offset, field)
            data += raw + b"\0" + struct.pack("<I", len(value.encode()) + 1) + value.encode() + b"\0"
        header = bytearray(64)
        header[0:4] = b"\x01\xb1\x00\x00"
        struct.pack_into("<I", header, 8, header_length)
        struct.pack_into("<I", header, 24, meta1_offset)
        struct.pack_into("<I", header, 44, n)
        struct.pack_into("<I", header, 48, meta2_offset)
        struct.pack_into("<I", header, 60, data_offset)
        return bytes(header) + b"\0" * meta1_pad + entries + b"\0" * meta2_pad + data

    def test_saves(self) -> None:
        module = load_named("game_darkestdungeon")
        with Rig(module.DarkestDungeonGame) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("profile_0/persist.game.json", json.dumps({"data": {"estatename": "Hamlet ü"}}).encode(), root=saves)
            rig.touch("profile_1/persist.game.json", self.binary_save([("other", "x"), ("estatename", "Bärendorf")]), root=saves)
            rig.touch("profile_2/persist.game.json", self.binary_save([("other", "x")]), root=saves)
            rig.touch("profile_3/persist.game.json", b"{ not json", root=saves)
            rig.touch("profile_4/persist.game.json", json.dumps({"data": {}}).encode(), root=saves)
            (saves / "profile_5").mkdir()  # no persist.game.json
            rig.touch("profile_9/persist.game.json", b"{}", root=saves)
            rig.touch("profile_6/persist.game.json", self.binary_save([("estatename", "x")], header_length=32), root=saves)
            rig.touch("profile_7/persist.game.json", self.binary_save([("estatename", "x")], meta1_pad=5), root=saves)
            rig.touch("profile_8/persist.game.json", self.binary_save([("estatename", "x")], meta2_pad=5), root=saves)
            names = {s._filepath.name: s.getName() for s in rig.game.listSaves(QDir(str(saves)))}
            self.assertEqual(names["profile_0"], "Hamlet ü")
            self.assertEqual(names["profile_1"], "Bärendorf")
            # no estatename in the binary save: the folder's name
            self.assertEqual(names["profile_2"], "profile_2")
            self.assertEqual(sorted(names), ["profile_0", "profile_1", "profile_2"])

    def test_checker(self) -> None:
        with Rig(game_class("game_darkestdungeon", "DarkestDungeonGame")) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["Heroes/x"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["x.txt", "other/y"])), INVALID)
            [a, b, c, d] = rig.game.executables()
            self.assertIn("Steam x64", a.title())
            self.assertIn("x32", d.title())

    def test_cloud_saves(self) -> None:
        module = load_named("game_darkestdungeon")
        cls = module.DarkestDungeonGame
        with Rig(cls) as rig:
            steam = rig.base / "Steam"
            documents = Path(rig.game.documentsDirectory().absolutePath())
            with mock.patch.object(module, "find_steam_path", return_value=None):
                self.assertIsNone(cls.getCloudSaveDirectory())
            with mock.patch.object(module, "find_steam_path", return_value=steam):
                # Steam never signed in: no userdata folder
                self.assertIsNone(cls.getCloudSaveDirectory())
                (steam / "userdata" / "notanumber").mkdir(parents=True)
                (steam / "userdata" / "1001").mkdir()
                self.assertIsNone(cls.getCloudSaveDirectory())
                remote = steam / "userdata" / "1002" / "262060" / "remote"
                remote.mkdir(parents=True)
                self.assertEqual(Path(cls.getCloudSaveDirectory()), remote)
                # the game is not from Steam: the documents folder
                self.assertFalse(rig.game.is_steam())
                self.assertEqual(rig.game.savesDirectory().absolutePath(), rig.game.documentsDirectory().absolutePath())
                rig.game._mappings.steamAPPId.set_value("262060")
                rig.game.setGamePath(rig.gamedir)
                self.assertEqual(Path(rig.game.savesDirectory().absolutePath()), remote)
            with mock.patch.object(module, "find_steam_path", return_value=None):
                self.assertEqual(rig.game.savesDirectory().absolutePath(), rig.game.documentsDirectory().absolutePath())


class BlackAndWhite(unittest.TestCase):
    def test_checker(self) -> None:
        module = load_named("game_blackandwhite2")
        with Rig(module.BlackAndWhite2Game) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["Data/Art/x.bin", "white.exe"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Data/unknown/x.bin"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Audio/music/x.bin", "Audio/sfx/y.bin"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["bad.bin"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Bad/x"])), INVALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["README.txt", "Thumbs.db", "pic.png"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["Audio/other/x"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["my.chl", "map.bmp", "notes.txt", "x.ter"])), FIXABLE)
            fixed = checker.fix(make_tree(["my.chl", "map.bmp", "notes.txt", "x.ter", "README.txt", "dir/y.bin"]))
            self.assertEqual(
                tree_paths(fixed),
                sorted(
                    [
                        "Scripts/BW2/my.chl",
                        "Data/map.bmp",
                        "Scripts/notes.txt",
                        "Data/landscape/BW2/x.ter",
                        "README.txt",
                        "Data/landscape/BW2/dir/y.bin",
                    ]
                ),
            )

    def make_save(self, folder: Path, name="Hero ü", land=3, elapsed=3725, date=None) -> None:
        folder.mkdir(parents=True)
        data = bytearray(0x11C)
        data[4 : 4 + len(name.encode("utf-16-le"))] = name.encode("utf-16-le")
        struct.pack_into("<I", data, 0x104, land)
        # 2020-01-01 in 100 ns since 1601
        nt = int((1577836800 + 11644473600) * 10_000_000) if date is None else date
        struct.pack_into("<q", data, 0x108, nt)
        struct.pack_into("<I", data, 0x114, elapsed)
        (folder / "SaveGame.inf").write_bytes(bytes(data))

    def test_saves(self) -> None:
        module = load_named("game_blackandwhite2")
        with Rig(module.BlackAndWhite2Game) as rig:
            profiles = Path(rig.game.savesDirectory().absolutePath())
            self.make_save(profiles / "Player 1" / "Saved Games" / "Slot1")
            self.make_save(profiles / "Player 1" / "Saved Games" / "Autosave")
            self.make_save(profiles / "Player 1" / "Saved Games" / "Pictures")
            self.make_save(profiles / "Player 1" / "Saved Games" / "Old_invalid")
            (profiles / "Player 1" / "Saved Games" / "NoInfo").mkdir()
            rig.touch("Saved Games/file.txt", root=profiles / "Player 1")
            saves = rig.game.listSaves(QDir(str(profiles)))
            self.assertEqual([s.getName() for s in saves], ["Hero ü"])
            save = saves[0]
            # a folder without SaveGame.inf is marked invalid
            self.assertTrue((profiles / "Player 1" / "Saved Games" / "NoInfo_invalid").is_dir())
            self.assertEqual(save.getLand(), "3")
            self.assertEqual(save.getElapsed(), "1:02:05")
            self.assertEqual(save.getSaveGroupIdentifier(), "Player 1")
            self.assertEqual(save.getCreationTime().toString("yyyy"), "2019" if time.localtime().tm_gmtoff < 0 else "2020")
            files = save.allFiles()
            self.assertEqual(files[-1], str(save._filepath))
            self.assertTrue(any(f.endswith("SaveGame.inf") for f in files))
            meta = module.getMetadata(Path(save.getFilepath()), save)
            self.assertEqual(meta["Name"], "Hero ü")
            self.assertEqual(meta["Elapsed time"], "1:02:05")
            self.assertEqual(meta["Profile"], "Player 1")

    def test_a_damaged_save_does_not_hide_the_others(self) -> None:
        module = load_named("game_blackandwhite2")
        with Rig(module.BlackAndWhite2Game) as rig:
            profiles = Path(rig.game.savesDirectory().absolutePath())
            self.make_save(profiles / "Player 1" / "Saved Games" / "Slot1")
            broken = profiles / "Player 1" / "Saved Games" / "Slot2"
            broken.mkdir(parents=True)
            # cut short: no date, no elapsed time
            (broken / "SaveGame.inf").write_bytes(b"\0" * 0x30)
            saves = rig.game.listSaves(QDir(str(profiles)))
            self.assertEqual([s.getName() for s in saves], ["Hero ü"])

    def test_executables_in_a_read_only_game_folder(self) -> None:
        module = load_named("game_blackandwhite2")
        with Rig(module.BlackAndWhite2Game) as rig:
            real_open = open

            def refusing(path, mode="r", *args, **kwargs):
                if "w" in mode:
                    raise PermissionError(13, "Access is denied", str(path))
                return real_open(path, mode, *args, **kwargs)

            with mock.patch("builtins.open", refusing):
                execs = rig.game.executables()
            # no bat: no entry pointing at a missing file, and no exception
            self.assertFalse(any(e.title().endswith("Modded Exec") for e in execs))
            self.assertFalse((rig.gamedir / "white.bat").exists())

    def test_executables_make_a_bat(self) -> None:
        module = load_named("game_blackandwhite2")
        for cls in (module.BlackAndWhite2Game, module.BOTGGame):
            with Rig(cls) as rig:
                execs = rig.game.executables()
                bat = rig.gamedir / (cls.GameBinary[:-4] + ".bat")
                self.assertIn(cls.GameBinary, bat.read_text())
                self.assertTrue(execs[-1].title().endswith("Modded Exec"))
                bat.write_text("custom")
                rig.game.executables()
                self.assertEqual(bat.read_text(), "custom")

    def test_detection_from_the_start_menu_link(self) -> None:
        module = load_named("game_blackandwhite2")
        with Rig(module.BlackAndWhite2Game) as rig:
            link = rig.touch("Start/Black & White 2.lnk")
            target = rig.touch("Installed/Black & White 2/white.exe")

            class Info:
                def __init__(self, path):
                    self.path = path

                def symLinkTarget(self):
                    return str(target)

            with mock.patch.object(type(rig.game), "_program_link", str(link)), mock.patch.object(
                module, "QFileInfo", Info
            ):
                rig.game.detectGame()
                self.assertEqual(Path(rig.game.gameDirectory().absolutePath()), target.parent)
                # a link to something that is gone: the path is left alone
                target.unlink()
                rig.game.setGamePath(rig.gamedir)
                rig.game.detectGame()
                self.assertEqual(Path(rig.game.gameDirectory().absolutePath()), rig.gamedir)
            # no link at all
            with mock.patch.object(type(rig.game), "_program_link", str(rig.base / "none.lnk")):
                rig.game.detectGame()


class Stalker(unittest.TestCase):
    @staticmethod
    def actor_save(version=130, flags=32, with_bones=False, rank=5000, reputation=0, community=3, money=1234,
                   visual=True, spawn_version_flag=True, update_msg=0, size=100) -> bytes:
        import lzokay

        def s(text: str) -> bytes:
            return text.encode() + b"\0"

        spawn = struct.pack("<H", 1) + s("actor") + s("actor2") + b"\0" + b"\xfe"
        spawn += struct.pack("<fff", 1, 2, 3) + struct.pack("<fff", 0, 0, 0)
        spawn += struct.pack("<HHHH", 0, 0, 0xFFFF, 0xFFFF)
        spawn += struct.pack("<H", flags)
        if flags & 32:
            spawn += struct.pack("<H", version)
        if version > 120:
            spawn += struct.pack("<H", 7)
        if version > 69:
            spawn += struct.pack("<H", 1)
        if version > 70:
            client = b"\x01\x02"
            spawn += (struct.pack("<H", len(client)) if version > 93 else struct.pack("<B", len(client))) + client
        if version > 79:
            spawn += struct.pack("<H", 9)
        state = struct.pack("<H", 0) + struct.pack("<f", 1.5) + struct.pack("<I", 1) + struct.pack("<I", 2)
        state += struct.pack("<I", 0) + s("") + struct.pack("<II", 0xFFFFFFFF, 0xFFFFFFFF)
        if version > 31:
            state += s("visual") + b"\0"
        state += b"\x01\x02\x03" + struct.pack("<f", 0.5)
        state += struct.pack("<I", 1) + struct.pack("<H", 4) + struct.pack("<I", 1) + struct.pack("<H", 5)
        state += struct.pack("<H", 6) + struct.pack("<Q", 0)
        # trader part
        state += struct.pack("<I", money) + s("spec") + struct.pack("<I", 1) + s("profile")
        state += struct.pack("<i", community) + struct.pack("<i", rank) + struct.pack("<i", reputation)
        state += s("Strelok") + b"\x01\x00"
        # skeleton
        state += s("anim") + (b"\x04" if with_bones else b"\x00") + struct.pack("<H", 12)
        if with_bones:
            state += struct.pack("<Q", 3) + struct.pack("<H", 0)
            state += struct.pack("<fff", -1, -1, -1) + struct.pack("<fff", 1, 1, 1)
            state += struct.pack("<H", 1) + bytes([10, 20, 30, 40, 50, 60, 70, 80]) + b"\x01"
        state += struct.pack("<H", 77)
        spawn += struct.pack("<H", size if size != 100 else len(state)) + state
        update = struct.pack("<H", update_msg) + struct.pack("<H", 3) + b"\0" * 12
        update += struct.pack("<f", 0.25) + b"\x02" + struct.pack("<H", 8)
        chunk = b"\0\0\0\0" + struct.pack("<H", len(spawn)) + spawn + struct.pack("<H", len(update)) + update
        stream = struct.pack("<II", 2, len(chunk)) + chunk
        packed = lzokay.compress(stream)
        return struct.pack("<iii", -1, 6, len(stream)) + packed

    def test_save_reading(self) -> None:
        module = load_named("game_stalkeranomaly")
        with Rig(module.StalkerAnomalyGame) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("Marked One - autosave_2.scop", self.actor_save(with_bones=True), root=saves)
            rig.touch("Marked One - autosave_2.scoc", b"c", root=saves)
            rig.touch("Marked One - autosave_2.dds", b"d", root=saves)
            rig.touch("Short.scop", b"abc", root=saves)
            rig.touch("Raw.scop", struct.pack("<iii", 5, 6, 10) + b"x" * 20, root=saves)
            rig.touch("Garbage.scop", struct.pack("<iii", -1, 6, 99) + b"garbage-garbage", root=saves)
            found = {s._filepath.name: s for s in rig.game.listSaves(QDir(str(saves)))}
            # the garbage one can't be read, the others are listed
            self.assertEqual(sorted(found), ["Marked One - autosave_2.scop", "Raw.scop", "Short.scop"])
            save = found["Marked One - autosave_2.scop"]
            self.assertIn("Strelok", save.getName())
            self.assertIn("Autosave (#2)", save.getName())
            self.assertEqual(len(save.allFiles()), 3)
            xr = save.xr_save
            self.assertEqual(xr.getFaction(), "Army")
            self.assertEqual(xr.getRank(), "Experienced")
            self.assertEqual(xr.getReputation(), "Netural")
            self.assertEqual(xr.player.money, 1234)
            self.assertAlmostEqual(xr.player.health, 50.0)
            self.assertEqual(xr.player.saved_bones.bones_mask, 3)
            self.assertEqual(len(xr.player.saved_bones.bones), 1)
            bone = xr.player.saved_bones.bones[0]
            self.assertIsNotNone(bone.position)
            self.assertTrue(bone.enabled)
            self.assertEqual(xr.player.num_items, 8)
            # saves that are not readable have no player
            for name in ("Short.scop", "Raw.scop"):
                other = found[name]
                self.assertEqual(other.getName(), "")
                self.assertEqual(other.xr_save.getFaction(), "Unknown")
                self.assertEqual(other.xr_save.getRank(), "Legend")
                self.assertEqual(other.xr_save.getReputation(), "Excellent")
                self.assertEqual(other.allFiles(), [str(other._filepath)])

    def test_visual_defaults(self) -> None:
        from basic_games.games.stalkeranomaly import XRVisual

        visual = XRVisual()
        self.assertEqual((visual.visual_name, visual.startup_animation), ("", ""))

    def test_name_parts(self) -> None:
        module = load_named("game_stalkeranomaly")
        with Rig(module.StalkerAnomalyGame) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            for name, user, fmt in (
                ("Name - quicksave.scop", "Name", "Quicksave"),
                ("Name - save_7.scop", "Name", "Save (#7)"),
                ("Plain.scop", "Plain", "Unknown"),
            ):
                rig.touch(name, b"", root=saves)
                xr = module.XRSave(saves / name)
                self.assertEqual((xr.user, xr.save_fmt), (user, fmt))
            self.assertTrue(xr.time_fmt)

    def test_versions_and_bad_messages(self) -> None:
        from basic_games.games.stalkeranomaly import XRCreatureActor, XRReader, XRSave

        def actor(**kw):
            import io

            reader = XRReader(self.raw(**kw))
            result = XRCreatureActor()
            result.read_spawn(reader)
            return result

        # older versions skip fields; the actor is valid for each
        for version in (125, 100, 90, 75, 71):
            self.assertTrue(actor(version=version))
        # no version flag: not valid
        self.assertFalse(actor(flags=0))
        # not a spawn message
        bad = XRCreatureActor()
        bad.read_spawn(XRReader(struct.pack("<H", 0) + b"\0" * 40))
        self.assertFalse(bad)
        # an update message that isn't an update
        update = XRCreatureActor()
        update.read_update(XRReader(struct.pack("<H", 1)))
        self.assertFalse(update)
        # a spawn with a state of two bytes or less
        self.assertFalse(actor(size=2))

    def raw(self, version=130, flags=32, size=100) -> bytes:
        """The spawn message of actor_save, unpacked."""
        import lzokay

        from basic_games.games.stalkeranomaly import XRStream

        data = self.actor_save(version=version, flags=flags, size=size)
        stream = lzokay.decompress(data[12:], struct.unpack("<i", data[8:12])[0])
        chunk = XRStream(bytes(stream)).open_chunk(2)
        chunk.seek(4)
        count = chunk.u16()
        return chunk.read(count)

    def test_widget_and_content(self) -> None:
        module = load_named("game_stalkeranomaly")
        from PyQt6.QtWidgets import QWidget

        with Rig(module.StalkerAnomalyGame) as rig:
            saves = Path(rig.game.savesDirectory().absolutePath())
            rig.touch("A - quick_1.scop", self.actor_save(), root=saves)
            rig.touch("B.scop", b"", root=saves)
            good, empty = sorted(rig.game.listSaves(QDir(str(saves))), key=lambda s: s._filepath.name)
            with mock.patch.object(QWidget, "show", lambda widget: None):
                feature = rig.feature(module.StalkerAnomalySaveGameInfo)
                widget = feature.getSaveGameWidget(None)
                widget.setSave(good)
                self.assertIn("Strelok", widget._labelName.text())
                self.assertEqual(widget._labelFaction.text(), "Faction: Army")
                self.assertIn("1234 RU", widget._labelMoney.text())
                self.assertIn("Rank: Experienced", widget._labelRank.text())
                self.assertIn("Netural", widget._labelRep.text())
                self.assertIn("50.00%", widget._labelHealth.text())
                before = widget._labelName.text()
                widget.setSave(empty)  # no player: labels left
                self.assertEqual(widget._labelName.text(), before)
                widget.setSave(info.BasicGameSaveGame(Path("x")))  # not a Stalker save
            # content
            content = rig.feature(mobase.ModDataContent)
            self.assertEqual(len(content.getAllContents()), 7)
            tree = make_tree(
                [
                    "gamedata/textures/ui/a.dds",
                    "gamedata/textures/b.thm",
                    "gamedata/meshes/m.ogf",
                    "gamedata/meshes/n.omf",
                    "gamedata/scripts/s.script",
                    "gamedata/scripts/x_mcm.script",
                    "gamedata/sounds/a.ogg",
                    "gamedata/configs/ui/u.xml",
                    "gamedata/configs/c.ltx",
                    "gamedata/other.bin",
                ]
            )
            got = content.getContentsFor(tree)
            Content = module.Content
            self.assertEqual(
                set(got),
                {Content.TEXTURE, Content.INTERFACE, Content.MESH, Content.SCRIPT, Content.MCM, Content.SOUND, Content.CONFIG},
            )
            self.assertEqual(content.getContentsFor(make_tree([])), [])

    def test_checker_and_game(self) -> None:
        module = load_named("game_stalkeranomaly")
        with Rig(module.StalkerAnomalyGame) as rig:
            checker = checker_of(rig)
            self.assertEqual(checker.dataLooksValid(make_tree(["gamedata/x"])), VALID)
            self.assertEqual(checker.dataLooksValid(make_tree(["mod.db0", "x.db_patch"])), FIXABLE)
            self.assertEqual(checker.dataLooksValid(make_tree(["readme.txt"])), INVALID)
            fixed = checker.fix(make_tree(["mod.db0", "other.txt"]))
            self.assertEqual(tree_paths(fixed), ["db/mods/mod.db0", "other.txt"])
            self.assertEqual(tree_paths(checker.fix(make_tree(["other.txt"]))), ["other.txt"])
            # aboutToRun makes appdata and the cache file the game needs
            self.assertTrue(rig.game.aboutToRun("x"))
            self.assertTrue((rig.gamedir / "appdata").is_dir())
            cache = rig.gamedir / "gamedata/configs/cache_dbg.ltx"
            self.assertTrue(cache.is_file())
            cache.write_text("keep", encoding="utf-8")
            rig.game.aboutToRun("x")
            self.assertEqual(cache.read_text(encoding="utf-8"), "keep")
            # no game folder: nothing made
            rig.game.setGamePath(rig.base / "gone")
            self.assertTrue(rig.game.aboutToRun("x"))
            self.assertEqual(len(rig.game.executables()), 9)
            [m] = rig.game.mappings()
            self.assertTrue(m.createTarget and m.isDirectory)
            self.assertEqual(m.source, m.destination)

    def test_io_and_math(self) -> None:
        from basic_games.games.stalkeranomaly import IFlag, IVec3, IVec4, XRNETState, XRReader, XRStream

        reader = XRReader(b"\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e\x0f\x10")
        self.assertEqual(len(reader), 16)
        self.assertEqual(reader.peek(2), b"\x01\x02")
        self.assertEqual(reader.read(2), b"\x01\x02")
        self.assertEqual(reader.read(), bytes(range(3, 17)))
        self.assertEqual(reader.read(1), b"")
        self.assertEqual(reader.peek(), b"")
        self.assertTrue(reader.eof())
        self.assertEqual(reader.seek(0), 0)
        self.assertEqual((reader.u8(), reader.s8(), reader.u16(), reader.s16()), (1, 2, 0x0403, 0x0605))
        self.assertEqual(reader.seek(-100, 1), 0)
        self.assertEqual(reader.seek(-2, 2), 14)
        self.assertEqual(reader.seek(-100, 2), 0)
        with self.assertRaises(ValueError):
            reader.seek(-1)
        with self.assertRaises(ValueError):
            reader.seek(1, 5)
        reader.seek(0)
        self.assertEqual(reader.elapsed(), 16)
        self.assertEqual(reader.u32(), 0x04030201)
        self.assertEqual(reader.s32(), 0x08070605)
        reader.seek(0)
        self.assertEqual(reader.u64(), 0x0807060504030201)
        reader.seek(0)
        self.assertEqual(reader.s64(), 0x0807060504030201)
        floats = XRReader(struct.pack("<fff", 1.0, 2.5, -3.0) + struct.pack("<f", 0.5) + b"\x01\x00")
        vec = floats.fvec3()
        self.assertEqual(str(vec), "1.0, 2.5, -3.0")
        self.assertEqual(floats.float(), 0.5)
        self.assertTrue(floats.bool())
        self.assertFalse(floats.bool())
        # strings: terminated, and cut short
        strings = XRReader(b"abc\0def")
        self.assertEqual(strings.str(), "abc")
        self.assertEqual(strings.str(), "")
        with self.assertRaises(struct.error):
            XRReader(b"").u16()
        # chunks: the next one is found from the last position, and by searching
        stream = XRStream(
            struct.pack("<II", 1, 3) + b"abc" + struct.pack("<II", 2, 2) + b"de" + struct.pack("<II", 3 | 1 << 31, 1) + b"f"
        )
        self.assertEqual(stream.open_chunk(2).read(), b"de")
        self.assertEqual(stream.open_chunk(3).read(), b"f")
        self.assertEqual(stream.open_chunk(1).read(), b"abc")
        self.assertIsNone(stream.open_chunk(9))
        self.assertIsNone(stream.open_chunk(1) if False else XRStream(struct.pack("<II", 1, 0)).open_chunk(1))
        # last_pos path where the next chunk is the wanted one
        stream = XRStream(struct.pack("<II", 1, 1) + b"a" + struct.pack("<II", 2, 1) + b"b" + struct.pack("<II", 4, 1) + b"c")
        stream.open_chunk(1)
        self.assertEqual(stream.open_chunk(2).read(), b"b")
        # math
        self.assertEqual(str(IVec4(1, 2, 3, 4)), "1, 2, 3, f4")
        flag = IFlag(0)
        flag.set(6)
        self.assertTrue(flag.has(2))
        flag.remove(2)
        self.assertFalse(flag.has(2))
        flag.assign(9)
        self.assertEqual(str(flag), "9")
        # quantised position and rotation come back, clamped
        state = XRNETState()
        data = bytes([0, 255, 128]) + bytes([0, 255, 128, 255]) + b"\x01"
        state.read(XRReader(data), IVec3(-10, -10, -10), IVec3(10, 10, 10))
        self.assertEqual((state.position.x, state.position.y), (-10.0, 10.0))
        self.assertAlmostEqual(state.position.z, 0.0392, places=2)
        self.assertEqual(state.quaternion.w, 1.0)
        self.assertTrue(state.enabled)
        self.assertEqual(state.clamp(5, 0, 3), 3)
        self.assertEqual(state.clamp(-5, 0, 3), 0)


if __name__ == "__main__":
    unittest.main()
