"""Small in-memory stand-ins for the Windows resources and earlier installers."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import package


def record(name, data):
    return dict(Path=name, Length=len(data), Sha256=hashlib.sha256(data).hexdigest())


class LinuxPackage(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        self.icon = root / "icon.png"
        self.icon.write_bytes(b"icon")
        self.stub = root / "stub"
        self.stub.write_bytes(b"\x7fELF\x02\x01" + bytes(12) + b"\x3e\x00")
        self.out = root / "Instalar MO2 Revamped"
        self.folder = root / "overrides"
        fonts = self.folder / "fonts/inter"
        fonts.mkdir(parents=True)
        for face in package.FACES:
            (fonts / f"Inter-{face}.ttf").write_bytes(face.encode())
        (fonts / "LICENSE.txt").write_bytes(b"license")
        (self.folder / "ModOrganizer.exe").write_bytes(b"linux")
        (self.folder / "nxmhandler.exe").write_bytes(b"nxm")
        (self.folder / "linux-version.txt").write_text(package.VERSION + "\n")

        self.payload = root / "Mo2RevampedSetup.payload.zip"
        self.manifest = root / "manifest.json"
        files = {"ModOrganizer.exe": b"windows", "vcruntime-wine/a.dll": b"copy",
                 "dlls/a.dll": b"preserve", "fonts/data": b"unchanged"}
        with zipfile.ZipFile(self.payload, "w") as archive:
            for name, data in files.items():
                archive.writestr(name, data)
        self.base = dict(Version="2.0.0", TotalBytes=sum(map(len, files.values())),
                         Files=[record(n.replace("/", "\\"), d) for n, d in files.items()])
        self.manifest.write_bytes(package.encode(self.base))
        for key, path in (("MANIFEST_SHA256", self.manifest), ("PAYLOAD_SHA256", self.payload)):
            p = patch.object(package, key, package.install.sha(path))
            p.start()
            self.addCleanup(p.stop)

    def build(self, *previous):
        package.build(self.manifest, self.icon, self.out, self.stub, self.folder, previous)

    def test_artifact(self):
        prior = self.folder.parent / "RC.6"
        older = dict(Files=[record("ModOrganizer.exe", b"legacy")])
        with zipfile.ZipFile(prior, "w") as old:
            old.writestr("manifest.json", package.encode(self.base))
            old.writestr("update.json", package.encode(dict(legacy=[older])))
            old.writestr("setup.exe", b"old setup")
        self.build(prior, prior)
        first = self.out.read_bytes()
        self.assertTrue(first.startswith(self.stub.read_bytes()))
        self.assertEqual(self.out.stat().st_mode & 0o777, 0o755)
        self.build(prior)
        self.assertEqual(first, self.out.read_bytes())
        with zipfile.ZipFile(self.out) as bundle:
            self.assertEqual(json.loads(bundle.read("update.json")), {"legacy": [self.base, older]})
            main = json.loads(bundle.read("manifest.json"))
            self.assertEqual(main["Version"], package.VERSION)
            self.assertEqual(main["TotalBytes"], sum(f["Length"] for f in main["Files"]))
            names = package.install.manifest(main["Files"])
            self.assertCountEqual(bundle.namelist(), ["__main__.py", "assistant_ui.py", "steam.py",
                                  "launcher.py", "icon.png", "manifest.json", "update.json"]
                                  + ["payload/" + name for name in names])
            for entry in main["Files"]:
                key = "payload/" + entry["Path"]
                self.assertEqual(bundle.getinfo(key).compress_type, zipfile.ZIP_DEFLATED)
                self.assertEqual(entry, record(entry["Path"], bundle.read(key)))
            self.assertEqual(bundle.read("payload/a.dll"), b"copy")
            self.assertEqual(bundle.read("payload/dlls/a.dll"), b"preserve")
            self.assertEqual(bundle.read("payload/ModOrganizer.exe"), b"linux")
            self.assertEqual(bundle.read("payload/fonts/inter/Inter-Bold.ttf"), b"Bold")
            self.assertEqual(bundle.read("payload/fonts/data"), b"unchanged")

    def test_tampered_archive_does_not_replace_existing_build(self):
        self.out.write_bytes(b"previous")
        with self.payload.open("ab") as archive:
            archive.write(b"changed")
        with self.assertRaisesRegex(ValueError, "original Windows"):
            self.build()
        self.assertEqual(self.out.read_bytes(), b"previous")

    def test_verifies_original_even_when_overridden(self):
        self.base["Files"][0]["Sha256"] = "0" * 64
        self.manifest.write_bytes(package.encode(self.base))
        with patch.object(package, "MANIFEST_SHA256", package.install.sha(self.manifest)):
            with self.assertRaisesRegex(ValueError, "Payload mismatch: ModOrganizer.exe"):
                self.build()

    def test_missing_license(self):
        (self.folder / "fonts/inter/LICENSE.txt").unlink()
        with self.assertRaisesRegex(ValueError, "LICENSE.txt"):
            self.build()

    def test_no_linked_overrides_or_conflicting_wine_names(self):
        link = self.folder / "link"
        link.symlink_to(self.manifest)
        with self.assertRaisesRegex(ValueError, "Invalid Linux override"):
            self.build()
        link.unlink()
        (self.folder / "modorganizer.EXE").write_bytes(b"conflict")
        with self.assertRaises(RuntimeError):
            self.build()


if __name__ == "__main__":
    unittest.main()
