"""Tester mode's test report (mo2_revamped_tester/report.py): the facts, the
instance's settings without window blobs, the profile's lists and the files of
the ZIP."""

from __future__ import annotations

import ctypes
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from mo2_revamped_tester import report


class FakeInfo:
    """What report.py asks of mo2_revamped_info.Mo2RevampedInfo."""

    def __init__(self, folders=(), base=None, versions=None, windows=None, game=None):
        self.folders = list(folders)
        self.base = base or [("report.txt", "bug report\n")]
        self.versions = versions if versions is not None else {
            "revamped": "1.1.0-beta.18", "mo2": "2.5.2", "qt": "6.12.0"}
        self.windows = windows if windows is not None else ["Windows: 11 (10.0.26300)"]
        self._organizer = mock.Mock()
        if game is None:
            self._organizer.managedGame.return_value = None
        else:
            self._organizer.managedGame.return_value = game

    def _build_report(self):
        return list(self.base)

    def _instance_data_dirs(self):
        return list(self.folders)

    def _component_versions(self):
        if isinstance(self.versions, Exception):
            raise self.versions
        return self.versions

    def _windows_facts(self):
        if isinstance(self.windows, Exception):
            raise self.windows
        return self.windows


class Facts(unittest.TestCase):
    def test_windows_has_no_wine(self):
        with mock.patch("ctypes.WinDLL", return_value=object()):
            self.assertEqual(report.wine_facts()[0], "Wine: no (Windows)")
        self.assertFalse(report.is_linux(["Wine: no (Windows)"]))
        self.assertFalse(report.is_linux(["Wine: unknown"]))
        self.assertTrue(report.is_linux(["Wine: 9.0", "Host: Linux 6.1"]))
        self.assertFalse(report.is_linux([]))

    def test_proton_is_found_by_its_variables(self):
        env = {"STEAM_COMPAT_TOOL_PATHS": "/x/GE-Proton9-20:/y/Proton 9.0;/z/other",
               "STEAM_COMPAT_DATA_PATH": "/data"}
        with mock.patch.dict(os.environ, env, clear=False):
            lines = report.wine_facts()
        self.assertIn("Proton: yes (GE-Proton9-20, Proton 9.0)", lines)
        with mock.patch.dict(os.environ, {"PROTONPATH": "/opt/proton-ge"}, clear=False):
            os.environ.pop("STEAM_COMPAT_TOOL_PATHS", None)
            os.environ.pop("STEAM_COMPAT_DATA_PATH", None)
            self.assertIn("Proton: yes (proton-ge)", report.wine_facts())
        with mock.patch.dict(os.environ, {"STEAM_COMPAT_DATA_PATH": "/data"}, clear=False):
            os.environ.pop("STEAM_COMPAT_TOOL_PATHS", None)
            os.environ.pop("PROTONPATH", None)
            self.assertIn("Proton: yes", report.wine_facts())

    def test_a_system_that_cannot_be_asked_is_unknown(self):
        with mock.patch("ctypes.WinDLL", side_effect=OSError("no ntdll")):
            self.assertEqual(report.wine_facts()[0], "Wine: unknown")

    def test_wine_shows_its_host_and_notes_proton_missing(self):
        class Func:
            def __init__(self, value=None):
                self.value = value
                self.restype = None
                self.argtypes = None

            def __call__(self, *args):
                if self.value is not None:
                    return self.value
                # wine_get_host_version(&sysname, &release): fill what ctypes passed
                args[0]._obj.value = b"Linux"
                args[1]._obj.value = b"6.8.0"

        class Ntdll:
            wine_get_version = Func(b"9.0")
            wine_get_host_version = Func()

        with mock.patch("ctypes.WinDLL", return_value=Ntdll()), \
                mock.patch.dict(os.environ, {}, clear=False):
            for name in ("STEAM_COMPAT_TOOL_PATHS", "STEAM_COMPAT_DATA_PATH", "PROTONPATH"):
                os.environ.pop(name, None)
            lines = report.wine_facts()
        self.assertEqual(lines[0], "Wine: 9.0")
        self.assertEqual(lines[1], "Host: Linux 6.8.0")
        self.assertEqual(lines[-1], "Proton: not detected")


class InstanceSettings(unittest.TestCase):
    def test_windows_shapes_and_binary_values_are_left_out(self):
        text = ("[General]\r\ngameName=Skyrim\r\nwindow=@ByteArray(\\x00\\x01)\r\n"
                "other=@Variant(\\0\\0)\r\n[Geometry]\r\nmain=@ByteArray(xx)\r\nplain=1\r\n"
                "[widgets]\r\nsplit=3\r\n[Settings]\r\nname=Ünï ñ\r\nweird=a=b\r\n"
                "[ Geometry ]\r\nx=1\r\n")
        out = report.instance_settings(text)
        self.assertIn("[General]", out)
        self.assertIn("gameName=Skyrim", out)
        self.assertIn("window=<binary value left out>", out)
        self.assertIn("other=<binary value left out>", out)
        self.assertNotIn("main=", out)
        self.assertNotIn("plain=1", out)
        self.assertNotIn("split", out)
        self.assertNotIn("x=1", out)
        self.assertIn("name=Ünï ñ", out)
        self.assertIn("weird=a=b", out)
        self.assertTrue(out.endswith("\n"))

    def test_empty_text(self):
        self.assertEqual(report.instance_settings(""), "\n")

    def test_a_value_that_looks_like_a_section_stays_a_value(self):
        out = report.instance_settings("[General]\nkey=[Geometry]\nafter=1\n")
        self.assertIn("after=1", out)


class Lists(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Profil é "))

    def test_missing_unreadable_and_utf8_files(self):
        self.assertIsNone(report.list_file(self.root / "nada.txt"))
        self.assertIsNone(report.list_file(self.root))  # a folder
        path = self.root / "plugins.txt"
        path.write_bytes("*Skyrim.esm\r\n*Ünï.esp\r\nbad \xff byte\r\n".encode("latin-1", "replace"))
        text = report.list_file(path)
        self.assertTrue(text.startswith("*Skyrim.esm\n"))
        self.assertTrue(text.endswith("\n"))

    def test_a_long_list_is_cut_and_says_so(self):
        path = self.root / "modlist.txt"
        path.write_text("\n".join(f"+Mod {n}" for n in range(report.MaxListLines + 25)),
                        encoding="utf-8")
        lines = report.list_file(path).splitlines()
        self.assertEqual(len(lines), report.MaxListLines + 1)
        self.assertEqual(lines[-1], "[... 25 more lines left out]")
        path.write_text("\n".join(f"+Mod {n}" for n in range(report.MaxListLines)),
                        encoding="utf-8")
        self.assertNotIn("left out", report.list_file(path))

    def test_events_text(self):
        self.assertEqual(report.events_text([]), "No events were recorded.\n")
        text = report.events_text([{"feature": "a", "detail": "ñ"}, {"feature": "b"}])
        self.assertEqual(text, '{"feature":"a","detail":"ñ"}\n{"feature":"b"}\n')


class Build(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="Instancia ü "))
        self.organizer = mock.Mock()
        self.organizer.profilePath.return_value = str(self.root / "profiles" / "Default")

    def profile(self, **files):
        folder = self.root / "profiles" / "Default"
        folder.mkdir(parents=True, exist_ok=True)
        for name, text in files.items():
            (folder / name.replace("_", ".")).write_text(text, encoding="utf-8")

    def names(self, files):
        return [name for name, _ in files]

    def test_files_in_order_with_the_instances_settings_and_profile(self):
        (self.root / "ModOrganizer.ini").write_text(
            "[General]\ngameName=Skyrim\n[Geometry]\nw=@ByteArray(1)\n", encoding="utf-8")
        self.profile(modlist_txt="+A\n", plugins_txt="*a.esp\n", archives_txt="x.bsa\n")
        events = [{"feature": "install.fomod", "result": "ok", "game": "SkyrimSE", "time": "t",
                   "detail": ""}]
        facts = {"version": "1", "system": "Windows", "environment": ["Python: 3.12", "Qt: 6"]}
        files = report.build(FakeInfo([self.root]), self.organizer, events, facts)
        self.assertEqual(self.names(files), [
            "tester/summary.md", "tester/checklist.txt", "tester/events.jsonl",
            "tester/environment.txt", "report.txt", "instance/ModOrganizer.ini",
            "profile/modlist.txt", "profile/plugins.txt", "profile/archives.txt"])
        text = dict(files)
        self.assertIn("Skyrim", text["instance/ModOrganizer.ini"])
        self.assertNotIn("w=", text["instance/ModOrganizer.ini"])
        self.assertEqual(text["tester/environment.txt"], "Python: 3.12\nQt: 6\n")
        self.assertIn("install.fomod", text["tester/events.jsonl"])

    def test_settings_come_from_the_first_folder_that_has_them(self):
        other = self.root / "other"
        other.mkdir()
        (other / "ModOrganizer.ini").write_text("[A]\nfrom=other\n", encoding="utf-8")
        (self.root / "ModOrganizer.ini").write_text("[A]\nfrom=root\n", encoding="utf-8")
        files = dict(report.build(FakeInfo([self.root / "nope", other, self.root]),
                                  self.organizer, [], {"environment": []}))
        self.assertIn("from=other", files["instance/ModOrganizer.ini"])
        self.assertNotIn("from=root", files["instance/ModOrganizer.ini"])

    def test_no_settings_no_profile_and_a_broken_organizer(self):
        self.organizer.profilePath.side_effect = RuntimeError("no profile")
        files = report.build(FakeInfo([self.root]), self.organizer, [], {})
        self.assertEqual(self.names(files), [
            "tester/summary.md", "tester/checklist.txt", "tester/events.jsonl",
            "tester/environment.txt", "report.txt"])
        self.assertEqual(dict(files)["tester/environment.txt"], "\n")

    def test_an_ini_that_cannot_be_read_is_skipped_but_the_rest_goes_on(self):
        (self.root / "ModOrganizer.ini").mkdir()  # a folder: is_file() is False
        self.profile(modlist_txt="+A\n")
        files = report.build(FakeInfo([self.root]), self.organizer, [], {"environment": []})
        self.assertIn("profile/modlist.txt", self.names(files))
        self.assertNotIn("instance/ModOrganizer.ini", self.names(files))
        (self.root / "ModOrganizer.ini").rmdir()
        (self.root / "ModOrganizer.ini").write_text("[A]\n", encoding="utf-8")
        with mock.patch.object(Path, "read_text", side_effect=OSError):
            files = report.build(FakeInfo([self.root]), self.organizer, [], {"environment": []})
        self.assertNotIn("instance/ModOrganizer.ini", self.names(files))

    def test_private_data_is_taken_out_of_every_file(self):
        user = os.environ.get("USERNAME") or Path.home().name
        self.profile(modlist_txt=f"+Mod by someone@example.com in C:/Users/{user}/mods\n")
        files = report.build(FakeInfo([self.root]),
                             self.organizer, [], {"environment": [f"home {user}"]})
        joined = "\n".join(text for _, text in files)
        self.assertNotIn("someone@example.com", joined)
        self.assertNotIn(user, joined)


class Environment(unittest.TestCase):
    def test_running_platform_matches_ntdll(self):
        version = getattr(ctypes.WinDLL("ntdll"), "wine_get_version", None)
        facts = report.environment(FakeInfo())
        if version is None:
            self.assertEqual(report.wine_facts()[0], "Wine: no (Windows)")
            self.assertFalse(facts["linux"])
            self.assertEqual(facts["system"], "11 (10.0.26300)")
        else:
            version.restype = ctypes.c_char_p
            expected = "Wine: " + version().decode("ascii")
            self.assertEqual(report.wine_facts()[0], expected)
            self.assertTrue(facts["linux"])
            self.assertIn(expected, facts["system"])


    def test_windows_facts_and_the_managed_game(self):
        game = mock.Mock()
        game.gameName.return_value = "Skyrim Special Edition"
        game.gameShortName.return_value = "SkyrimSE"
        game.gameVersion.return_value = "1.6.1170"
        root = Path(tempfile.mkdtemp(prefix="Env é "))
        (root / "ModOrganizer.ini").write_text("[General]\nGame_Edition = Steam \n", encoding="utf-8")
        with mock.patch.object(report, "wine_facts", return_value=["Wine: no (Windows)"]):
            facts = report.environment(FakeInfo([root], game=game))
        self.assertEqual(facts["version"], "1.1.0-beta.18")
        self.assertEqual(facts["system"], "11 (10.0.26300)")
        self.assertFalse(facts["linux"])
        lines = facts["environment"]
        self.assertEqual(lines[0], "MO2 Revamped: 1.1.0-beta.18")
        self.assertIn("Managed game: Skyrim Special Edition (SkyrimSE) 1.6.1170", lines)
        self.assertIn("Game store or edition: Steam", lines)

    def test_unknown_versions_and_failing_info(self):
        facts = report.environment(FakeInfo(versions=RuntimeError("x"),
                                            windows=RuntimeError("y")))
        self.assertEqual(facts["version"], "unknown version")
        self.assertIn("MO2 Revamped: unknown", facts["environment"])
        self.assertIn("Mod Organizer base: unknown", facts["environment"])
        self.assertTrue(facts["system"])
        facts = report.environment(FakeInfo(versions={}, windows=[]))
        self.assertTrue(facts["system"])

    def test_a_game_that_cannot_be_asked_adds_no_line(self):
        info = FakeInfo()
        info._organizer.managedGame.side_effect = RuntimeError
        lines = report.environment(info)["environment"]
        self.assertFalse(any(line.startswith("Managed game") for line in lines))

    def test_edition_only_from_the_first_instance_folder_that_has_an_ini(self):
        root = Path(tempfile.mkdtemp(prefix="Env "))
        first, second = root / "a", root / "b"
        first.mkdir()
        second.mkdir()
        (first / "ModOrganizer.ini").write_text("[General]\nname=x\n", encoding="utf-8")
        (second / "ModOrganizer.ini").write_text("game_edition=GOG\n", encoding="utf-8")
        lines = report.environment(FakeInfo([root / "none", first, second]))["environment"]
        self.assertFalse(any("Game store" in line for line in lines))

    def test_linux_names_wine_and_proton_as_the_system(self):
        with mock.patch.object(report, "wine_facts",
                               return_value=["Wine: 9.0", "Host: Linux 6.8", "Proton: yes (GE)"]):
            facts = report.environment(FakeInfo())
        self.assertTrue(facts["linux"])
        self.assertEqual(facts["system"], "Linux, Wine: 9.0, Proton: yes (GE)")


if __name__ == "__main__":
    unittest.main()
