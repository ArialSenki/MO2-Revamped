"""The Native DLL profile's remaining branches: mods MO2 can't give or whose
folder is gone, a layout that can't be searched, a winner that went missing
or leaves its mod, and an initializer of a copy that doesn't load."""

from __future__ import annotations

import json
import subprocess
from pathlib import Path
from unittest import mock

from fake_organizer import FakeModList
from test_cov_game_fakes import use_mod_settings
from test_cov_game_native import ProfileBase


class FakeMod:
    def __init__(self, path):
        self.path = path

    def absolutePath(self):
        return str(self.path)


class ModsMissing(ProfileBase):
    def test_a_legacy_mod_that_the_list_cant_give_or_whose_folder_is_gone(self):
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            data = self.resolve("mod = A\nnative_1 = DLLs/a.dll\n")
        self.assertIn("unavailable", data["error"])
        gone = Path(self.organizer.base) / "gone"
        with mock.patch.object(FakeModList, "getMod", return_value=FakeMod(gone)):
            data = self.resolve("mod = A\nnative_1 = DLLs/a.dll\n")
        self.assertIn("folder", data["error"])

    def test_a_mapped_mod_that_the_list_cant_give_or_whose_folder_is_gone(self):
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
        self.assertIn("unavailable", data["error"])
        gone = Path(self.organizer.base) / "gone"
        with mock.patch.object(FakeModList, "getMod", return_value=FakeMod(gone)):
            data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
        self.assertIn("folder", data["error"])

    def test_an_empty_mod_mapping(self):
        data = self.resolve("native_1 = DLLs/a.dll\nmod_1 =\n")
        self.assertIn("mod mapping", data["error"])


class RouteIndexes(ProfileBase):
    def index(self, **extra):
        root = self.organizer.mods / "A"
        (root / "Other" / "z").mkdir(parents=True, exist_ok=True)
        (root / "Other" / "z" / "solo.dll").write_bytes(b"MZ")
        value = json.dumps({"dlls": ["Other/z/solo.dll"], **extra})
        return use_mod_settings(self.organizer, {"A": {self.game.InstalledNativeRouteIndexSetting: value}})

    def test_native_folder_alias_and_file_name_fallback(self):
        with self.index():
            data = self.resolve("native_1 = natives/solo.dll\nmod_1 = A\n")
            self.assertEqual(data["entries"][0]["virtual_path"], "Other/z/solo.dll")
            # no alias matches, the file's own name does
            data = self.resolve("native_1 = elsewhere/solo.dll\nmod_1 = A\n")
            self.assertEqual(data["entries"][0]["virtual_path"], "Other/z/solo.dll")

    def test_an_indexed_file_that_cant_be_resolved(self):
        real = Path.resolve

        def resolve(path, strict=False):
            if strict and path.name == "solo.dll":
                raise OSError("dead link")
            return real(path, strict=strict)

        with self.index(), mock.patch.object(Path, "resolve", resolve):
            data = self.resolve("native_1 = elsewhere/solo.dll\nmod_1 = A\n")
        self.assertEqual(data["entries"], [])


class LinkedIndex(RouteIndexes):
    def test_an_indexed_route_through_a_link_that_leaves_the_mod(self):
        outside = Path(self.organizer.base) / "outside"
        (outside / "z").mkdir(parents=True)
        (outside / "z" / "solo.dll").write_bytes(b"MZ")
        root = self.organizer.mods / "A"
        done = subprocess.run(["cmd", "/c", "mklink", "/J", str(root / "Linked"), str(outside)],
                              capture_output=True)
        try:
            self.assertEqual(done.returncode, 0)
            value = json.dumps({"dlls": ["Linked/z/solo.dll"]})
            with use_mod_settings(self.organizer, {"A": {self.game.InstalledNativeRouteIndexSetting: value}}):
                data = self.resolve("native_1 = elsewhere/solo.dll\nmod_1 = A\n")
            self.assertEqual(data["entries"], [])
        finally:
            subprocess.run(["cmd", "/c", "rmdir", str(root / "Linked")], capture_output=True)


class LayoutSearch(ProfileBase):
    def test_a_dll_that_cant_be_resolved_is_not_a_match(self):
        self.organizer.add_mod("C", ["DLLs/Moved/tool.dll"])
        real = Path.resolve

        def resolve(path, strict=False):
            if strict and path.name == "tool.dll":
                raise OSError("dead link")
            return real(path, strict=strict)

        with mock.patch.object(Path, "resolve", resolve):
            data = self.resolve("native_1 = natives/tool.dll\nmod_1 = C\n")
        self.assertEqual(data["entries"], [])

    def test_a_dll_found_in_the_layout(self):
        # its name is a file name, not a pattern: [ ] would not match itself
        for index, name in enumerate(("tool.dll", "tool[1].dll", "Tool [x64].dll")):
            with self.subTest(name=name):
                mod = f"C{index}"
                self.organizer.add_mod(mod, [f"DLLs/Moved/{name}"])
                data = self.resolve(f"native_1 = natives/{name}\nmod_1 = {mod}\n")
                self.assertIsNone(data["error"])
                self.assertEqual([e["virtual_path"] for e in data["entries"]], [f"DLLs/Moved/{name}"])

    def test_a_folder_that_cant_be_searched(self):
        self.organizer.add_mod("C", ["DLLs/Moved/tool.dll"])
        with mock.patch.object(Path, "rglob", side_effect=OSError("denied")):
            data = self.resolve("native_1 = natives/tool.dll\nmod_1 = C\n")
        self.assertIn("Could not search", data["error"])


class Winners(ProfileBase):
    def test_a_winner_the_list_cant_give(self):
        self.organizer.add_mod("B", ["DLLs/a.dll"])
        state = {"after_origins": False}
        real_get_mod = FakeModList.getMod

        def origins(virtual):
            state["after_origins"] = True
            return ["B"]

        def get_mod(modlist, name):
            return None if state["after_origins"] else real_get_mod(modlist, name)

        with mock.patch.object(self.organizer, "getFileOrigins", origins), \
                mock.patch.object(FakeModList, "getMod", get_mod):
            data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
        self.assertIn("unavailable", data["error"])

    def test_a_winner_whose_file_went_since_the_list(self):
        self.organizer.add_mod("B", ["parts/other.dcx"])
        with mock.patch.object(self.organizer, "getFileOrigins", return_value=["B"]):
            data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
        self.assertEqual(data["entries"], [])
        self.assertIsNone(data["error"])

    def test_a_winner_that_leaves_its_mod(self):
        outside = Path(self.organizer.base) / "outside"
        outside.mkdir()
        (outside / "a.dll").write_bytes(b"MZ")
        root = self.organizer.add_mod("B", ["parts/other.dcx"])
        done = subprocess.run(["cmd", "/c", "mklink", "/J", str(root / "DLLs"), str(outside)], capture_output=True)
        try:
            self.assertEqual(done.returncode, 0)
            with mock.patch.object(self.organizer, "getFileOrigins", return_value=["B"]):
                data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
            self.assertIn("leaves its MO2 mod", data["error"])
        finally:
            subprocess.run(["cmd", "/c", "rmdir", str(root / "DLLs")], capture_output=True)

    def test_a_winner_that_is_not_a_file(self):
        root = self.organizer.add_mod("B", ["parts/other.dcx"])
        (root / "DLLs" / "a.dll").mkdir(parents=True)
        with mock.patch.object(self.organizer, "getFileOrigins", return_value=["B"]):
            data = self.resolve("native_1 = DLLs/a.dll\nmod_1 = A\n")
        self.assertIn("not a DLL", data["error"])

    def test_an_initializer_of_a_copy_that_does_not_load_is_dropped(self):
        self.organizer.add_mod("B", ["DLLs/a.dll"])
        self.organizer.write_profile_ini("")
        text = ("[RevampedNativeProfile]\nversion = 2\nnative_1 = DLLs/a.dll\nmod_1 = B\n"
                "native_2 = DLLs/a.dll\nmod_2 = A\ninitializer_2 = FromA\n")
        (self.organizer.profile_dir / "eldenring_mo2_startup.ini").write_text(text, encoding="utf-8")
        notes: list = []
        data = self.game._read_revamped_native_profile(self.organizer.profile(), notes)
        self.assertEqual(len(data["entries"]), 1)
        self.assertIsNone(data["entries"][0]["initializer"])
        self.assertTrue(any("dropped initializer 'FromA'" in text for _log, text in notes))


class LoadOrderGaps(ProfileBase):
    def test_nothing_declared_leaves_the_libraries_alone(self):
        libraries = [Path("C:/x/a.dll")]
        self.assertEqual(self.game._apply_revamped_native_load_order(libraries, {}), libraries)

    def test_mods_the_list_cant_give_are_skipped(self):
        data = self.resolve("mod = A\nnative_1 = DLLs/sub/deep.dll\n")
        with mock.patch.object(FakeModList, "getMod", return_value=None):
            result = self.game._apply_revamped_native_load_order([Path("C:/x/other.dll")], data)
        self.assertIsInstance(result, list)

    def test_declared_names_outside_the_scope_and_libraries_that_cant_be_resolved(self):
        data = {"scope_root": Path("C:/scope"), "declared_names": {"a.dll"}, "scope_priority": 0}
        outside = [Path("C:/other/a.dll"), Path("C:/other/b.dll")]
        result = self.game._apply_revamped_native_load_order(outside, data)
        self.assertEqual([p.name for p in result], ["b.dll"])
        with mock.patch.object(Path, "resolve", side_effect=OSError("dead link")):
            result = self.game._apply_revamped_native_load_order(
                [Path("C:/other/c.dll")], {"declared_libraries": {"x"}, "entries": []})
        self.assertEqual([p.name for p in result], ["c.dll"])


class IndexedFileGone(RouteIndexes):
    def test_an_indexed_file_that_goes_after_the_index_was_read(self):
        real = Path.resolve
        seen = {"count": 0}

        def resolve(path, strict=False):
            if strict and path.name == "solo.dll" and "Other" in path.parts:
                seen["count"] += 1
                if seen["count"] > 1:
                    raise OSError("gone meanwhile")
            return real(path, strict=strict)

        with self.index(), mock.patch.object(Path, "resolve", resolve):
            data = self.resolve("native_1 = elsewhere/solo.dll\nmod_1 = A\n")
        self.assertEqual(data["entries"], [])

