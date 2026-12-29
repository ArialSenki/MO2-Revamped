#!/usr/bin/env python3
"""Create import definitions and Ninja rules for a fresh Linux UI build."""

import argparse
import hashlib
import shutil
from pathlib import Path
import zipfile

import pefile


PAYLOAD_SHA256 = "b6cab4e6da23a16da15f2502a326a82dd9f836717314e436767e4ed52f2a2ccc"
IMPORTS = ("uibase.dll", "dlls/archive.dll", "usvfs_x64.dll", "dlls/liblz4.dll")
BOOST = Path("boost_1_85_0/libs")
COMPONENTS = (
    "program_options/src/*.cpp", "thread/src/future.cpp",
    "thread/src/win32/thread*.cpp", "thread/src/win32/tss_pe.cpp",
    "chrono/src/*.cpp", "atomic/src/*.cpp",
)
RULES = """rule cc
  command = cl /nologo /w /MD /O1 /EHsc /std:c++20 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DBOOST_ALL_NO_LIB /DBOOST_THREAD_BUILD_LIB /Iboost_1_85_0 /c $in /Fo$out
rule lib
  command = lib /nologo /out:$out $in
rule import
  command = lib /nologo /machine:x64 /def:$in /out:$out"""


def prepare(payload):
    sha256 = hashlib.sha256()
    with payload.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha256.update(chunk)
    if sha256.hexdigest() != PAYLOAD_SHA256:
        raise ValueError("Expected the extracted Windows 2.0.0 payload")
    Path("libs").mkdir(exist_ok=True)
    Path("obj").mkdir(exist_ok=True)
    ninja = [RULES]
    with zipfile.ZipFile(payload) as archive:
        # Run the SDK compiler beside the same ICU and VC runtime shims
        # as the application. Do not write to the SDK or to System32.
        tools = Path("qml-tools")
        tools.mkdir(exist_ok=True)
        shutil.copyfile("qt/bin/qmlcachegen.exe", tools / "qmlcachegen.exe")
        for member in archive.namelist():
            if member.startswith("vcruntime-wine/") and member.endswith(".dll"):
                (tools / Path(member).name).write_bytes(archive.read(member))
        for member in IMPORTS:
            name = Path(member).stem
            with pefile.PE(data=archive.read(member), fast_load=True) as dll:
                dll.parse_data_directories(
                    directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]]
                )
                exports = [symbol.name.decode("ascii") for symbol in
                           dll.DIRECTORY_ENTRY_EXPORT.symbols if symbol.name]
            Path(f"libs/{name}.def").write_text(
                f"LIBRARY {name}.dll\nEXPORTS\n" + "\n".join(exports) + "\n", encoding="ascii"
            )
            ninja.append(f"build libs/{name}.lib: import libs/{name}.def")

    sources = []
    for pattern in COMPONENTS:
        matches = sorted(BOOST.glob(pattern))
        if not matches:
            raise ValueError(f"No sources found for {BOOST / pattern}")
        sources.extend(matches)
    zlib = sorted(Path("zlib-1.3.1").glob("*.c"))
    if not zlib:
        raise ValueError("Missing zlib-1.3.1 sources")
    objects = []
    for src in sources + zlib:
        obj = f"obj/dep_{src.stem}.obj"
        if obj in objects:
            raise ValueError(f"Object name collision for {src}")
        objects.append(obj)
        ninja.append(f"build {obj}: cc {src}")
    ninja.append("build libs/deps.lib: lib " + " ".join(objects))
    Path("deps.ninja").write_text("\n".join(ninja) + "\n", encoding="ascii")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path)
    prepare(parser.parse_args().payload)
