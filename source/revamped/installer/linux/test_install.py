import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import install as i


class LinuxSetup(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.apps = self.root / "Biblioteca ñ/steamapps"
        self.apps.mkdir(parents=True)
        (self.root / "steamapps").mkdir()
        (self.root / "steamapps/libraryfolders.vdf").write_text(f'"path" "{self.apps.parent}"')
        self.game = self.apps / "common/New Vegas"
        self.game.mkdir(parents=True)
        (self.game / "FalloutNV.exe").touch()
        self.manifest("22380", "New Vegas")
        self.base = self.root / "mo2"
        self.base.mkdir()
        (self.base / "version").write_text("11")
        self.data = self.apps / "compatdata/22380"
        for name, value in (("BASE", self.base), ("progress", None)):
            p = patch.object(i, name, value)
            p.start()
            self.addCleanup(p.stop)

    def manifest(self, app, name, state="4"):
        (self.apps / f"appmanifest_{app}.acf").write_text(
            f'"appid" "{app}"\n"installdir" "{name}"\n"StateFlags" "{state}"\n')

    def test_library(self):
        self.assertEqual(i.scan(self.root), {"22380": self.game})

    def test_skip_incomplete_download(self):
        self.manifest("22380", "New Vegas", "1026")
        self.assertEqual(i.scan(self.root), {})

    def test_bad_path(self):
        self.manifest("22380", "../New Vegas")
        self.assertEqual(i.scan(self.root), {})

    def test_steam_request(self):
        def downloaded(_):
            self.manifest(i.PROTON, "Experimental")
            folder = self.apps / "common/Experimental"
            (folder / "files/bin").mkdir(parents=True)
            for name in ("version", "files/bin/wine", "proton"):
                (folder / name).touch()
        with patch.object(i.shutil, "which", return_value="/usr/bin/steam"), \
                patch.object(i.sp, "Popen") as start, patch.object(i.time, "sleep", downloaded):
            self.assertEqual(i.acquire(self.root), self.apps / "common/Experimental/proton")
            self.assertEqual(start.call_args.args[0], ["/usr/bin/steam", "steam://install/1493710"])

    def test_no_client(self):
        with patch.object(i.shutil, "which", return_value=None), self.assertRaises(RuntimeError):
            i.acquire(self.root)

    def test_incomplete(self):
        self.data.mkdir(parents=True)
        with patch.object(i, "run") as run:
            self.assertIn("incompleto", i.game_prefix(self.root, None, "22380", self.game))
            run.assert_not_called()

    def test_mismatch_and_match(self):
        (self.data / "pfx/drive_c").mkdir(parents=True)
        (self.data / "pfx/system.reg").touch()
        with patch.object(i, "run") as run:
            for version, msg in (("10", "otra versión"), ("11", "compatible")):
                (self.data / "version").write_text(version)
                self.assertIn(msg, i.game_prefix(self.root, None, "22380", self.game))
            run.assert_not_called()

    def test_neutral(self):
        with patch.dict(os.environ, SteamAppId="0", SteamGameId="0", WINEPREFIX="/test"):
            env = i.environment(self.root, self.base)
            for key in ("SteamAppId", "SteamGameId", "WINEPREFIX"):
                self.assertNotIn(key, env)

    def test_foreign_installation(self):
        with patch.object(i, "DESKTOP", self.root / "other.desktop"), self.assertRaises(RuntimeError):
            i.install(self.root, {})

    def test_newline_rejected(self):
        with self.assertRaises(RuntimeError):
            i.quote("example\nX=foo")



class RevisionTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        self.app = base / "MO2"
        self.app.mkdir()
        self.exe = self.app / "ModOrganizer.exe"
        for name, value in [("BASE", base), ("EXE", self.exe)]:
            obj = patch.object(i, name, value)
            obj.start()
            self.addCleanup(obj.stop)
        self.exe.write_bytes(b"old")
        (self.app / "a.dll").write_bytes(b"helper")
        self.mod = self.app / "mods/custom.esp"
        self.mod.parent.mkdir()
        self.mod.write_bytes(b"user")
        self.old = {"ModOrganizer.exe": i.sha(self.exe), "a.dll": i.sha(self.app / "a.dll")}
        self.new = {}
        for name, content in [("ModOrganizer.exe", b"new"), ("plugins/b.dll", b"replacement")]:
            digest = i.hashlib.sha256(content).hexdigest()
            self.new[name] = digest
            path = i.blob(digest)
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(content)
        self.state = {"active": self.old}
        i.record(self.state)

    def state_now(self):
        return i.json.loads((i.BASE / "versions.json").read_text())

    def test_roundtrip(self):
        i.switch(self.state, self.new)
        self.assertFalse((self.app / "a.dll").exists())
        self.mod.write_bytes(b"edited")
        current = self.state_now()
        i.switch(current, current["previous"])
        self.assertEqual(self.exe.read_bytes(), b"old")
        self.assertEqual((self.app / "a.dll").read_bytes(), b"helper")
        self.assertFalse((self.app / "plugins/b.dll").exists())
        self.assertEqual(self.mod.read_bytes(), b"edited")

    def test_conflict(self):
        self.exe.write_bytes(b"local")
        with self.assertRaises(RuntimeError):
            i.switch(self.state, self.new)
        self.assertEqual(self.exe.read_bytes(), b"local")
        self.assertTrue((self.app / "a.dll").exists())

    def test_symlink(self):
        (self.app / "plugins").symlink_to(self.mod.parent)
        with self.assertRaises(RuntimeError):
            i.switch(self.state, self.new)
        self.assertFalse((self.mod.parent / "b.dll").exists())

    def test_backup_damage(self):
        i.switch(self.state, self.new)
        i.blob(self.old["ModOrganizer.exe"]).write_bytes(b"corrupt")
        with self.assertRaises(RuntimeError):
            i.switch(self.state_now(), self.old)
        self.assertEqual(self.exe.read_bytes(), b"new")

    def test_interruption(self):
        original = i.atomic_file
        def fail(path, *args, **kwargs):
            if path == self.exe:
                raise OSError("no space")
            original(path, *args, **kwargs)
        with patch.object(i, "atomic_file", fail), self.assertRaises(OSError):
            i.switch(self.state, self.new)
        self.assertEqual(self.state_now(), self.state)
        self.assertEqual((self.app / "a.dll").read_bytes(), b"helper")
        self.assertFalse((self.app / "plugins/b.dll").exists())

    def test_recover_after_kill(self):
        i.switch(self.state, self.new)
        i.record(dict(self.state, pending=self.new))
        i.recover(self.state_now())
        self.assertEqual(self.exe.read_bytes(), b"old")
        self.assertEqual(self.state_now(), self.state)

    def test_reject_user_paths(self):
        for name in ("../x", "profiles/a", "mods/test", "downloads/a", "/etc/test",
                     "ModOrganizer.ini", "overwrite/b", "plugins/../x"):
            with self.assertRaises(RuntimeError):
                i.checked({**self.old, name: "0"*64})

    def test_duplicate_revision(self):
        i.switch(self.state, self.new)
        state = self.state_now()
        i.switch(state, self.new)
        self.assertEqual(state, self.state_now())


if __name__ == "__main__":
    unittest.main()
