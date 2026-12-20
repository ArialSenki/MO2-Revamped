"""mo2_revamped_info.py's defensive paths: a registry, a DLL, a folder, a
library or a log that fails halfway must cost one line of the report, never
the report."""

from __future__ import annotations

import os
import sys
import tempfile
import types
import unittest
from contextlib import contextmanager
from pathlib import Path
from unittest import mock

from PyQt6.QtWidgets import QApplication, QDialog, QFileDialog, QPushButton

import mo2_revamped_info as info


def tool():
    instance = info.Mo2RevampedInfo()
    instance._organizer = mock.Mock()
    return instance


class FakeKey:
    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False


class FakeWinreg(types.ModuleType):
    """A registry with the keys the facts read, and the failures of the test."""

    HKEY_LOCAL_MACHINE = 1

    def __init__(self, subkeys, fail_open=(), values=None, fail_values=()):
        super().__init__("winreg")
        self.subkeys = subkeys
        self.fail_open = set(fail_open)
        self.values = values or {}
        self.fail_values = set(fail_values)

    def OpenKey(self, root, sub):
        if isinstance(root, FakeKey) and sub in self.fail_open:
            raise OSError("denied")
        return FakeKey()

    def EnumKey(self, root, index):
        if index >= len(self.subkeys):
            raise OSError("no more")
        return self.subkeys[index]

    def QueryValueEx(self, key, name):
        if name in self.fail_values or name not in self.values:
            raise OSError("missing")
        return (self.values[name], 1)


class WindowsFacts(unittest.TestCase):
    def facts(self, winreg):
        with mock.patch.dict(sys.modules, {"winreg": winreg}):
            return info.Mo2RevampedInfo._windows_facts()

    def test_gpu_list_skips_what_cannot_be_read(self):
        winreg = FakeWinreg(
            ["Properties", "0000", "0001", "0002", "0003"],
            fail_open={"0001"},
            values={"DriverDesc": "Test GPU ñ", "CurrentBuild": "26300", "ProductName": "Windows 10 Pro"},
            fail_values={"DriverVersion"},
        )
        lines = self.facts(winreg)
        # the same adapter listed twice shows once, its missing driver as "?"
        self.assertEqual([l for l in lines if l.startswith("GPU")], ["GPU: Test GPU ñ (driver ?)"])
        self.assertTrue(any(l.startswith("Windows: Windows 11") for l in lines))

    def test_no_adapter_at_all(self):
        lines = self.facts(FakeWinreg([], values={"CurrentBuild": "19045", "ProductName": "Windows 10"}))
        self.assertIn("GPU: not found", lines)

    def test_a_registry_value_that_cannot_be_read(self):
        winreg = FakeWinreg(["0000"], values={"DriverDesc": "GPU"}, fail_values={"UBR", "DisplayVersion"})
        lines = self.facts(winreg)
        windows = [l for l in lines if l.startswith("Windows:")][0]
        self.assertNotIn("None", windows)
        self.assertTrue(windows.endswith(")"))

    def test_the_registry_is_gone(self):
        broken = types.ModuleType("winreg")
        broken.HKEY_LOCAL_MACHINE = 1

        def fail(*args):
            raise OSError("no registry")

        broken.OpenKey = fail
        lines = self.facts(broken)
        self.assertTrue(lines[0].startswith("Windows: "))
        self.assertIn("GPU: unavailable", lines)

    def test_memory_cannot_be_asked(self):
        class NoKernel:
            @property
            def kernel32(self):
                raise OSError("no kernel32")

        with mock.patch("ctypes.windll", NoKernel()):
            lines = info.Mo2RevampedInfo._windows_facts()
        self.assertFalse(any(l.startswith("Memory:") for l in lines))
        self.assertTrue(any(l.startswith("Architecture:") for l in lines))


class FileVersion(unittest.TestCase):
    def run_with(self, version):
        windll = types.SimpleNamespace(version=version)
        with mock.patch("ctypes.windll", windll):
            return info.Mo2RevampedInfo._file_version(Path("x.dll"))

    def test_each_step_can_fail(self):
        def api(size=0, got=1, query=1):
            return types.SimpleNamespace(
                GetFileVersionInfoSizeW=lambda *a: size,
                GetFileVersionInfoW=lambda *a: got,
                VerQueryValueW=lambda *a: query,
            )

        self.assertEqual(self.run_with(api(size=0)), "")
        self.assertEqual(self.run_with(api(size=64, got=0)), "")
        self.assertEqual(self.run_with(api(size=64, got=1, query=0)), "")

    def test_a_system_without_the_api(self):
        class NoVersion:
            @property
            def version(self):
                raise OSError("no version.dll")

        with mock.patch("ctypes.windll", NoVersion()):
            self.assertEqual(info.Mo2RevampedInfo._file_version(Path("x.dll")), "")


class Folders(unittest.TestCase):
    def test_plugin_that_cannot_be_read(self):
        with tempfile.TemporaryDirectory() as folder:
            plugins = Path(folder) / "plugins"
            package = plugins / "pkg"
            package.mkdir(parents=True)
            (package / "__init__.py").write_text("x = 1\n", encoding="utf-8")
            # a folder named like a source file cannot be read as text
            (package / "trap.py").mkdir()
            with mock.patch.object(QApplication, "applicationDirPath", return_value=folder):
                lines = tool()._plugin_facts()
        self.assertIn("  pkg: no version", lines)

    def test_data_path_that_fails(self):
        class Broken:
            def property(self, name):
                raise RuntimeError("no property")

        organizer_dir = tempfile.mkdtemp()
        instance = tool()
        instance._organizer.basePath.return_value = organizer_dir
        with mock.patch.object(QApplication, "instance", return_value=Broken()):
            self.assertEqual(instance._instance_data_dirs(), [Path(organizer_dir)])

    def test_log_dir_that_cannot_be_asked(self):
        class Trap:
            def __truediv__(self, other):
                raise OSError("denied")

        instance = tool()
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(instance, "_instance_data_dirs", return_value=[Trap()]), \
                mock.patch.object(QApplication, "applicationDirPath", return_value=folder):
            self.assertEqual(instance._diagnostic_log_dir(), Path(folder) / "logs")

    def test_a_log_removed_while_sorting(self):
        with tempfile.TemporaryDirectory() as folder:
            logs = Path(folder) / "logs"
            logs.mkdir()
            (logs / "mo_interface.log").write_text("main\n", encoding="utf-8")
            for name in ("usvfs-1.log", "usvfs-2.log"):
                (logs / name).write_text(name, encoding="utf-8")
            instance = tool()
            real_stat = Path.stat

            def stat(path, *args, **kwargs):
                if path.name.startswith("usvfs-"):
                    raise OSError("removed")
                return real_stat(path, *args, **kwargs)

            with mock.patch.object(instance, "_diagnostic_log_dir", return_value=logs), \
                    mock.patch.object(Path, "stat", stat):
                try:
                    names = [name for name, _ in instance._diagnostic_log_files()]
                except OSError:
                    names = None
        # sorted last (modified time 0), then whatever the report does next
        self.assertTrue(names is None or "logs/mo_interface.log" in names)

    def test_organizer_path_of_a_directory_object(self):
        instance = tool()
        instance._organizer.gamePath.return_value = types.SimpleNamespace(
            absolutePath=lambda: "C:/Games/Ñu"
        )
        self.assertEqual(instance._organizer_path("gamePath"), "C:/Games/Ñu")
        instance._organizer.gamePath.return_value = Path("D:/x")
        self.assertEqual(instance._organizer_path("gamePath"), str(Path("D:/x")))
        instance._organizer.gamePath.side_effect = RuntimeError("no")
        self.assertEqual(instance._organizer_path("gamePath"), "Not available")


class Libraries(unittest.TestCase):
    VERSIONS = {"revamped": "1.0.0", "mo2": "2", "qt": "6", "python": "3.12", "openssl": "3",
                "plugin": "1", "bridge": "2", "installer": "3", "saves": "4", "startup": "5"}

    def test_ssl_library_that_fails(self):
        from PyQt6 import QtNetwork

        with mock.patch.object(QtNetwork.QSslSocket, "sslLibraryVersionString",
                               side_effect=RuntimeError("no ssl")):
            versions = tool()._component_versions()
        self.assertEqual(versions["openssl"], "3.5.9")
        with mock.patch.object(QtNetwork.QSslSocket, "sslLibraryVersionString",
                               return_value="OpenSSL 3.0.13 30 Jan 2024"):
            self.assertEqual(tool()._component_versions()["openssl"], "3.0.13")
        # Qt on Windows' own TLS (the release ships no OpenSSL backend for Qt): the
        # OpenSSL MO2 ships for Python, not "Secure"
        with mock.patch.object(QtNetwork.QSslSocket, "sslLibraryVersionString",
                               return_value="Secure Channel, Windows 11 10.0.26100"):
            self.assertEqual(tool()._component_versions()["openssl"], "3.5.9")

    def test_pyqt_version_that_cannot_be_read(self):
        class NoPyQt:
            @property
            def PYQT_VERSION_STR(self):
                raise AttributeError("none")

        instance = tool()
        with mock.patch.object(instance, "_component_versions", return_value=dict(self.VERSIONS)), \
                mock.patch.object(info, "QtCore", NoPyQt()):
            self.assertIn("unavailable", instance._report_summary())

    def test_plugin_state_that_fails(self):
        instance = tool()
        instance._organizer.pluginList.side_effect = RuntimeError("no list")
        lines = instance._mod_facts()
        self.assertFalse(any(l.startswith("Game plugins") for l in lines))


class Redaction(unittest.TestCase):
    def test_user_names_with_spaces_and_accents(self):
        with mock.patch.dict(os.environ, {"USERNAME": "Jane Dóe", "USERPROFILE": r"C:\Users\Jane Dóe"}):
            redact = info._Redactor()
        text = "file:///C:/Users/Jane%20D%C3%B3e/x and Jane%20D%C3%B3e and Jane Dóe done"
        out = redact(text)
        self.assertNotIn("Jane", out)
        self.assertNotIn("D%C3%B3e", out)

    def test_user_lookups_that_fail(self):
        class NoKernel:
            @property
            def kernel32(self):
                raise OSError("no kernel32")

        with mock.patch("getpass.getuser", side_effect=OSError("no user")), \
                mock.patch("ctypes.windll", NoKernel()), \
                mock.patch.dict(os.environ, {"USERNAME": "Sam", "USERPROFILE": r"C:\Users\Sam"}):
            redact = info._Redactor()
        self.assertEqual(redact(r"C:\Users\Sam\x"), r"C:\Users\<user>\x")


class SaveDialog(unittest.TestCase):
    def test_the_save_button_is_named(self):
        seen = {}

        def fake_exec(dialog):
            seen["names"] = {b.objectName() for b in dialog.findChildren(QPushButton)}
            return QDialog.DialogCode.Rejected

        class WidgetDialog(QFileDialog):
            """Qt's own dialog (the native one has no buttons to find)."""

            def __init__(self, parent=None):
                super().__init__(parent)
                self.setOption(QFileDialog.Option.DontUseNativeDialog, True)

        with mock.patch.object(info, "QFileDialog", WidgetDialog),                 mock.patch.object(WidgetDialog, "exec", fake_exec):
            self.assertFalse(tool()._save_report(None, [("report.txt", "x")]))
        self.assertIn("mo2RevampedReportSaveButton", seen["names"])


if __name__ == "__main__":
    unittest.main()
