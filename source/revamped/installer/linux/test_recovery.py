"""Linux package transactions, including receipts from RC.6 Dev Preview 1."""

import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

import install as i


def description(data):
    return {"Files": [{"Path": name.replace("/", "\\"), "Length": len(contents),
                       "Sha256": hashlib.sha256(contents).hexdigest().upper()}
                      for name, contents in data.items()]}


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name) / "MO2 con espacios y ñ"
        self.app = base / "pfx/drive_c/MO2 Revamped"
        self.receipt = base / "versions.json"
        for key, value in (("BASE", base), ("EXE", self.app / "ModOrganizer.exe"), ("spanish", True),
                           ("idle", lambda: None), ("status", lambda *args: None)):
            replacement = patch.object(i, key, value)
            replacement.start()
            self.addCleanup(replacement.stop)
        # RC.6's receipt lacked the extra copies created by Windows Setup.
        self.old = {"ModOrganizer.exe": b"rc6", "plugins/old.py": b"old",
                    "vcruntime-wine/example.dll": b"runtime 1", "MO2-Revamped.ini": b"defaults"}
        self.new = {"ModOrganizer.exe": b"linux", "plugins/new.py": b"new",
                    "vcruntime-wine/example.dll": b"runtime 2", "example.dll": b"runtime 2",
                    "dlls/example.dll": b"runtime 2", "MO2-Revamped.ini": b"defaults"}
        for name, data in {**self.old, "example.dll": b"runtime 1", "dlls/example.dll": b"runtime 1",
                           "profiles/p/modlist.txt": b"+User", "plugins/local.py": b"third party"}.items():
            path = self.app / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        i.record({"active": i.manifest(description(self.old)["Files"])})
        self.initial = self.receipt.read_bytes()

    def update(self, corrupt=None):
        with zipfile.ZipFile(i.BASE / "release.zip", "w", zipfile.ZIP_DEFLATED) as bundle:
            bundle.writestr("manifest.json", json.dumps(description(self.new)))
            bundle.writestr("update.json", json.dumps({"legacy": [description(self.old)]}))
            for name, data in self.new.items():
                bundle.writestr("payload/" + name, corrupt if corrupt and name == "ModOrganizer.exe" else data)
        with zipfile.ZipFile(i.BASE / "release.zip") as bundle:
            return i.maintenance(bundle, "update")

    def current(self):
        return json.loads(self.receipt.read_bytes())

    def test_receipt_migration_round_trip(self):
        settings = self.app / "MO2-Revamped.ini"
        settings.write_bytes(b"custom language")
        self.update()
        for path in ("example.dll", "dlls/example.dll", "vcruntime-wine/example.dll"):
            self.assertEqual((self.app / path).read_bytes(), b"runtime 2")
        self.assertEqual(len(list((i.BASE / "versions").iterdir())), 6)
        profile = self.app / "profiles/p/modlist.txt"
        profile.write_bytes(b"+User\n+After")
        i.maintenance(None, "rollback")
        self.assertEqual(i.EXE.read_bytes(), b"rc6")
        self.assertEqual((self.app / "example.dll").read_bytes(), b"runtime 1")
        self.assertEqual((self.app / "dlls/example.dll").read_bytes(), b"runtime 1")
        self.assertEqual(settings.read_bytes(), b"custom language")
        self.assertEqual(profile.read_bytes(), b"+User\n+After")
        self.assertEqual((self.app / "plugins/local.py").read_bytes(), b"third party")
        self.update()
        self.assertEqual(i.EXE.read_bytes(), b"linux")

    def test_known_legacy_without_receipt(self):
        self.receipt.unlink()
        self.update()
        self.assertEqual(self.current()["previous"], i.expanded_manifest(description(self.old)["Files"]))

    def test_unknown_legacy_without_receipt(self):
        self.receipt.unlink()
        (self.app / "plugins/old.py").write_bytes(b"local")
        with self.assertRaises(RuntimeError):
            self.update()
        self.assertFalse(self.receipt.exists())
        self.assertEqual(i.EXE.read_bytes(), b"rc6")

    def test_local_runtime_preserved(self):
        runtime = self.app / "dlls/example.dll"
        runtime.write_bytes(b"local")
        with self.assertRaisesRegex(RuntimeError, "Conflicto"):
            self.update()
        self.assertEqual(runtime.read_bytes(), b"local")
        self.assertEqual(self.receipt.read_bytes(), self.initial)

    def test_case_alias_preserved(self):
        local = self.app / "plugins/New.py"
        local.write_bytes(b"local")
        with self.assertRaisesRegex(RuntimeError, "Conflicto"):
            self.update()
        self.assertEqual(local.read_bytes(), b"local")
        self.assertFalse((self.app / "plugins/new.py").exists())

    def test_invalid_manifest(self):
        known = self.current()["active"]
        for path in ("PLUGINS/other.py", "plugins", "plugins/old.py/file", "file. ",
                     "downloads./mod.zip", "instances/i/x", "bad\x00name", "a\nb"):
            with self.subTest(path=path), self.assertRaises(RuntimeError):
                i.checked({**known, path: "0" * 64})

    def test_out_of_space_before_staging(self):
        with patch.object(i.shutil, "disk_usage", return_value=SimpleNamespace(free=0)), \
                self.assertRaisesRegex(RuntimeError, "Espacio insuficiente"):
            self.update()
        self.assertFalse((i.BASE / "versions").exists())
        self.assertEqual(self.receipt.read_bytes(), self.initial)

    def test_space_lost_during_staging(self):
        with patch.object(i.shutil, "disk_usage", side_effect=[SimpleNamespace(free=10**9),
                                                               SimpleNamespace(free=0)]), \
                self.assertRaisesRegex(RuntimeError, "Espacio insuficiente"):
            self.update()
        self.assertEqual(self.receipt.read_bytes(), self.initial)
        self.assertEqual(i.EXE.read_bytes(), b"rc6")
        self.update()
        self.assertEqual(i.EXE.read_bytes(), b"linux")

    def test_corrupt_package(self):
        with self.assertRaisesRegex(RuntimeError, "dañado"):
            self.update(corrupt=b"wrong")
        self.assertEqual(i.EXE.read_bytes(), b"rc6")
        self.assertEqual(self.receipt.read_bytes(), self.initial)

    def test_inconsistent_length_before_staging(self):
        with self.assertRaisesRegex(RuntimeError, "Tamaño incorrecto"):
            self.update(corrupt=b"too long")
        self.assertFalse((i.BASE / "versions").exists())

    def test_english_update_and_rollback(self):
        i.set_spanish(False)
        self.assertIn("Current build", self.update())
        self.assertIn("already installed", self.update())
        self.assertIn("Previous build", i.maintenance(None, "rollback"))

    def test_recover_after_interruption(self):
        replace = i.os.replace

        def interrupt(temp, path):
            replace(temp, path)
            if path == self.app / "plugins/new.py":
                raise KeyboardInterrupt

        with patch.object(i.os, "replace", interrupt), self.assertRaises(KeyboardInterrupt):
            self.update()
        self.assertIn("pending", self.current())
        self.assertEqual((self.app / "example.dll").read_bytes(), b"runtime 2")
        i.recover(self.current())
        self.assertNotIn("pending", self.current())
        self.assertEqual((self.app / "example.dll").read_bytes(), b"runtime 1")
        self.assertFalse((self.app / "plugins/new.py").exists())
        self.update()

    def test_batch_durability_and_directory_coalescing(self):
        events = []
        sync = i.os.fsync
        replace = i.os.replace

        def synced(fd):
            sync(fd)
            events.append("sync")

        def replaced(temp, path):
            replace(temp, path)
            events.append("replace")

        with patch.object(i.os, "fsync", synced), patch.object(i.os, "replace", replaced):
            with i.batch_sync():
                i.atomic_file(self.app / "a", b"first")
                i.atomic_file(self.app / "b", b"second")
                self.assertFalse((self.app / "a").exists())
        self.assertEqual(events, ["sync", "sync", "replace", "replace", "sync"])

    def test_batch_preserves_edits_made_before_commit(self):
        names = set(self.app.iterdir())
        with self.assertRaisesRegex(RuntimeError, "cambio local"), i.batch_sync():
            i.atomic_file(i.EXE, b"promised")
            i.EXE.write_bytes(b"edited")
        self.assertEqual(i.EXE.read_bytes(), b"edited")
        self.assertEqual(set(self.app.iterdir()), names)

    def test_failed_batch_never_publishes_unsynced_data(self):
        names = set(self.app.iterdir())
        with patch.object(i.os, "fsync", side_effect=[None, OSError("no space")]), \
                self.assertRaises(OSError), i.batch_sync():
            i.atomic_file(i.EXE, b"changed")
            i.atomic_file(self.app / "another.dll", b"new")
        self.assertEqual(i.EXE.read_bytes(), b"rc6")
        self.assertEqual(set(self.app.iterdir()), names)

    def test_recovery_preflights_all_changes(self):
        self.update()
        active = self.current()
        i.record({"active": active["previous"], "pending": active["active"]})
        i.blob(active["previous"]["ModOrganizer.exe"]).write_bytes(b"damaged")
        with self.assertRaisesRegex(RuntimeError, "copia válida"):
            i.recover(self.current())
        self.assertEqual((self.app / "example.dll").read_bytes(), b"runtime 2")
        self.assertIn("pending", self.current())

    def test_receipt_already_replaced_on_sync_failure(self):
        commit = i.record

        def fail_after_replace(state):
            commit(state)
            if "pending" not in state:
                raise OSError("fsync")

        with patch.object(i, "record", fail_after_replace), self.assertRaises(OSError):
            self.update()
        self.assertEqual(i.EXE.read_bytes(), b"linux")
        self.assertEqual(self.current()["active"], i.manifest(description(self.new)["Files"]))


if __name__ == "__main__":
    unittest.main()
