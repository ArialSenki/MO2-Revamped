r"""MO2 Revamped's own Python windows (the BAIN wizard's window, Tester mode)
outside MO2: MO2's mobase and PyQt6, Qt's offscreen platform, no window shown.

MO2_RUNTIME points to an MO2 Revamped folder (default D:\mo2build\complete-dev)
with plugin_python, and antlr4 and chardet in plugins/installer_wizard/lib; the BAIN
wizard's interpreter is the repository's.
"""

from __future__ import annotations

import os
import sys
import types
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
PLUGINS = REPO / "source/revamped/plugins"
UPSTREAM = REPO / "source/mo2-python-plugins"


def setup() -> None:
    platforms = RUNTIME / "platforms"
    os.environ.setdefault("QT_QPA_PLATFORM_PLUGIN_PATH", str(platforms))
    # the runtime ships only qwindows: nothing is ever shown, so the tests
    # use it; offscreen when the runtime has that plugin
    if (platforms / "qoffscreen.dll").is_file():
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    for folder in (RUNTIME, RUNTIME / "dlls", RUNTIME / "plugins/plugin_python/dlls"):
        if folder.is_dir():
            os.add_dll_directory(str(folder))
    sys.path.insert(0, str(RUNTIME / "plugins/plugin_python/libs"))
    sys.path.insert(0, str(RUNTIME / "plugins/installer_wizard/lib"))
    sys.path.insert(0, str(UPSTREAM / "installer_wizard/lib"))
    sys.path.insert(0, str(UPSTREAM / "data"))
    # the tools MO2 loads from the plugins folder itself (FNISTool.py, pyCfg.py)
    sys.path.append(str(UPSTREAM))
    # mo2_revamped_tester and mo2_revamped_info as they are in the repository
    sys.path.insert(0, str(PLUGINS))
    # installer_wizard as MO2 loads it: MO2's files with Revamped's window
    # over them (the package's own __init__ is MO2's plugin entry point)
    package = types.ModuleType("installer_wizard")
    package.__path__ = [str(PLUGINS / "installer_wizard"), str(UPSTREAM / "installer_wizard")]
    sys.modules["installer_wizard"] = package
