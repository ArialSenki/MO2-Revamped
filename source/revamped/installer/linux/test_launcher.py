"""Exercise the installed launcher with disposable Steam metadata and a Python probe."""
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import launcher


PROBE = r"""
import fcntl, hashlib, json, os, sys
from pathlib import Path
env = os.environ
with open(env["TEST_MARKER"]) as marker:
    try:
        fcntl.flock(marker, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        pass
    else:
        sys.exit(98)
url = env.get("MO2R_NXM_URL", "")
record = dict(argv=sys.argv, url_hash=hashlib.sha256(url.encode()).hexdigest(),
              env={k: env.get(k) for k in (
                  "STEAM_COMPAT_DATA_PATH", "STEAM_COMPAT_CLIENT_INSTALL_PATH", "SteamAppId",
                  "WINEPREFIX", "PROTON_LOG", "MO2R_TICKET", "MO2R_AUTO_PREFIX", "MO2R_NXM_ROOT",
                  "QT_QPA_PLATFORM", "QT_SCALE_FACTOR", "AETHERIS_SESSION", "GAMESCOPE_WAYLAND_DISPLAY")})
Path(env["TEST_RECORD"]).write_text(json.dumps(record))
print("private diagnostics", url, file=sys.stderr)
sys.exit(int(env.get("TEST_EXIT", "0")))
"""


class LauncherTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.home = Path(tmp.name)
        self.data = self.home / "Datos ñ"
        self.base = self.data / "mo2-revamped/linux"
        self.exe = self.base / "pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
        self.exe.parent.mkdir(parents=True)
        self.exe.write_bytes(b"MO2")
        for module in ("steam.py", "launcher.py"):
            shutil.copyfile(Path(__file__).with_name(module), self.base / module)
        self.marker = self.base / ".mo2-linux-rc6"
        self.marker.write_text("ready")
        (self.base / "pfx/system.reg").touch()
        (self.base / "version").write_text("11")
        self.receipt = self.base / "versions.json"
        self.state = {"active": {"ModOrganizer.exe": hashlib.sha256(b"MO2").hexdigest()}}
        self.receipt.write_text(json.dumps(self.state))
        self.index = self.data / "Steam/steamapps/libraryfolders.vdf"
        self.index.parent.mkdir(parents=True)
        self.library = self.home / "Biblioteca 1"
        self.library.mkdir()
        self.index.write_text(f'"path" "{self.library}"')
        self.apps = self.library / "steamapps"
        self.runtime = self.apps / "common/Proton - Experimental"
        (self.runtime / "files/bin").mkdir(parents=True)
        (self.runtime / "files/bin/wine").touch()
        (self.runtime / "version").touch()
        (self.runtime / "proton").write_text(PROBE)
        (self.apps / "appmanifest_1493710.acf").write_text(
            '"appid" "1493710" "StateFlags" "4" "installdir" "Proton - Experimental"')
        self.record = self.home / "probe.json"
        env = dict(HOME=str(self.home), XDG_DATA_HOME=str(self.data), LANGUAGE="es",
                   TEST_MARKER=str(self.marker), TEST_RECORD=str(self.record),
                   WINEPREFIX="/other", STEAM_COMPAT_DATA_PATH="/other", SteamAppId="77",
                   PROTON_LOG="1", MO2R_TICKET="other", MO2R_NXM_URL="other",
                   QT_QPA_PLATFORM="wayland;xcb", QT_SCALE_FACTOR="1.25",
                   AETHERIS_SESSION="yes", GAMESCOPE_WAYLAND_DISPLAY="gamescope-3")
        context = patch.dict(os.environ, env, clear=True)
        context.start()
        self.addCleanup(context.stop)

    def run_probe(self, *args):
        self.assertEqual(launcher.launch(self.base, list(args)), 0)
        return json.loads(self.record.read_text())

    def test_move_runtime_and_preserve_arguments(self):
        args = ["-i", "Perfil ñ", "ejecutable con espacios", "$literal"]
        record = self.run_probe(*args)
        self.assertEqual(record["argv"][1:], ["run", str(self.exe), *args])
        env = record["env"]
        self.assertEqual(env["STEAM_COMPAT_DATA_PATH"], str(self.base))
        self.assertEqual(env["STEAM_COMPAT_CLIENT_INSTALL_PATH"], str(self.data / "Steam"))
        for key in ("SteamAppId", "WINEPREFIX", "PROTON_LOG", "MO2R_TICKET", "QT_QPA_PLATFORM"):
            self.assertIsNone(env[key])
        self.assertEqual(record["url_hash"], hashlib.sha256(b"").hexdigest())
        for key in ("AETHERIS_SESSION", "GAMESCOPE_WAYLAND_DISPLAY", "QT_SCALE_FACTOR"):
            self.assertEqual(env[key], os.environ[key])
        moved = self.library.rename(self.home / "Biblioteca 2")
        self.index.write_text(f'"path" "{moved}"')
        os.environ["MO2R_AUTO_PREFIX"] = "0"
        record = self.run_probe()
        self.assertTrue(Path(record["argv"][0]).is_relative_to(moved))
        self.assertEqual(record["env"]["MO2R_AUTO_PREFIX"], "0")

    def test_lock_and_update_interruption(self):
        with self.marker.open("rb") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            with self.assertRaisesRegex(launcher.LaunchError, "instalador"):
                launcher.launch(self.base, [])
        self.receipt.write_text(json.dumps(dict(self.state, pending={})))
        with self.assertRaisesRegex(launcher.LaunchError, "interrumpió"):
            launcher.launch(self.base, [])
        self.assertFalse(self.record.exists())

    def test_language_priority_for_launch_and_link_errors(self):
        self.marker.unlink()
        for locale, spanish in [
                ({"LANGUAGE": "es-MX:en", "LC_ALL": "en_US.UTF-8"}, True),
                ({"LANGUAGE": "en:es", "LC_MESSAGES": "es_ES"}, False),
                ({"LC_ALL": "es_ES.utf8", "LC_MESSAGES": "en_GB"}, True),
                ({"LC_MESSAGES": "C", "LANG": "es_AR"}, False),
                ({"LANG": "ES"}, True), ({}, False)]:
            with self.subTest(locale=locale), patch.dict(os.environ, locale, clear=True):
                with self.assertRaisesRegex(launcher.LaunchError,
                                            "incompleta" if spanish else "incomplete"):
                    launcher.launch(self.base, [])
                with self.assertRaisesRegex(launcher.LaunchError,
                                            "no es válido" if spanish else "invalid"):
                    launcher.link_argument(["--nxm", "bad", "extra"])

    def test_missing_runtime_receipt_or_changed_exe(self):
        (self.runtime / "proton").unlink()
        with self.assertRaisesRegex(launcher.LaunchError, "Experimental"):
            launcher.launch(self.base, [])
        self.exe.write_bytes(b"changed")
        with self.assertRaisesRegex(launcher.LaunchError, "no coincide"):
            launcher.launch(self.base, [])
        self.receipt.unlink()
        with self.assertRaisesRegex(launcher.LaunchError, "incompleta"):
            launcher.launch(self.base, [])
        self.assertFalse(self.record.exists())

    def route(self):
        self.game = self.apps / "common/New Vegas"
        self.game.mkdir()
        self.prefix = self.apps / "compatdata/22380"
        (self.prefix / "pfx").mkdir(parents=True)
        (self.prefix / "pfx/system.reg").touch()
        (self.prefix / "version").write_text("11")
        instances = self.base / "Instances"
        (instances / "Nueva partida").mkdir(parents=True)
        (instances / "Nueva partida/ModOrganizer.ini").touch()
        self.routes = self.data / "mo2-revamped/nxm/routes.json"
        self.routes.parent.mkdir()
        self.entry = dict(appid="22380", game=str(self.game), data=str(self.prefix),
                          exe=str(self.exe), instance="Nueva partida", root=f"Z:{instances}",
                          proton="/previous/proton", steam="/previous/Steam")
        self.routes.write_text(json.dumps({"newvegas": self.entry}))

    def test_nexus_prefix_and_private_links(self):
        self.route()
        for path in ("mods/17/files/33", "collections/abc/revisions/3"):
            url = f"nxm://NewVegas/{path}?key=FAKE%2Btest&expires=123"
            os.environ["MO2R_NXM_URL"] = url
            for args in (["--nxm"], ["--nxm", url], [url]):
                record = self.run_probe(*args)
                self.assertEqual(record["argv"][3:], ["-i", "Nueva partida"])
                self.assertEqual(record["url_hash"], hashlib.sha256(url.encode()).hexdigest())
                self.assertNotIn("FAKE", self.record.read_text())
                self.assertEqual(record["env"]["STEAM_COMPAT_DATA_PATH"], str(self.prefix))
                self.assertEqual(record["env"]["SteamAppId"], "22380")
                self.assertEqual(record["env"]["MO2R_NXM_ROOT"], self.entry["root"])
                self.assertIsNone(record["env"]["MO2R_AUTO_PREFIX"])

    def test_registered_symlink_and_private_prefix(self):
        self.route()
        url = "nxm://newvegas/mods/1/files/2"
        moved = self.prefix.rename(self.home / "Prefijo de juego")
        self.prefix.symlink_to(moved)
        for data in (moved, self.base):
            route = dict(self.entry, data=str(data))
            self.routes.write_text(json.dumps({"newvegas": route}))
            env = self.run_probe(url)["env"]
            self.assertEqual(env["STEAM_COMPAT_DATA_PATH"], str(data))
            self.assertEqual(env["MO2R_AUTO_PREFIX"], "0" if data == self.base else None)

    def test_reject_stale_or_foreign_route(self):
        self.route()
        url = "nxm://newvegas/mods/1/files/2"
        for change in (dict(exe="/other/ModOrganizer.exe"), dict(instance="Ausente"),
                       dict(appid="111"), dict(game="/missing"), dict(data="/missing")):
            self.routes.write_text(json.dumps({"newvegas": dict(self.entry, **change)}))
            with self.assertRaisesRegex(launcher.LaunchError, "Ajustes"):
                launcher.launch(self.base, [url])
        self.routes.write_text(json.dumps({"newvegas": self.entry}))
        (self.prefix / "version").write_text("9")
        with self.assertRaisesRegex(launcher.LaunchError, "versiones"):
            launcher.launch(self.base, [url])
        self.assertFalse(self.record.exists())

    def test_reject_mixed_and_malformed_links(self):
        url = "nxm://newvegas/mods/1/files/2"
        for args in (["--nxm"], ["--nxm", "--help"], [url, "--logs"], ["-i", "test", url],
                     [url + "?key=%R1"], [url + "#fragment"], [url + "?key=ñ"],
                     [url + "?key=" + "x" * 8192], [url + "147483648"]):
            with self.assertRaisesRegex(launcher.LaunchError, "no es válido"):
                launcher.launch(self.base, args)
        self.assertFalse(self.record.exists())

    def test_dialog_does_not_inherit_the_link(self):
        os.environ.update(DISPLAY=":test", MO2R_NXM_URL="nxm://newvegas/mods/2/files/3?key=FAKE")
        with patch("sys.stderr") as stream, patch("shutil.which", return_value="zenity"), \
                patch("subprocess.run") as show:
            stream.isatty.return_value = False
            launcher.report(launcher.ASSOCIATE)
            show.assert_called_once()
            self.assertNotIn("MO2R_NXM_URL", show.call_args.kwargs["env"])
            self.assertNotIn("FAKE", str(show.call_args.args))

    @unittest.skipIf(os.geteuid() == 0, "The launcher requires a regular user")
    def test_isolated_desktop_entry_and_no_private_diagnostics(self):
        self.route()
        os.environ.update(TEST_EXIT="17", MO2R_NXM_URL="nxm://newvegas/mods/2/files/3?key=FAKE")
        for lang, expected in (("es", "código 17"), ("en", "code 17")):
            result = subprocess.run(["/usr/bin/python3", "-I", str(self.base / "launcher.py"), "--nxm"],
                                    capture_output=True, text=True, timeout=10,
                                    env=dict(os.environ, LANGUAGE=lang))
            self.assertEqual(result.returncode, 17)
            self.assertIn(expected, result.stderr)
            for value in ("FAKE", "private diagnostics", str(self.home)):
                self.assertNotIn(value, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
