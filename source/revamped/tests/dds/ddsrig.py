r"""The DDS preview's code outside MO2: MO2's mobase and PyQt6, no window shown,
no OpenGL context (the tests replace the texture and the shader classes).

MO2_RUNTIME points to an MO2 Revamped folder (default D:\mo2build\complete-dev).
"""

from __future__ import annotations

import os
import struct
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[4]
RUNTIME = Path(os.environ.get("MO2_RUNTIME", r"D:\mo2build\complete-dev"))
UPSTREAM = REPO / "source/mo2-python-plugins"


def setup() -> None:
    platforms = RUNTIME / "platforms"
    os.environ.setdefault("QT_QPA_PLATFORM_PLUGIN_PATH", str(platforms))
    if (platforms / "qoffscreen.dll").is_file():
        os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
    for folder in (RUNTIME, RUNTIME / "dlls", RUNTIME / "plugins/plugin_python/dlls"):
        if folder.is_dir():
            os.add_dll_directory(str(folder))
    sys.path.insert(0, str(RUNTIME / "plugins/plugin_python/libs"))
    sys.path.insert(0, str(UPSTREAM))
    sys.path.insert(0, str(UPSTREAM / "data"))


DDPF_ALPHAPIXELS, DDPF_ALPHA, DDPF_FOURCC, DDPF_RGB, DDPF_YUV, DDPF_LUMINANCE = (
    0x1, 0x2, 0x4, 0x40, 0x200, 0x20000)
DDSD_BASE = 0x1 | 0x2 | 0x4 | 0x1000
DDSD_MIPMAPCOUNT = 0x20000
CUBEMAP = 0x200
FACES = (0x400, 0x800, 0x1000, 0x2000, 0x4000, 0x8000)


def mask(value: int, size: int = 4) -> bytes:
    return value.to_bytes(size, "little")


def make_dds(width=4, height=4, *, pf_flags=DDPF_FOURCC, fourcc=b"DXT1", bits=0, masks=(0, 0, 0, 0),
             mips=0, caps2=0, dxgi=None, payload=b"", flags=None) -> bytes:
    """A DDS file: the header, the DX10 header when dxgi is given, the payload."""
    if flags is None:
        flags = DDSD_BASE | (DDSD_MIPMAPCOUNT if mips else 0)
    pixel_format = struct.pack("<II4sI4s4s4s4s", 32, pf_flags, fourcc, bits, *(mask(m) for m in masks))
    header = struct.pack("<IIIIIII", 124, flags, height, width, 0, 0, mips) + bytes(44) + pixel_format
    header += struct.pack("<IIIII", 0x1000, caps2, 0, 0, 0)
    data = b"DDS " + header
    if dxgi is not None:
        data += struct.pack("<IIIII", int(dxgi), 3, 0, 1, 0)
    return data + payload
