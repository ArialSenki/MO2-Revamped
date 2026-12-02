"""branding/make_logo.py: renders every image of the logo into a temp folder.
It needs the PyQt6 and Qt of MO2's Python plugin, and a platform plugin that
opens (run it through the hidden desktop, never with QT_QPA_PLATFORM=offscreen
with the runtime's PyQt6).

    py -3.12 -I source/revamped/tests/stability/test_make_logo.py
"""

from __future__ import annotations

import os
import runpy
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

# the runtime of a built MO2 Revamped (as in tests/revamped_ui/harness.py): its Qt and its PyQt6
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
os.environ.setdefault("MO2_QT_BIN", str(RUNTIME / "dlls"))
os.environ.setdefault("MO2_PYQT_LIBS", str(RUNTIME / "plugins" / "plugin_python" / "libs"))
os.environ.setdefault("QT_QPA_PLATFORM_PLUGIN_PATH", str(RUNTIME / "platforms"))
for folder in (RUNTIME, RUNTIME / "plugins" / "plugin_python" / "dlls"):
    if folder.is_dir():
        os.add_dll_directory(str(folder))

SCRIPT = Path(__file__).resolve().parents[2] / "branding" / "make_logo.py"


def png_size(path: Path) -> tuple[int, int]:
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    return struct.unpack(">II", data[16:24])


class MakeLogo(unittest.TestCase):
    def test_writes_the_icon_the_pngs_the_banner_and_the_preview(self):
        with tempfile.TemporaryDirectory(prefix="mo2-logo-test-") as holder:
            out = Path(holder) / "nested" / "images"  # the script makes the folder
            with mock.patch.object(sys, "argv", [str(SCRIPT), str(out)]), \
                    mock.patch.object(sys, "path", list(sys.path)):
                runpy.run_path(str(SCRIPT), run_name="__main__")
            self.assertEqual(png_size(out / "logo-1254.png"), (1254, 1254))
            self.assertEqual(png_size(out / "logo-256.png"), (256, 256))
            self.assertEqual(png_size(out / "banner.png"), (1280, 720))
            self.assertEqual(png_size(out / "preview.png"), (760, 300))
            ico = (out / "logo.ico").read_bytes()
            reserved, kind, count = struct.unpack_from("<HHH", ico, 0)
            self.assertEqual((reserved, kind, count), (0, 1, 7))
            sizes = []
            for index in range(count):
                width, height, _, _, planes, bits, length, offset = struct.unpack_from("<BBBBHHII", ico, 6 + 16 * index)
                self.assertEqual((planes, bits), (1, 32))
                self.assertEqual(width, height)
                sizes.append(256 if width == 0 else width)
                self.assertEqual(ico[offset:offset + 8], b"\x89PNG\r\n\x1a\n")
                self.assertGreater(length, 100)
            self.assertEqual(sizes, [16, 24, 32, 48, 64, 128, 256])


if __name__ == "__main__":
    unittest.main()
