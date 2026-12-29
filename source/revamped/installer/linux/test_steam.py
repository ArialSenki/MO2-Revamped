import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import steam


class SteamDiscovery(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name).resolve()
        data = self.home / "Datos del usuario"
        env = patch.dict(os.environ, HOME=str(self.home), XDG_DATA_HOME=str(data))
        env.start()
        self.addCleanup(env.stop)
        self.root = data / "Steam"
        self.index = self.root / "steamapps/libraryfolders.vdf"
        self.index.parent.mkdir(parents=True)
        self.extra = self.home / "Juegos en español"
        self.index.write_text(f'"libraryfolders" {{ "0" {{ "path" "{self.root}" }} '
                              f'"1" {{ "path" "{self.extra}" }} }}', encoding="utf-8-sig")

    def app(self, root, appid):
        apps = root / "steamapps"
        proton = appid == steam.PROTON
        name = "Proton - Experimental" if proton else steam.GAMES[appid][0]
        folder = apps / "common" / name
        folder.mkdir(parents=True)
        files = ("proton", "version", "files/bin/wine") if proton else (steam.GAMES[appid][1],)
        for file in files:
            (folder / file).parent.mkdir(exist_ok=True, parents=True)
            (folder / file).touch()
        manifest = apps / f"appmanifest_{appid}.acf"
        manifest.write_text(f'"AppState" {{ // Steam\n "AppID" "{appid}" "StateFlags" "4" '
                            f'"InstallDir" "{name}" "InstalledDepots" {{ "appid" "000" }} }}')
        return folder

    def test_move_runtime_to_new_library(self):
        game = self.app(self.root, "22380")
        runtime = self.app(self.extra, steam.PROTON)
        self.assertEqual(steam.steam_root(), self.root)
        self.assertEqual(steam.scan(self.root), {"22380": game, steam.PROTON: runtime})
        moved = self.extra.rename(self.home / "Otro disco")
        self.assertEqual(steam.scan(self.root), {"22380": game})
        self.index.write_text(f'"LibraryFolders" {{ "1" "{moved}" }}')
        self.assertEqual(steam.scan(self.root, (steam.PROTON,)),
                         {steam.PROTON: moved / runtime.relative_to(self.extra)})

    def test_config_backup_when_main_index_truncated(self):
        game = self.app(self.extra, "489830")
        (self.root / "config").mkdir()
        self.index.rename(self.root / "config/libraryfolders.vdf")
        self.index.write_text('"libraryfolders" { "0" { "path" "')
        self.assertEqual(steam.scan(steam.steam_root()), {"489830": game})

    def test_invalid_index_and_missing_steam_do_not_expose_paths(self):
        for text in ('"bad" {', '"x" "y"\0', "x" * (steam._LIMIT + 1)):
            self.index.write_text(text)
            with self.assertRaises(RuntimeError) as error:
                steam.scan(self.root)
            self.assertNotIn(str(self.home), str(error.exception))
        self.index.unlink()
        with self.assertRaises(RuntimeError):
            steam.steam_root()

    def test_detection_errors_follow_the_current_language(self):
        self.app(self.root, steam.PROTON)
        self.app(self.extra, steam.PROTON)
        for locale, spanish in [
                ({"LANGUAGE": "ES_ar:en", "LC_ALL": "C"}, True),
                ({"LANGUAGE": "en", "LC_MESSAGES": "es"}, False),
                ({"LC_ALL": "es-MX.UTF-8", "LANG": "en_US"}, True),
                ({"LC_MESSAGES": "fr_FR", "LANG": "es"}, False),
                ({"LANG": "es"}, True), ({}, False)]:
            with self.subTest(locale=locale), patch.dict(os.environ, locale, clear=True):
                with self.assertRaisesRegex(RuntimeError, "dos" if spanish else "two"):
                    steam.scan(self.root)
                with self.assertRaisesRegex(RuntimeError, "Reinicia" if spanish else "Restart"):
                    steam.scan(self.home / "missing")

    @unittest.skipUnless(os.geteuid() and platform.machine() == "x86_64",
                         "The installer requires a regular user on x86-64 Linux")
    def test_check_lang_overrides_environment_before_discovery(self):
        self.index.unlink()
        for lang, previous, expected in (("es", "en", "No se encontró una biblioteca"),
                                         ("en", "es", "No Steam library found")):
            result = subprocess.run(
                [sys.executable, "-B", str(Path(__file__).with_name("install.py")),
                 "--check", "--lang", lang], text=True, capture_output=True, timeout=10,
                env=dict(HOME=str(self.home), XDG_DATA_HOME=str(self.root.parent), LANGUAGE=previous))
            self.assertEqual(result.returncode, 1)
            self.assertIn(expected, result.stdout)
            self.assertNotIn(str(self.home), result.stdout + result.stderr)

    def test_native_root_alias_and_flatpak(self):
        (self.home / ".steam").mkdir()
        alias = self.home / ".steam/root"
        alias.symlink_to(self.root)
        with patch.dict(os.environ, XDG_DATA_HOME="relative"):
            self.assertEqual(steam.steam_root(), self.root)
        flatpak = self.home / ".var/app/com.valvesoftware.Steam/data/Steam"
        flatpak.parent.mkdir(parents=True)
        self.root.rename(flatpak)
        alias.unlink()
        alias.symlink_to(flatpak)
        with patch.dict(os.environ, XDG_DATA_HOME=str(flatpak.parent)), self.assertRaises(RuntimeError):
            steam.steam_root()

    def test_aliases_offline_drives_and_nested_fields(self):
        game = self.app(self.extra, "22380")
        unrelated = self.home / "no relacionado"
        self.app(unrelated, "489830")
        alias = self.home / "alias"
        alias.mkdir()
        (alias / "steamapps").symlink_to(self.extra / "steamapps")
        loop = self.home / "loop"
        loop.symlink_to(loop)
        self.index.write_text(
            f'"LibraryFolders" {{ "1" "{self.extra}" "2" "{alias}" "3" "{loop}" '
            f'"4" "{self.home}/offline" "5" {{ "apps" {{ "489830" "{unrelated}" }} }} }}')
        self.assertEqual(steam.scan(self.root), {"22380": game})

    def test_duplicate_game_does_not_block_runtime_only_scan(self):
        self.app(self.root, "22380")
        self.app(self.extra, "22380")
        runtime = self.app(self.extra, steam.PROTON)
        with self.assertRaisesRegex(RuntimeError, "Fallout New Vegas"):
            steam.scan(self.root)
        self.assertEqual(steam.scan(self.root, (steam.PROTON,)), {steam.PROTON: runtime})

    def test_duplicate_proton_is_ambiguous(self):
        for library in (self.root, self.extra):
            self.app(library, steam.PROTON)
        with self.assertRaisesRegex(RuntimeError, "Proton Experimental"):
            steam.scan(self.root, (steam.PROTON,))

    def test_corrupt_manifest_or_incomplete_download(self):
        game = self.app(self.extra, "22380")
        acf = game.parents[1] / "appmanifest_22380.acf"
        original = acf.read_text()
        for text in (original[:-1], original.replace('"4"', '"1026"'),
                     original.replace("22380", "489830"), original.replace("AppID", "bad"),
                     original.replace(game.name, "../common/" + game.name),
                     original.replace('"AppID"', '"appid" "22380" "AppID"')):
            acf.write_text(text)
            self.assertEqual(steam.scan(self.root), {})
        runtime = self.app(self.root, steam.PROTON)
        (runtime / "files/bin/wine").unlink()
        self.assertEqual(steam.scan(self.root), {})

    def test_symlinked_game_keeps_library_prefix(self):
        game = self.app(self.extra, "489830")
        game.symlink_to(game.rename(self.home / "Skyrim"))
        self.assertEqual(steam.scan(self.root), {"489830": game})

    def test_clean_desktop_and_game_environments(self):
        game = self.app(self.extra, "489830")
        foreign = dict(SteamAppId="old", SteamGameId="old", SteamOverlayGameId="old",
                       STEAM_COMPAT_INSTALL_PATH="/old", WINEPREFIX="/old", MO2R_TICKET="old",
                       PROTON_LOG="1", QT_QPA_PLATFORM="wayland;xcb", QT_QPA_PLATFORMTHEME="qtengine",
                       QT_PLUGIN_PATH="/usr/lib/qt6/plugins", QML_IMPORT_PATH="/usr/lib/qt6/qml")
        keep = dict(AETHERIS_SESSION="1", GAMESCOPE_WAYLAND_DISPLAY="gamescope-0",
                    QT_SCALE_FACTOR="1.25", DISPLAY=":4")
        with patch.dict(os.environ, {**foreign, **keep}):
            env = steam.environment(self.root, self.home / "MO2")
            self.assertFalse(foreign.keys() & env.keys())
            self.assertTrue(keep.items() <= env.items())
            self.assertEqual(env["WINEDLLOVERRIDES"], "winemenubuilder.exe=d")
            self.assertEqual(os.environ["WINEPREFIX"], "/old")
            self.assertIn(str(self.extra), env["STEAM_COMPAT_LIBRARY_PATHS"].split(os.pathsep))
        with patch.dict(os.environ, QT_QPA_PLATFORM="windows:fontengine=freetype"):
            data = game.parents[1] / "compatdata/489830"
            env = steam.environment(self.root, data, "489830", str(game))
            self.assertEqual(env["QT_QPA_PLATFORM"], "windows:fontengine=freetype")
            for key in ("SteamAppId", "SteamGameId", "STEAM_COMPAT_APP_ID"):
                self.assertEqual(env[key], "489830")
            self.assertEqual(env["STEAM_COMPAT_DATA_PATH"], str(data))
            self.assertEqual(env["STEAM_COMPAT_INSTALL_PATH"], str(game))


if __name__ == "__main__":
    unittest.main()
