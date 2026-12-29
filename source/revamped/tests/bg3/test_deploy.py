"""The real deployment's declaration (baldursgate3/deploy.py) and what the
plugin does around a deployed start: the targets the core gets, the
modsettings.lsx taken back from the game's folder, the copies collected aside
pruned."""

from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from unittest import mock

from basic_games.games.baldursgate3 import deploy as deploy_module
from test_plugin import NAME, PluginBase

UA = "aaaaaaaa-0000-0000-0000-000000000001"
UB = "bbbbbbbb-0000-0000-0000-000000000002"


class DeployTest(PluginBase):
    def declared(self) -> dict:
        answer = self.game.deploymentTargets(str(self.organizer.profile))
        self.assertIsNotNone(answer)
        return answer

    def in_place(self) -> None:
        """What the core leaves while a deployment is in place."""
        journal = deploy_module.state_dir(self.game) / "journal.jsonl"
        journal.parent.mkdir(parents=True, exist_ok=True)
        journal.write_text("{}")

    @staticmethod
    def by_id(answer: dict) -> dict[str, dict]:
        return {t["id"]: t for t in answer["targets"]}

    def test_nothing_without_the_game_or_with_root_builder(self):
        self.assertIsNone(self.game.deploymentTargets(str(self.organizer.profile)))
        self.assertFalse(self.game.deployed_run)
        self.install()
        self.organizer.enabled_plugins.add("RootBuilder")
        self.assertIsNone(self.game.deploymentTargets(str(self.organizer.profile)))

    def test_support_asked_without_a_profile(self):
        # Settings only asks whether the game has it: no mods read, no file
        # copied to the profile, no start taken for a deployed one; the same
        # answer with Root Builder on, or the switch would be gone
        self.install()
        own = self.docs / "Mods"
        own.mkdir(parents=True, exist_ok=True)
        (own / "Modio.pak").write_bytes(b"pak")
        self.organizer.enabled_plugins.add("RootBuilder")
        self.assertEqual(
            self.game.deploymentTargets(""), {"executables": deploy_module.EXECUTABLES}
        )
        self.assertFalse(self.game.deployed_run)
        self.assertFalse((self.organizer.profile / deploy_module.USER_PAKS).exists())

    def test_targets(self):
        game_dir = self.install()
        self.pak_mod("A", UA)
        b = self.pak_mod("B", UB)
        # a pak of A's name in B wins; Overwrite's Mods/*.pak last
        (b / "sub").mkdir()
        (b / "sub" / "A.pak").write_bytes((self.organizer.mods / "A" / "A.pak").read_bytes())
        self.organizer.add_mod(
            "Loose",
            [
                "Public/Loose/Stats/x.txt",
                "Data/Generated/y.dds",
                "Mods/Loose/meta.lsx",
                "bin/NativeMods/cam.dll",
                # Native Mod Loader: in the game's folder it loads cam.dll
                "bin/bink2w64.dll",
                "Root/bin/DWrite.dll",
                "Script Extender/cfg.json",
                "SE_CONFIG/MCM/settings.json",
            ],
        )
        (self.organizer.overwrite / "Mods").mkdir()
        (self.organizer.overwrite / "Mods" / "Mine.pak").write_bytes(b"pak")
        (self.organizer.overwrite / "Data" / "Public").mkdir(parents=True)
        (self.organizer.overwrite / "Data" / "Public" / "o.txt").write_text("o")
        self.assertTrue(self.run_game())
        self.assertFalse(self.game.deployed_run)

        answer = self.declared()
        self.assertTrue(self.game.deployed_run)
        self.assertEqual(
            answer["executables"], ["bin/bg3.exe", "bin/bg3_dx11.exe", "Launcher/LariLauncher.exe"]
        )
        self.assertEqual(Path(answer["lock"]), self.docs / "mo2r-deploy.lock")
        t = self.by_id(answer)
        self.assertEqual(list(t), ["mods", "se", "profile", "bin", "data"])

        mods = t["mods"]
        self.assertEqual(Path(mods["path"]), self.docs / "Mods")
        self.assertEqual(mods["technique"], "junction")
        paks = {f["path"].casefold(): Path(f["source"]) for f in mods["files"]}
        self.assertEqual(set(paks), {"a.pak", "b.pak", "mine.pak"})
        self.assertEqual(paks["a.pak"], b / "sub" / "A.pak")
        self.assertEqual(mods["capture"], "Mods")

        se = t["se"]
        self.assertEqual(se["technique"], "copy")
        self.assertEqual(se["from"], ["Script Extender", "SE_CONFIG"])
        self.assertIn({"pattern": "*.log", "action": "leave"}, se["rules"])
        # a mod that writes its log as Script Extender/<mod>/log.txt
        self.assertIn({"pattern": "*/log.txt", "action": "leave"}, se["rules"])

        profile = t["profile"]
        self.assertEqual(Path(profile["path"]), self.docs / "PlayerProfiles" / "Public")
        self.assertEqual(profile["technique"], "copy")
        self.assertEqual(
            profile["files"],
            [{"path": "modsettings.lsx", "source": str(self.game.modsettings_path)}],
        )
        self.assertEqual(profile["rules"], [{"pattern": "*", "action": "leave"}])
        self.assertEqual(profile["capture"], "-")

        binary = t["bin"]
        self.assertEqual(Path(binary["path"]), game_dir / "bin")
        self.assertEqual(binary["technique"], "copy")
        self.assertEqual(binary["from"], ["bin", "Root/bin"])
        self.assertIn({"pattern": "db/*", "action": "leave"}, binary["rules"])

        data = t["data"]
        self.assertEqual(Path(data["path"]), game_dir / "Data")
        self.assertEqual(data["technique"], "link")
        self.assertEqual(
            sorted(f["path"] for f in data["files"]),
            ["Generated/y.dds", "Mods/Loose/meta.lsx", "Public/Loose/Stats/x.txt", "Public/o.txt"],
        )

    def test_native_mods_without_loader_start_on_the_vfs(self):
        self.install()
        self.organizer.setPluginSetting(NAME, "force_load_dlls", True)
        self.organizer.add_mod("Native", ["bin/NativeMods/cam.dll"])
        # MO2 loads cam.dll itself under the VFS; nothing would in the game's folder
        self.assertIsNone(self.game.deploymentTargets(str(self.organizer.profile)))
        self.organizer.add_mod("NML", ["bin/bink2w64.dll"])
        self.assertIsNotNone(self.game.deploymentTargets(str(self.organizer.profile)))

    def test_users_own_paks_go_in_under_the_mods(self):
        self.install()
        self.pak_mod("A", UA)
        own = self.docs / "Mods"
        own.mkdir(parents=True, exist_ok=True)
        (own / "Modio.pak").write_bytes(b"pak")
        (own / "A.pak").write_bytes(b"older A")
        (own / "notes.txt").write_text("x")
        paks = {f["path"]: Path(f["source"]) for f in self.by_id(self.declared())["mods"]["files"]}
        # placed from a copy in the profile: MO2 only takes files from the
        # mods, Overwrite and the profile
        staged = Path(self.organizer.profile) / "deploy-user-paks"
        self.assertEqual(paks["Modio.pak"], staged / "Modio.pak")
        self.assertEqual((staged / "Modio.pak").read_bytes(), b"pak")
        # a mod's pak of the same name wins
        self.assertEqual(paks["A.pak"], self.organizer.mods / "A" / "A.pak")
        self.assertNotIn("notes.txt", paks)
        # while a deployment is in place, the folder set aside is the user's
        aside = self.docs / "Mods.mo2r-original"
        own.rename(aside)
        self.game._deploy_cache = None
        (aside / "Modio.pak").write_bytes(b"pak, newer")
        (aside / "A.pak").unlink()
        paks = {f["path"]: Path(f["source"]) for f in self.by_id(self.declared())["mods"]["files"]}
        self.assertEqual(paks["Modio.pak"], staged / "Modio.pak")
        self.assertEqual((staged / "Modio.pak").read_bytes(), b"pak, newer")
        self.assertFalse((staged / "A.pak").exists())

    def test_a_query_alone_doesnt_take_back_modsettings(self):
        # Edit Executables asks for the declaration while a VFS start runs
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        self.declared()
        written = self.game.modsettings_path.read_bytes()
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_bytes(b"the user's own order")
        self.game._on_finished_run(self.exe(), 0)
        self.assertEqual(self.game.modsettings_path.read_bytes(), written)

    def test_modsettings_the_core_collected_taken_back_when_mo2_didnt_wait(self):
        # the interface unlocked: after_run came before the game wrote; the
        # copy the core collected at the give back becomes the profile's
        from basic_games.games.baldursgate3 import after_game

        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        since = after_game.now()
        written = self.game.modsettings_path.read_bytes()
        collected = deploy_module.state_dir(self.game) / "collected"
        old = collected / "20260101-000000-000" / "profile" / "modsettings.lsx"
        old.parent.mkdir(parents=True)
        old.write_bytes(b"older")
        os.utime(old, (since - 100, since - 100))
        self.assertFalse(after_game.take_back_collected(self.game, since))
        new = collected / "20261206-000000-000" / "profile" / "modsettings.lsx"
        new.parent.mkdir(parents=True)
        changed = written.replace(b"</save>", b"<!-- game --></save>")
        new.write_bytes(changed)
        self.assertTrue(after_game.take_back_collected(self.game, since))
        self.assertEqual(self.game.modsettings_path.read_bytes(), changed)
        self.assertFalse(after_game.take_back_collected(self.game, since))

    def test_the_order_goes_back_to_the_profile_of_the_start(self):
        # started with one profile, another one selected while the game ran
        from basic_games.games.baldursgate3 import after_game

        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        since = after_game.now()
        first = self.organizer.profile
        written = (first / "modsettings.lsx").read_bytes()
        other = first.parent / "Other"
        other.mkdir()
        (other / "modsettings.lsx").write_bytes(b"the other one's")
        self.organizer.profile = other
        changed = written.replace(b"</save>", b"<!-- game --></save>")
        new = deploy_module.state_dir(self.game) / "collected" / "20261215-000000-000" / "profile" / "modsettings.lsx"
        new.parent.mkdir(parents=True)
        new.write_bytes(changed)
        self.assertTrue(after_game.take_back_collected(self.game, since))
        self.assertEqual((first / "modsettings.lsx").read_bytes(), changed)
        # the same with the files still in place
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_bytes(written)
        self.assertTrue(deploy_module.take_back_modsettings(self.game))
        self.assertEqual((first / "modsettings.lsx").read_bytes(), written)
        self.assertEqual((other / "modsettings.lsx").read_bytes(), b"the other one's")
        self.assertTrue(list((first / "modsettings-backups").iterdir()))
        # that profile is gone: the selected one
        self.organizer.setPersistent(self.game.name(), "run_profile", str(first / "gone"))
        self.assertEqual(self.game.run_profile, other)
        # an MO2 that keeps nothing between starts
        with mock.patch.object(self.organizer, "setPersistent", side_effect=TypeError("no")):
            self.game.keep_run_profile()
        with mock.patch.object(self.organizer, "persistent", side_effect=TypeError("no")):
            self.assertEqual(self.game.run_profile, other)

    def test_a_tools_order_goes_to_the_profile_in_place(self):
        # the game ran with one profile; a tool runs with another one
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        first = self.organizer.profile
        mine = (first / "modsettings.lsx").read_bytes()
        other = first.parent / "Other"
        other.mkdir()
        (other / "modsettings.lsx").write_bytes(b"the other one's")
        self.organizer.profile = other
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_bytes(b"the tool's")
        journal = deploy_module.state_dir(self.game) / "journal.jsonl"
        self.assertIsNone(deploy_module.deployed_profile(self.game))

        def item(src, dest=real, op="item"):
            return json.dumps({"op": op, "src": Path(src).as_posix(), "dest": Path(dest).as_posix()})

        journal.parent.mkdir(parents=True, exist_ok=True)
        lines = [
            item(first / "modsettings.lsx"),
            item(other / "modsettings.lsx"),
            item(first / "modsettings.lsx", other / "modsettings.lsx"),
            item(first / "modsettings.lsx", op='aside "item"'),
            '["item", "modsettings.lsx"]',
            '{"op":"item","src":"modsettings.lsx',
        ]
        journal.write_text("\n".join(lines), encoding="utf-8")
        self.assertEqual(deploy_module.deployed_profile(self.game), other)
        self.game.deployed_run = True
        self.game.launch().after_run("C:/tools/BG3ModManager.exe")
        self.assertEqual((other / "modsettings.lsx").read_bytes(), b"the tool's")
        self.assertEqual((first / "modsettings.lsx").read_bytes(), mine)
        # that profile is gone meanwhile: the start's
        journal.write_text(item(first / "gone" / "modsettings.lsx"), encoding="utf-8")
        self.assertIsNone(deploy_module.deployed_profile(self.game))

    def test_a_start_whose_order_failed_is_still_its_profiles(self):
        self.install()
        other = self.organizer.profile.parent / "Other"
        other.mkdir()
        self.organizer.setPersistent(self.game.name(), "run_profile", str(other))
        launch = self.game.launch()
        with mock.patch.object(launch, "_before_run", side_effect=RuntimeError("odd")):
            self.assertTrue(launch.before_run("C:/games/BG3/bin/bg3.exe"))
        self.assertEqual(self.game.run_profile, self.organizer.profile)

    def test_local_saves_by_junction_to_the_profile(self):
        self.install()
        self.pak_mod("A", UA)
        (self.organizer.profile / "settings.ini").write_text(
            "[General]\nLocalSaves=true\n", encoding="utf-8"
        )
        saves = self.by_id(self.declared())["saves"]
        self.assertEqual(
            Path(saves["path"]), self.docs / "PlayerProfiles/Public/Savegames/Story"
        )
        self.assertEqual(saves["technique"], "junction")
        self.assertEqual(Path(saves["to"]), self.organizer.profile / "saves")
        self.assertNotIn("files", saves)
        (self.organizer.profile / "settings.ini").write_text(
            "[General]\nLocalSaves=false\n", encoding="utf-8"
        )
        self.assertNotIn("saves", self.by_id(self.declared()))

    def test_no_profile_target_without_its_modsettings(self):
        self.install()
        self.game.modsettings_path.unlink(missing_ok=True)
        t = self.by_id(self.declared())
        self.assertNotIn("profile", t)
        # no loose files: Data isn't touched
        self.assertNotIn("data", t)

    def test_yaml_configs_converted_when_asked(self):
        self.install()
        mod = self.organizer.add_mod("Y", [])
        (mod / "Script Extender").mkdir(parents=True)
        (mod / "Script Extender" / "c.yaml").write_text("a: 1\n", encoding="utf-8")
        self.declared()
        self.assertFalse((mod / "Script Extender" / "c.json").exists())
        self.organizer.setPluginSetting(NAME, "convert_yamls_to_json", True)
        self.declared()
        self.assertTrue((mod / "Script Extender" / "c.json").exists())

    def test_declaration_error_is_logged_and_refused(self):
        self.install()

        def broken(*_):
            raise RuntimeError("boom")

        original = deploy_module.targets
        deploy_module.targets = broken
        try:
            self.assertIsNone(self.game.deploymentTargets(str(self.organizer.profile)))
        finally:
            deploy_module.targets = original
        self.assertFalse(self.game.deployed_run)

    def exe(self) -> str:
        return str(Path(self.game.gameDirectory().absolutePath(), "bin/bg3.exe"))

    def test_modsettings_taken_back_after_a_deployed_run(self):
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        self.declared()
        written = self.game.modsettings_path.read_bytes()
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        # the game rewrote its copy
        changed = written.replace(b"</save>", b"<!-- game --></save>")
        self.assertNotEqual(changed, written)
        real.write_bytes(changed)
        self.in_place()
        self.game._on_finished_run(self.exe(), 0)
        self.assertEqual(self.game.modsettings_path.read_bytes(), changed)
        # the same: nothing to do
        self.assertFalse(deploy_module.take_back_modsettings(self.game))

    def test_vfs_run_leaves_the_real_modsettings_alone(self):
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        written = self.game.modsettings_path.read_bytes()
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_bytes(b"the user's own order")
        self.game._on_finished_run(self.exe(), 0)
        self.assertEqual(self.game.modsettings_path.read_bytes(), written)

    def test_collected_copies_pruned(self):
        collected = deploy_module.state_dir(self.game) / "collected"
        for i in range(5):
            f = collected / f"2026120{i}-000000-000" / "profile" / "modsettings.lsx"
            f.parent.mkdir(parents=True)
            f.write_text(str(i))
        other = collected / "20261201-000000-000" / "mods" / "x.pak"
        other.parent.mkdir(parents=True)
        other.write_text("x")
        deploy_module.prune_collected(self.game)
        left = sorted(p.parent.parent.name for p in collected.glob("*/profile/modsettings.lsx"))
        self.assertEqual(
            left, ["20261202-000000-000", "20261203-000000-000", "20261204-000000-000"]
        )
        # what isn't a modsettings copy stays
        self.assertTrue(other.exists())
        self.assertTrue((collected / "20261201-000000-000").is_dir())

    def test_external_mods_read_from_the_set_aside_folder(self):
        self.install()
        real_mods = self.tmp / "elsewhere"
        real_mods.mkdir()
        aside = self.docs / "Mods.mo2r-original"
        aside.mkdir(parents=True)
        junction = self.docs / "Mods"
        made = subprocess.run(
            ["cmd", "/c", "mklink", "/J", str(junction), str(real_mods)],
            capture_output=True,
        )
        if made.returncode != 0:
            self.skipTest("no junctions here")
        try:
            from paktools import mod_pak

            mod_pak(real_mods / "Deployed.pak", "Deployed", UA)
            mod_pak(aside / "Users.pak", "Users", UB)
            uuids = self.game.launch().external_uuids()
            self.assertEqual(uuids, {UB})
        finally:
            os.rmdir(junction)

    def test_tool_on_the_deployment_takes_back_modsettings(self):
        self.install()
        self.pak_mod("A", UA)
        self.assertTrue(self.run_game())
        tool = str(self.tmp / "BG3MM" / "BG3ModManager.exe")
        # a tool started on the deployment: asked for it, no load order made
        # Test load order independently of the host's .NET Desktop Runtime.
        with mock.patch("basic_games.games.baldursgate3.dotnet.missing_dotnet_major", return_value=None):
            self.game._on_about_to_run(tool)
        self.declared()
        real = self.game.real_modsettings_path
        real.parent.mkdir(parents=True, exist_ok=True)
        real.write_bytes(b"order from the mod manager")
        self.in_place()
        self.game._on_finished_run(tool, 0)
        self.assertEqual(self.game.modsettings_path.read_bytes(), b"order from the mod manager")

    def test_root_files_outside_bin_and_data_go_to_the_game_folder(self):
        game_dir = self.install()
        self.organizer.add_mod(
            "R", ["Root/bin/DWrite.dll", "Root/Data/Public/x.txt", "Root/top.ini", "Root/Tools/t.exe"]
        )
        self.organizer.add_mod("S", ["Root/top.ini"])
        t = self.by_id(self.declared())
        self.assertEqual([i for i in t if i in ("bin", "root", "data")], ["bin", "root", "data"])
        root = t["root"]
        self.assertEqual(Path(root["path"]), game_dir)
        self.assertEqual(root["technique"], "copy")
        self.assertEqual(root["capture"], "Root")
        self.assertEqual(root["rules"], [{"pattern": "*", "action": "leave"}])
        files = {f["path"]: Path(f["source"]) for f in root["files"]}
        # bin and Data have their own targets; a later mod's file wins
        self.assertEqual(set(files), {"top.ini", "Tools/t.exe"})
        self.assertEqual(files["top.ini"], self.organizer.mods / "S" / "Root" / "top.ini")

    def test_no_root_target_without_root_files(self):
        self.install()
        self.organizer.add_mod("R", ["Root/bin/DWrite.dll"])
        self.assertNotIn("root", self.by_id(self.declared()))

    def test_answer_reused_for_the_same_mods(self):
        self.install()
        self.pak_mod("A", UA)
        first = self.declared()
        self.assertIs(self.declared(), first)
        # another mod, or the answer too old: walked again
        self.pak_mod("B", UB)
        second = self.declared()
        self.assertIsNot(second, first)
        self.assertEqual(len(self.by_id(second)["mods"]["files"]), 2)
        original = deploy_module.CACHE_SECONDS
        deploy_module.CACHE_SECONDS = 0.0
        try:
            self.assertIsNot(self.declared(), second)
        finally:
            deploy_module.CACHE_SECONDS = original


class TranslationsTest(PluginBase):
    def test_the_texts_are_under_the_plugins_own_context(self):
        # the questions about the game's paks were under another game's: in English
        import ast
        import xml.etree.ElementTree as ElementTree

        from basic_games.games.baldursgate3 import util

        here = Path(__file__).resolve().parents[2]
        games = here / "plugins" / "basic_games" / "games"
        texts = set()
        for file in (games / "game_baldursgate3.py", *(games / "baldursgate3").rglob("*.py")):
            source = file.read_text(encoding="utf-8")
            if "util import" not in source or "tr" not in source:
                continue
            for node in ast.walk(ast.parse(source)):
                if (
                    isinstance(node, ast.Call)
                    and getattr(node.func, "id", "") == "tr"
                    and isinstance(node.args[0], ast.Constant)
                ):
                    texts.add(node.args[0].value)
        self.assertIn("Mods installed by the game", texts)
        for file in (here / "translations").glob("revamped_*.ts"):
            own = {
                message.findtext("source")
                for context in ElementTree.parse(file).getroot().iter("context")
                if context.findtext("name") == util.TR_CONTEXT
                for message in context.iter("message")
            }
            self.assertEqual(sorted(texts - own), [], file.name)


class PendingImportTest(PluginBase):
    def test_paks_a_deployment_held_are_imported_as_mo2_opens(self):
        from basic_games.games.baldursgate3 import after_game

        self.install()
        mods = self.organizer.overwrite / "Mods"
        mods.mkdir(parents=True, exist_ok=True)
        (mods / "Modio.pak").write_bytes(b"pak")
        self.game.import_since = 1.0
        # kept as text: MO2's settings take no float
        self.assertIsInstance(self.organizer.persist[(self.game.name(), "import_since")], str)
        self.assertEqual(self.game.import_since, 1.0)
        imported = []
        original = after_game.import_paks
        after_game.import_paks = lambda organizer, paks, guessed, *rest: imported.extend(paks)
        try:
            # it asks: not while MO2's window is being shown
            with mock.patch("PyQt6.QtCore.QTimer.singleShot") as later:
                self.game._on_ui(None)
                self.assertEqual(imported, [])
                later.call_args.args[1]()
            self.assertEqual([p.name for p in imported], ["Modio.pak"])
            self.assertIsNone(self.game.import_since)
            imported.clear()
            self.game._import_pending()
            self.assertEqual(imported, [])
        finally:
            after_game.import_paks = original
