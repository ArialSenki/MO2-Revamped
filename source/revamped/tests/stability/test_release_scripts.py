"""The release scripts of source/revamped/installer (compile_python_plugins.py,
build_python_runtime_overlay.py, make_basic_games_manifest.py), run over folders
in the temp folder with stand-ins for the stage's mobase and PyQt6. Nothing
touches the network or the real runtime.

    py -3.12 -I source/revamped/tests/stability/test_release_scripts.py
"""

from __future__ import annotations

import builtins
import contextlib
import hashlib
import importlib.util
import io
import json
import marshal
import os
import runpy
import struct
import sys
import tempfile
import textwrap
import types
import unittest
import zipfile
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
INSTALLER = HERE.parents[1] / "installer"


def load(name: str):
    spec = importlib.util.spec_from_file_location(f"script_{name}", INSTALLER / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


compile_plugins = load("compile_python_plugins")
overlay = load("build_python_runtime_overlay")
manifest_script = load("make_basic_games_manifest")


def run_main(module, argv, version=None):
    """module.main() with sys.argv, its output captured: (result or the exception, stdout, stderr)."""
    out, err = io.StringIO(), io.StringIO()
    fake_sys = None
    if version is not None:
        fake_sys = types.SimpleNamespace(version_info=version, version=".".join(map(str, version[:3])) + " (test)")
    result = None
    with mock.patch.object(sys, "argv", ["script"] + list(argv)), contextlib.redirect_stdout(out), \
            contextlib.redirect_stderr(err):
        if fake_sys is not None:
            with mock.patch.object(module, "sys", fake_sys):
                try:
                    result = module.main()
                except BaseException as error:  # noqa: BLE001 (the tests look at it)
                    result = error
        else:
            try:
                result = module.main()
            except BaseException as error:  # noqa: BLE001
                result = error
    return result, out.getvalue(), err.getvalue()


def write(path: Path, data) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(data, str):
        path.write_text(data, encoding="utf-8")
    else:
        path.write_bytes(data)
    return path


class TempCase(unittest.TestCase):
    def setUp(self):
        holder = tempfile.TemporaryDirectory(prefix="mo2-release-test-")
        self.addCleanup(holder.cleanup)
        self.root = Path(holder.name)


# ---------------------------------------------------------------------------
# compile_python_plugins.py


class CompilePlugins(TempCase):
    MAGIC = importlib.util.MAGIC_NUMBER.hex()

    def stage(self):
        stage = self.root / "stage"
        write(stage / "plugins" / "single.py", "x = 1\n")
        write(stage / "plugins" / "pkg" / "__init__.py", "")
        write(stage / "plugins" / "pkg" / "mod.py", "y = 2\n")
        write(stage / "plugins" / "pkg" / "readme.txt", "not python")
        write(stage / "plugins" / "pkg" / "__pycache__" / "skipped.py", "z = 3\n")
        return stage

    def test_wrong_magic_compiles_nothing(self):
        stage = self.stage()
        code, out, err = run_main(compile_plugins, [str(stage), "00000000"])
        self.assertEqual(code, 2)
        self.assertIn("not the bundled", err)
        self.assertFalse((stage / "plugins" / "pkg" / "__pycache__" / "mod.cpython-312.opt-2.pyc").exists())

    def test_compiles_what_is_imported_and_not_the_single_files(self):
        stage = self.stage()
        code, out, err = run_main(compile_plugins, [str(stage), self.MAGIC.upper()])
        self.assertEqual(code, 0, err)
        self.assertIn("compiled 2 files", out)
        cache = stage / "plugins" / "pkg" / "__pycache__"
        compiled = importlib.util.cache_from_source(str(stage / "plugins" / "pkg" / "mod.py"), optimization=2)
        self.assertTrue(Path(compiled).is_file())
        # a checked-hash file: flags 3 (hash based, checked)
        self.assertEqual(struct.unpack_from("<I", Path(compiled).read_bytes(), 4)[0], 3)
        self.assertFalse((stage / "plugins" / "__pycache__").exists())
        self.assertFalse((cache / "skipped.cpython-312.opt-2.pyc").exists())

    def test_a_file_that_does_not_compile_fails_the_run(self):
        stage = self.stage()
        write(stage / "plugins" / "pkg" / "broken.py", "def (:\n")
        code, out, err = run_main(compile_plugins, [str(stage), self.MAGIC])
        self.assertEqual(code, 1)
        self.assertIn("not compiled: plugins/pkg/broken.py", err)
        self.assertIn("compiled 2 files", out)


# ---------------------------------------------------------------------------
# build_python_runtime_overlay.py


def make_pe(pdb=b"C:\\build\\out\\x.pdb", *, magic=0x20B, kind=2, rva=0x1000, size=28, optional_size=None,
            sections=None, rsds=b"RSDS", data_size=None, data_pointer=0x300, length=0x600,
            pe_offset=0x80, signature=b"PE\0\0", mz=b"MZ"):
    data = bytearray(length)
    data[0:2] = mz
    struct.pack_into("<I", data, 0x3C, pe_offset)
    data[pe_offset:pe_offset + 4] = signature
    coff = pe_offset + 4
    optional = coff + 20
    if optional_size is None:
        optional_size = 240 if magic == 0x20B else 224
    if sections is None:
        sections = [(0x200, 0x1000, 0x200, 0x200)]
    struct.pack_into("<H", data, coff + 2, len(sections))
    struct.pack_into("<H", data, coff + 16, optional_size)
    struct.pack_into("<H", data, optional, magic)
    directories = optional + (112 if magic == 0x20B else 96)
    if directories + 6 * 8 + 8 <= length:
        struct.pack_into("<II", data, directories + 6 * 8, rva, size)
    table = optional + optional_size
    for index, (virtual_size, virtual_address, raw_size, raw_pointer) in enumerate(sections):
        if table + index * 40 + 40 <= length:
            struct.pack_into("<IIII", data, table + index * 40 + 8, virtual_size, virtual_address, raw_size, raw_pointer)
    # the debug record is at the section's raw data, the CodeView record at 0x300
    if 0x200 + 28 <= length:
        struct.pack_into("<I", data, 0x200 + 12, kind)
        struct.pack_into("<I", data, 0x200 + 16, 24 + len(pdb) + 1 if data_size is None else data_size)
        struct.pack_into("<I", data, 0x200 + 24, data_pointer)
    if 0x300 + 24 + len(pdb) + 1 <= length:
        data[0x300:0x304] = rsds
        data[0x318:0x318 + len(pdb)] = pdb
    return bytes(data)


def with_pe_offset(data, offset):
    data = bytearray(data)
    struct.pack_into("<I", data, 0x3C, offset)
    return bytes(data)


class NormalizePdbPath(TempCase):
    def normalize(self, data):
        path = write(self.root / "x.dll", data)
        return overlay.normalize_pe_pdb_path(path), path

    def test_a_full_path_keeps_only_the_name(self):
        changed, path = self.normalize(make_pe(b"C:\\Users\\someone\\build\\python312.pdb"))
        self.assertEqual(changed, 1)
        data = path.read_bytes()
        self.assertIn(b"python312.pdb\0\0\0", data)
        self.assertNotIn(b"Users", data)
        self.assertEqual(overlay.normalize_pe_pdb_path(path), 0)  # nothing left to change

    def test_forward_slashes_and_the_32_bit_header(self):
        changed, path = self.normalize(make_pe(b"C:/build/out/x86.pdb", magic=0x10B))
        self.assertEqual(changed, 1)
        self.assertIn(b"x86.pdb\0", path.read_bytes())

    def test_records_that_are_not_a_pdb_path_stay(self):
        for case in (dict(kind=1), dict(data_size=10), dict(data_pointer=0x5000), dict(rsds=b"NB10"),
                     dict(pdb=b"")):
            with self.subTest(case=case):
                original = make_pe(**case)
                changed, path = self.normalize(original)
                self.assertEqual(changed, 0)
                self.assertEqual(path.read_bytes(), original)

    def test_no_debug_directory_changes_nothing(self):
        changed, _ = self.normalize(make_pe(rva=0))
        self.assertEqual(changed, 0)

    def test_a_second_section_can_hold_the_directory(self):
        changed, _ = self.normalize(make_pe(sections=[(0x100, 0x5000, 0x100, 0x100), (0x200, 0x1000, 0x200, 0x200)]))
        self.assertEqual(changed, 1)

    def test_images_that_are_not_valid_are_refused(self):
        cases = {
            "short": b"MZ" + bytes(10),
            "no MZ": make_pe(mz=b"ZM"),
            "PE offset past the end": with_pe_offset(make_pe(), 0x5F0),
            "no PE signature": make_pe(signature=b"XX\0\0"),
            "truncated optional header": make_pe(optional_size=0x7000),
            "unsupported optional header": make_pe(magic=0x1234),
            "no debug data directory": make_pe(optional_size=112),
            "RVA in no section": make_pe(rva=0x9000),
            "section with no raw data in the file": make_pe(sections=[(0x200, 0x1000, 0x200, 0x10000)]),
            "section table cut": make_pe(sections=[(0x200, 0x2000, 0x200, 0x200)] * 200),
            "no records": make_pe(size=10),
            "records past the end": make_pe(size=28 * 1000),
            "unterminated path": make_pe(b"C:\\a\\b.pdb", data_size=24 + 10),
            "not ASCII": make_pe("C:\\\u00e9.pdb".encode("latin-1")),
        }
        for label, data in cases.items():
            with self.subTest(label):
                path = write(self.root / "bad.dll", data)
                with self.assertRaises(RuntimeError):
                    overlay.normalize_pe_pdb_path(path)

    def test_an_unterminated_path_needs_no_terminator_inside_the_record(self):
        # the NUL right after the record is outside it: still refused
        data = bytearray(make_pe(b"C:\\a\\b.pdb", data_size=24 + 10))
        self.assertEqual(data[0x318 + 10], 0)
        with self.assertRaises(RuntimeError):
            overlay.normalize_pe_pdb_path(write(self.root / "u.dll", bytes(data)))


def pyc_of(co_filename: str, source: str = "value = 1\n") -> bytes:
    code = compile(source, co_filename, "exec")
    return importlib.util.MAGIC_NUMBER + bytes(12) + marshal.dumps(code)


def zip_of(path: Path, entries):
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w") as archive:
        for name, payload in entries:
            archive.writestr(zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)), payload)
    return path


class Overlay(TempCase):
    GOOD = (3, 12, 15, "final", 0)

    def fixture(self, entries=None, libffi=True, extensions=("foo.pyd", "_ssl.pyd", "_hashlib.pyd", "mobase.pyd")):
        r = self.root
        write(r / "src" / "Lib" / "mod.py", "value = 1\n")
        write(r / "src" / "Lib" / "pkg" / "inner.py", "inner = 2\n")
        build = r / "build"
        write(build / "python.exe", b"exe")
        write(build / "python312.dll", make_pe(b"D:\\machine\\python312.pdb"))
        if libffi:
            write(build / "libffi-8.dll", make_pe(b"D:\\machine\\libffi.pdb"))
            write(r / "base" / "dlls" / "libffi-8.dll", b"installed")
        write(build / "foo.pyd", make_pe(b"D:\\machine\\foo.pdb"))
        for name in extensions:
            write(r / "base" / "libs" / name, b"installed")
        write(r / "ssl" / "_ssl.pyd", make_pe(b"D:\\machine\\_ssl.pdb"))
        write(r / "ssl" / "_hashlib.pyd", make_pe(b"D:\\machine\\_hashlib.pdb"))
        if entries is None:
            entries = [("mod.pyc", pyc_of("Lib/mod.py")), ("pkg/inner.pyc", pyc_of("Lib/pkg/inner.py")),
                       ("data.txt", b"kept as it is")]
        zip_of(r / "base" / "libs" / "pythoncore.zip", entries)

    def argv(self, **override):
        r = self.root
        values = {"--python-source": r / "src", "--python-build": r / "build", "--base-plugin-python": r / "base",
                  "--openssl-extension-directory": r / "ssl", "--output": r / "out", "--openssl-version": "3.5.9"}
        values.update(override)
        return [item for key, value in values.items() for item in (key, str(value))]

    def run_overlay(self, version=GOOD, **override):
        return run_main(overlay, self.argv(**override), version)

    def test_builds_the_overlay_and_its_manifest(self):
        self.fixture()
        result, out, err = self.run_overlay()
        self.assertEqual(result, 0, err)
        self.assertIn("Prepared Python 3.12.15 overlay with 2 rebuilt modules.", out)
        out_dir = self.root / "out"
        manifest = json.loads((out_dir / "runtime-manifest.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["compiled_bytecode_modules"], 2)
        self.assertEqual(manifest["openssl_version"], "3.5.9")
        self.assertEqual(manifest["normalized_pdb_paths"], 5)
        self.assertEqual(sorted(manifest["files"]), ["dlls/libffi-8.dll", "dlls/python312.dll", "libs/_hashlib.pyd",
                                                     "libs/_ssl.pyd", "libs/foo.pyd", "libs/pythoncore.zip"])
        for name, digest in manifest["files"].items():
            self.assertEqual(hashlib.sha256((out_dir / name).read_bytes()).hexdigest(), digest)
        # the OpenSSL extensions come from their own folder, mobase is not copied
        self.assertIn(b"_ssl.pdb", (out_dir / "libs" / "_ssl.pyd").read_bytes())
        self.assertFalse((out_dir / "libs" / "mobase.pyd").exists())
        with zipfile.ZipFile(out_dir / "libs" / "pythoncore.zip") as archive:
            self.assertEqual(archive.read("data.txt"), b"kept as it is")
            payload = archive.read("pkg/inner.pyc")
            self.assertEqual(payload[:4], importlib.util.MAGIC_NUMBER)
            self.assertEqual(marshal.loads(payload[16:]).co_filename, "Lib/pkg/inner.py")
            self.assertEqual(archive.getinfo("mod.pyc").date_time, (2026, 10, 8, 0, 0, 0))

    def test_sqlite_extension_requires_its_runtime(self):
        self.fixture(extensions=("_sqlite3.pyd",))
        write(self.root / "build" / "_sqlite3.pyd", make_pe(b"_sqlite3.pdb"))
        error, _, _ = self.run_overlay()
        self.assertIsInstance(error, FileNotFoundError)
        self.assertIn("sqlite3.dll", str(error))
        write(self.root / "build" / "sqlite3.dll", make_pe(b"sqlite3.pdb"))
        out = self.root / "fixed"
        self.assertEqual(self.run_overlay(**{"--output": out})[0], 0)
        files = json.loads((out / "runtime-manifest.json").read_text(encoding="utf-8"))["files"]
        for name in ("libs/_sqlite3.pyd", "libs/sqlite3.dll"):
            self.assertEqual(files[name], hashlib.sha256((out / name).read_bytes()).hexdigest())

    def test_without_libffi_in_the_installed_runtime_it_is_not_copied(self):
        self.fixture(libffi=False)
        result, out, err = self.run_overlay()
        self.assertEqual(result, 0, err)
        manifest = json.loads((self.root / "out" / "runtime-manifest.json").read_text(encoding="utf-8"))
        self.assertNotIn("dlls/libffi-8.dll", manifest["files"])
        self.assertFalse((self.root / "out" / "dlls" / "libffi-8.dll").exists())

    def test_an_empty_output_folder_is_fine_and_a_used_one_is_not(self):
        self.fixture()
        (self.root / "out").mkdir()
        result, _, _ = self.run_overlay()
        self.assertEqual(result, 0)
        result, _, _ = self.run_overlay()
        self.assertIsInstance(result, RuntimeError)
        self.assertIn("new or empty", str(result))

    def test_wrong_interpreter_or_openssl(self):
        self.fixture()
        result, _, _ = self.run_overlay(version=(3, 12, 10, "final", 0))
        self.assertIsInstance(result, RuntimeError)
        self.assertIn("3.12.15", str(result))
        result, _, _ = self.run_overlay(**{"--openssl-version": "3.0.1"})
        self.assertIsInstance(result, RuntimeError)
        self.assertIn("OpenSSL 3.5.9", str(result))
        self.assertFalse((self.root / "out").exists())

    def test_missing_inputs(self):
        for label, victim in (("Lib", "src/Lib"), ("runtime libs", "base/libs"), ("OpenSSL folder", "ssl"),
                              ("python.exe", "build/python.exe"), ("python312.dll", "build/python312.dll"),
                              ("pythoncore.zip", "base/libs/pythoncore.zip")):
            with self.subTest(label):
                holder = tempfile.TemporaryDirectory(prefix="mo2-release-test-")
                self.addCleanup(holder.cleanup)
                self.root = Path(holder.name)
                self.fixture()
                target = self.root / victim
                if target.is_dir():
                    import shutil
                    shutil.rmtree(target)
                else:
                    target.unlink()
                result, _, _ = self.run_overlay()
                self.assertIsInstance(result, FileNotFoundError)

    def test_an_extension_the_build_lacks_is_an_error(self):
        self.fixture(extensions=("foo.pyd", "missing.pyd"))
        result, _, _ = self.run_overlay()
        self.assertIsInstance(result, FileNotFoundError)
        self.assertIn("missing.pyd", str(result))

    def test_bad_core_archives(self):
        pe = make_pe()
        cases = {
            "empty": ([], "empty"),
            "absolute path": ([("/abs/x.txt", b"x")], "Unsafe path"),
            "path with ..": ([("../x.txt", b"x")], "Unsafe path"),
            "short bytecode": ([("mod.pyc", b"\x00" * 8)], "bytecode format"),
            "other Python's bytecode": ([("mod.pyc", b"\x01\x02\x03\x04" + bytes(40))], "bytecode format"),
            "no source": ([("none.pyc", pyc_of("Lib/none.py"))], None),
            "absolute source in the bytecode": ([("mod.pyc", pyc_of("C:\\build\\Lib\\mod.py"))], "Unsafe source path"),
            "source with .. in the bytecode": ([("mod.pyc", pyc_of("Lib/../mod.py"))], "Unsafe source path"),
            "no bytecode at all": ([("data.txt", b"x")], "No Python bytecode"),
        }
        for label, (entries, text) in cases.items():
            with self.subTest(label):
                holder = tempfile.TemporaryDirectory(prefix="mo2-release-test-")
                self.addCleanup(holder.cleanup)
                self.root = Path(holder.name)
                self.fixture(entries=entries)
                result, _, _ = self.run_overlay()
                if text is None:
                    self.assertIsInstance(result, FileNotFoundError)
                else:
                    self.assertIsInstance(result, RuntimeError)
                    self.assertIn(text, str(result))
        del pe

    def test_a_binary_that_is_not_a_pe_stops_the_build(self):
        self.fixture()
        write(self.root / "build" / "foo.pyd", b"not a PE image at all, just text that is long enough for the header check")
        result, _, _ = self.run_overlay()
        self.assertIsInstance(result, RuntimeError)
        self.assertIn("Expected a PE image", str(result))


# ---------------------------------------------------------------------------
# make_basic_games_manifest.py: the stage's PyQt6, mobase and basic_games are stand-ins

BASIC_GAME = '''
from pathlib import Path


class _Mapping:
    def __init__(self, name):
        self._exposed_name = name


class _Mappings:
    def __init__(self, names):
        for index, name in enumerate(names):
            setattr(self, f"m{index}", _Mapping(name))
        self.other = object()


class _Version:
    def canonicalString(self):
        return "1.0.0"


class _Setting:
    def __init__(self, key, description, default_value):
        self.key, self.description, self.default_value = key, description, default_value


class BasicGame:
    EXPOSED = ("GameName", "GameBinary", "Extra", "Absent", "GameDataPath")
    GameName = "Base"
    GameBinary = "base.exe"
    GameDataPath = "data"
    Extra = None

    def __init__(self):
        self._mappings = _Mappings(self.EXPOSED)

    def name(self): return type(self).__name__ + " plugin"
    def author(self): return "someone"
    def description(self): return "d"
    def gameName(self): return self.GameName
    def gameShortName(self): return "short"
    def validShortNames(self): return ["a", "b"]
    def gameNexusName(self): return "nexus"
    def nexusGameID(self): return 1
    def nexusModOrganizerID(self): return 2
    def version(self): return _Version()
    def settings(self): return [_Setting("key", "text", self.GameBinary)]
    def keep(self): pass
'''


class FakeStandardPaths:
    class StandardLocation:
        DocumentsLocation = 1
        HomeLocation = 2

    places = {1: "", 2: ""}

    @staticmethod
    def writableLocation(kind):
        return FakeStandardPaths.places[kind]


class FakeBox:
    @staticmethod
    def critical(*args, **kwargs):
        raise AssertionError("the script must replace it")


class Manifest(TempCase):
    def setUp(self):
        super().setUp()
        self.stage = self.root / "stage"
        self.games = self.stage / "plugins" / "basic_games" / "games"
        write(self.stage / "plugins" / "basic_games" / "__init__.py", "")
        write(self.stage / "plugins" / "basic_games" / "basic_game.py", BASIC_GAME)
        write(self.games / "__init__.py", "")
        write(self.stage / "dlls" / "keep.txt", "")
        write(self.stage / "plugins" / "plugin_python" / "libs" / "keep.txt", "")
        FakeStandardPaths.places = {1: "", 2: ""}
        FakeBox.critical = staticmethod(lambda *args, **kwargs: (_ for _ in ()).throw(AssertionError("not replaced")))
        qtcore = types.ModuleType("PyQt6.QtCore")
        qtcore.QStandardPaths = FakeStandardPaths
        qtwidgets = types.ModuleType("PyQt6.QtWidgets")
        qtwidgets.QApplication = type("QApplication", (), {"__init__": lambda self, args: None})
        qtwidgets.QMessageBox = FakeBox
        pyqt = types.ModuleType("PyQt6")
        pyqt.QtCore, pyqt.QtWidgets = qtcore, qtwidgets
        fakes = {"PyQt6": pyqt, "PyQt6.QtCore": qtcore, "PyQt6.QtWidgets": qtwidgets, "mobase": types.ModuleType("mobase")}
        patches = [mock.patch.dict(sys.modules, fakes), mock.patch.object(sys, "path", list(sys.path)),
                   mock.patch.object(sys, "dont_write_bytecode", sys.dont_write_bytecode),
                   mock.patch.dict(os.environ, {"USERPROFILE": str(self.root / "profile"), "LOCALAPPDATA": "",
                                                "APPDATA": "", "HOME": ""}),
                   mock.patch.object(builtins, "mobase", None, create=True)]
        for patch in patches:
            patch.start()
            self.addCleanup(patch.stop)
        self.addCleanup(self.forget_stage_modules)

    @staticmethod
    def forget_stage_modules():
        for name in [n for n in sys.modules if n == "basic_games" or n.startswith("basic_games.")]:
            del sys.modules[name]

    def run_manifest(self):
        self.forget_stage_modules()
        importlib.invalidate_caches()
        result, out, err = run_main(manifest_script, [str(self.stage)])
        path = self.games / "manifest.json"
        return result, out, (json.loads(path.read_text(encoding="utf-8")) if path.exists() else None)

    def game(self, name, body, header="from basic_games.basic_game import BasicGame\n"):
        write(self.games / name, header + textwrap.dedent(body))

    def test_describes_the_games_and_the_tools(self):
        docs = self.root / "Docs"
        FakeStandardPaths.places = {1: str(docs), 2: str(self.root / "Home")}
        self.game("game_one.py", f'''
            from pathlib import Path
            from PyQt6.QtWidgets import QMessageBox
            QMessageBox.critical(None, "Title", "Body")

            class One(BasicGame):
                GameName = "One"
                GameBinary = Path(r"{docs}") / "My Games" / "one.exe"
                GameDataPath = r"{self.root / 'Home'}\\AppData"
                Extra = [[1, None], ("a", True), r"{self.root / 'Docs2'}"]
                DescriptionContext = "context"
                ManifestInitProbe = "game_one:probe"

                def custom(self): pass
                def _private(self): pass
        ''')
        self.game("game_two.py", '''
            class Two(BasicGame):
                GameName = "Two"
                DescriptionContext = 5
                def keep(self): pass
            class NotAGame: pass
            Alias = BasicGame
        ''')
        self.game("game_tools.py", "class Tools(BasicGame):\n    GameName = 'Tools'\n")
        write(self.games / "tools" / "plugins" / "__init__.py", "")
        write(self.games / "orphan" / "plugins" / "__init__.py", "")
        result, out, manifest = self.run_manifest()
        self.assertEqual(result, 0, out)
        self.assertIn("manifest: 3 modules, 3 games, 1 tool folders", out)
        self.assertIn("Title", out)  # the replaced message box prints
        one = manifest["modules"]["game_one.py"]["classes"][0]
        self.assertEqual(one["class"], "One")
        attributes = one["attributes"]
        self.assertEqual(attributes["GameBinary"], "%DOCUMENTS%/My Games/one.exe")
        self.assertEqual(attributes["GameDataPath"], "%USERPROFILE%/AppData")
        self.assertEqual(attributes["Extra"][0], [1, None])
        self.assertEqual(attributes["Extra"][1], ["a", True])
        self.assertEqual(attributes["Extra"][2], str(self.root / "Docs2"))  # a folder that only shares the prefix
        self.assertEqual(attributes["DescriptionContext"], "context")
        self.assertNotIn("Absent", attributes)
        self.assertEqual(one["answers"]["name"], "One plugin")
        self.assertEqual(one["answers"]["validShortNames"], ["a", "b"])
        self.assertEqual(one["version"], "1.0.0")
        self.assertEqual(one["settings"], [["key", "text", "%DOCUMENTS%/My Games/one.exe"]])
        self.assertEqual(one["overrides"], ["custom"])
        self.assertEqual(one["init_probe"], "game_one:probe")
        two = manifest["modules"]["game_two.py"]["classes"][0]
        self.assertNotIn("DescriptionContext", two["attributes"])
        self.assertEqual(two["overrides"], ["keep"])
        self.assertNotIn("init_probe", two)
        self.assertEqual(manifest["tools"], {"tools": ["Tools"]})
        digest = hashlib.sha256((self.games / "game_two.py").read_bytes()).hexdigest()
        self.assertEqual(manifest["modules"]["game_two.py"]["sha256"], digest)
        self.assertEqual(manifest["format"], 1)
        self.assertEqual(os.environ["QT_PLUGIN_PATH"], str(self.stage.resolve()))

    def test_a_module_that_can_not_be_described_stays_out(self):
        self.game("game_good.py", "class Good(BasicGame):\n    GameName = 'Good'\n")
        self.game("game_import.py", "raise ImportError('no such thing')\n")
        self.game("game_set.py", "class Odd(BasicGame):\n    Extra = {1, 2}\n")
        self.game("game_init.py", '''
            class Broken(BasicGame):
                def __init__(self): raise RuntimeError("no")
            class Fine(BasicGame):
                GameName = "Fine"
        ''')
        result, out, manifest = self.run_manifest()
        self.assertEqual(result, 0, out)
        self.assertEqual(sorted(manifest["modules"]), ["game_good.py", "game_init.py"])
        self.assertEqual([c["class"] for c in manifest["modules"]["game_init.py"]["classes"]], ["Fine"])
        self.assertIn("not in the manifest (imported at every start): game_import.py: ImportError: no such thing", out)
        self.assertIn("game_set.py: TypeError: set can't go in the manifest", out)
        self.assertEqual(manifest["tools"], {})

    def test_a_folder_of_this_machine_in_a_value_stops_the_run(self):
        profile = self.root / "profile"
        self.game("game_local.py", f"class Local(BasicGame):\n    GameBinary = r'{profile}\\\\mods\\\\x.exe'\n")
        result, out, manifest = self.run_manifest()
        self.assertIsInstance(result, SystemExit)
        self.assertIn("Local.GameBinary names a folder of this machine", str(result))
        self.assertIsNone(manifest)

    def test_a_folder_of_this_machine_in_a_list_value_stops_the_run(self):
        profile = self.root / "profile"
        self.game("game_local.py", f"class Local(BasicGame):\n    Extra = [['fine', r'{profile}\\\\x']]\n")
        result, _, _ = self.run_manifest()
        self.assertIsInstance(result, SystemExit)
        self.assertIn("Local.Extra", str(result))

    def test_a_bad_init_probe_stops_the_run(self):
        for probe in ("'no_colon'", "5"):
            with self.subTest(probe):
                self.game("game_probe.py", f"class Probe(BasicGame):\n    ManifestInitProbe = {probe}\n")
                result, _, _ = self.run_manifest()
                self.assertIsInstance(result, SystemExit)
                self.assertIn("must be 'module:function'", str(result))

    def test_run_as_a_script_the_exit_code_is_zero(self):
        self.game("game_good.py", "class Good(BasicGame):\n    GameName = 'Good'\n")
        self.forget_stage_modules()
        importlib.invalidate_caches()
        out = io.StringIO()
        with mock.patch.object(sys, "argv", ["make_basic_games_manifest.py", str(self.stage)]), \
                contextlib.redirect_stdout(out), self.assertRaises(SystemExit) as caught:
            runpy.run_path(str(INSTALLER / "make_basic_games_manifest.py"), run_name="__main__")
        self.assertEqual(caught.exception.code, 0)
        self.assertIn("manifest: 1 modules, 1 games", out.getvalue())


class RunAsScripts(TempCase):
    """The scripts' own entry points: main()'s result becomes the exit code."""

    def run_script(self, name, argv):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(sys, "argv", [name] + argv), contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(err), self.assertRaises(SystemExit) as caught:
            runpy.run_path(str(INSTALLER / name), run_name="__main__")
        return caught.exception.code, out.getvalue(), err.getvalue()

    def test_compile_python_plugins(self):
        code, _, err = self.run_script("compile_python_plugins.py", [str(self.root), "00000000"])
        self.assertEqual(code, 2)
        self.assertIn("not the bundled", err)

    def test_build_python_runtime_overlay(self):
        code, _, err = self.run_script("build_python_runtime_overlay.py", [])
        self.assertEqual(code, 2)
        self.assertIn("--python-source", err)


if __name__ == "__main__":
    unittest.main()
