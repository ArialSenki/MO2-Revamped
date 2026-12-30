"""Integration tests with real installer files and a disposable Proton prefix."""
import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

import install as i


class FreshInstall(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.data = Path(temp.name) / "Juegos ñ 100%"
        self.base, self.desktop = i.locations(self.data)
        self.exe = self.base / "pfx/drive_c/MO2 Revamped/ModOrganizer.exe"
        self.package = Path(temp.name) / "installer"
        self.tracked = {"ModOrganizer.exe": b"linux", "dlls/runtime.dll": b"library",
                        "linux-version.txt": i.VERSION.encode("ascii")}
        self.pack()
        for key, value in (("DATA", self.data), ("BASE", self.base), ("EXE", self.exe),
                           ("DESKTOP", self.desktop), ("spanish", True), ("status", lambda *a: None),
                           ("run", self.proton), ("acquire", lambda _: Path("proton")),
                           ("idle", lambda: None)):
            obj = patch.object(i, key, value)
            obj.start()
            self.addCleanup(obj.stop)
        for obj in (patch.object(i.sys, "argv", [str(self.package)]),
                    patch.object(i.shutil, "disk_usage", return_value=SimpleNamespace(free=9 << 30))):
            obj.start()
            self.addCleanup(obj.stop)

    def pack(self, corrupt=False):
        with zipfile.ZipFile(self.package, "w") as archive:
            entries = []
            for name, data in self.tracked.items():
                entries.append(dict(Path=name, Length=len(data), Sha256=hashlib.sha256(data).hexdigest()))
                archive.writestr("payload/" + name, b"x" * len(data) if corrupt else data)
            for name in ("steam.py", "icon.png", "launcher.py"):
                archive.writestr(name, b"example")
            archive.writestr("manifest.json", json.dumps(dict(Files=entries)))
            archive.writestr("update.json", '{"legacy":[]}')

    def proton(self, runtime, env, args, verb):
        self.assertEqual(verb, "getcompatpath")
        self.assertEqual(args, [str(self.base)])
        (self.base / "pfx/drive_c").mkdir(parents=True, exist_ok=True)
        (self.base / "pfx/system.reg").touch()
        (self.base / "version").write_text("11")

    def test_first_run_and_language(self):
        i.install(self.data, {})
        self.assertEqual((self.base / i.MARKER).read_text(), "ready")
        self.assertIn("100%%", self.desktop.read_text())
        self.assertIn("launcher.py", self.desktop.read_text())
        self.assertEqual((self.exe.parent / "setup-language.txt").read_bytes(), b"es")
        self.assertEqual(self.exe.read_bytes(), b"linux")
        i.verify_installation()
        i.set_spanish(False)
        i.install(None, {}, "update")
        self.assertEqual((self.exe.parent / "setup-language.txt").read_bytes(), b"es")
        self.exe.write_bytes(b"edited")
        with self.assertRaises(RuntimeError):
            i.verify_installation()

    def test_missing_common_files_and_rollback(self):
        i.install(self.data, {})
        lib = self.exe.parent / "dlls/runtime.dll"
        lib.unlink()
        self.tracked["ModOrganizer.exe"] = b"updated"
        self.pack()
        self.assertIn("restaurados", i.install(None, {}, "update"))
        self.assertEqual(lib.read_bytes(), b"library")
        self.exe.unlink()
        lib.unlink()
        self.assertIn("restaurados", i.install(None, {}, "update"))
        i.verify_installation()
        self.assertEqual(self.exe.read_bytes(), b"updated")
        self.assertTrue(self.exe.stat().st_mode & 0o100)
        i.install(None, {}, "rollback")
        self.assertEqual(self.exe.read_bytes(), b"linux")
        i.verify_installation()

    def test_changed_common_binary_preserved(self):
        i.install(self.data, {})
        lib = self.exe.parent / "dlls/runtime.dll"
        lib.write_bytes(b"edited")
        with self.assertRaisesRegex(RuntimeError, "runtime.dll"):
            i.install(None, {}, "update")
        self.assertEqual(lib.read_bytes(), b"edited")

    def test_restored_bytes_must_match_manifest(self):
        i.install(self.data, {})
        self.exe.unlink()
        self.pack(corrupt=True)
        with self.assertRaisesRegex(RuntimeError, "dañado"):
            i.install(None, {}, "update")
        self.assertFalse(self.exe.exists())

    def test_verification_requires_a_completed_prefix(self):
        i.install(self.data, {})
        (self.base / i.MARKER).write_text("pending")
        with self.assertRaises(RuntimeError):
            i.verify_installation()

    def test_language_selection_reaches_helpers(self):
        from steam import _tr
        with patch.dict(i.os.environ, {"LANGUAGE": "en"}):
            i.select_language(True)
            self.assertEqual(_tr("sí", "yes"), "sí")
            i.select_language(False)
            self.assertEqual(_tr("sí", "yes"), "yes")

    def test_failed_install_retry(self):
        self.pack(corrupt=True)
        with self.assertRaises(RuntimeError):
            i.install(self.data, {})
        self.assertEqual((self.base / i.MARKER).read_text(), "pending")
        self.assertFalse(self.desktop.exists())
        self.pack()
        i.install(self.data, {})
        self.assertEqual(self.exe.read_bytes(), b"linux")

    def test_pending_does_not_replace_local_files(self):
        self.exe.parent.mkdir(parents=True)
        (self.base / i.MARKER).write_text("pending")
        self.exe.write_bytes(b"user")
        with self.assertRaises(RuntimeError):
            i.install(self.data, {})
        self.assertEqual(self.exe.read_bytes(), b"user")
        self.assertFalse(self.desktop.exists())

    def test_prune_only_complete_staging_files(self):
        stage = self.base / ".staging"
        stage.mkdir(parents=True)
        stem = hashlib.sha256(b"temporary").hexdigest()
        valid = stage / (stem + "-12345678.part")
        valid.write_bytes(b"temporary")
        edited = stage / (stem + "-87654321.part")
        edited.write_bytes(b"local")
        link = stage / (stem + "-abababab.part")
        link.symlink_to(edited)
        i.discard_staged()
        self.assertFalse(valid.exists())
        self.assertEqual(edited.read_bytes(), b"local")
        self.assertTrue(link.is_symlink())

    def test_managed_rc6_only(self):
        manual = self.base.with_name("rc6")
        manual.mkdir(parents=True)
        (manual / i.MARKER).write_text("ready")
        self.assertEqual(i.locations(self.data)[0], self.base)
        old = self.base.with_name("linux-rc6")
        old.mkdir()
        (old / i.MARKER).write_text("ready")
        self.assertEqual(i.locations(self.data)[0], old)
        self.assertEqual(i.locations(self.data)[1].name, "mo2-revamped-linux-rc6.desktop")
        self.base.mkdir()
        self.assertEqual(i.locations(self.data)[0], self.base)


if __name__ == "__main__":
    unittest.main()
