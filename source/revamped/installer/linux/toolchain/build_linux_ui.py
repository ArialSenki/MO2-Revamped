#!/usr/bin/env python3
"""Generate the Ninja build of the two Windows UI binaries used by Proton.

Run on Linux in a dedicated build directory with a prepared SDK. See BUILD.md.
All generated paths are relative to the build drive, not the host user profile.
"""

import argparse
import os
from pathlib import Path
import re
import subprocess


UPSTREAM = Path("source/upstream/modorganizer_super")
MODULES = (
    "Core Gui Widgets Network Concurrent Svg Xml OpenGL OpenGLWidgets Quick "
    "QuickWidgets Qml QmlModels WebEngineCore WebEngineWidgets WebSockets "
    "WebChannel PrintSupport Test"
).split()
INCLUDES = [
    "gen", "qt/include", *("qt/include/Qt" + m for m in MODULES),
    "boost_1_85_0", "spdlog-1.14.1/include", "zlib-1.3.1", "lz4-1.9.4/lib",
    "bs", "dx/include", "source/usvfs/include/usvfs", UPSTREAM / "uibase/src",
    UPSTREAM / "uibase/src/game_features", UPSTREAM / "lootcli/include",
    *(UPSTREAM / name / "src" for name in ("archive", "esptk", "bsatk", "githubpp")),
]
DEFINES = (
    "NDEBUG UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS "
    "BOOST_CONFIG_SUPPRESS_OUTDATED_MESSAGE _SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING "
    "QT_MESSAGELOGCONTEXT QT_NO_DEBUG BOOST_ALL_NO_LIB BOOST_THREAD_USE_LIB"
).split() + ["QT_" + name.upper() + "_LIB" for name in MODULES]
LIBS = [
    "libs/uibase.lib", "libs/deps.lib", "qt/lib/Qt6EntryPoint.lib",
    *("qt/lib/Qt6" + module + ".lib" for module in MODULES),
    *("user32.lib gdi32.lib comdlg32.lib advapi32.lib shell32.lib ole32.lib "
      "oleaut32.lib uuid.lib ws2_32.lib version.lib dwmapi.lib shlwapi.lib crypt32.lib "
      "winmm.lib comctl32.lib dbghelp.lib psapi.lib winspool.lib").split(),
]
ORGANIZER_LIBS = [
    "libs/archive.lib", "libs/usvfs_x64.lib", "libs/liblz4.lib",
    "bs/libbsarch.lib", "bs/libbsarch_OOP.lib", "dx/native/lib/x64/Release/DirectXTex.lib",
    "windowscodecs.lib", "d3d11.lib", "dxgi.lib", "bcrypt.lib",
]
QML_PREFIX = "/qt/qml/MO2Revamped/qml"
RULES = """rule cc
  deps = msvc
  command = cl /showIncludes @$args /c $in /Fo$out $opt
  description = CC $in
rule rc
  command = rc /nologo /I $inc /fo $out $in
rule qml
  command = qml-tools/qmlcachegen.exe --bare --only-bytecode --resource-path $path --resource gen/qml.qrc -o $out $in
  description = QML $in
rule loader
  command = qml-tools/qmlcachegen.exe --resource-name qmlcache_organizer -o $out @$in
rule lk
  command = link /nologo /incremental:no /opt:ref /opt:icf /subsystem:windows /out:$out @$out.rsp $extra
  rspfile = $out.rsp
  rspfile_content = $in $libs
  description = LINK $out"""


def write(path, text):
    path = Path(path)
    if not path.exists() or path.read_bytes() != text.encode():
        path.write_text(text, encoding="utf-8")


def qml_resources(ninja, sources, directory, cache):
    qml = sorted((directory / "qml").glob("*.qml"))
    if not qml:
        raise ValueError("Missing organizer QML sources")
    aliases = "".join(f'<file alias="{item.name}">../{item}</file>' for item in qml)
    write("gen/qml.qrc", f'<RCC><qresource prefix="{QML_PREFIX}">{aliases}</qresource></RCC>')
    if not cache:
        return
    resources = []
    for item in qml:
        output = Path(f"gen/{item.stem}_qml.cpp")
        path = f"{QML_PREFIX}/{item.name}"
        ninja.append(f"build {output}: qml {item} | gen/qml.qrc\n  path = {path}")
        sources.append(output)
        resources.append(path)
    write("gen/qmlcache.rsp", "--resource\ngen/qml.qrc\n" + "\n".join(resources) + "\n")
    loader = Path("gen/organizer_qmlcache_loader.cpp")
    ninja.append(f"build {loader}: loader gen/qmlcache.rsp | gen/qml.qrc")
    sources.append(loader)


def target(ninja, options, name, directory, executable):
    def qt(tool, *args, output):
        # Keep timestamps of unchanged UI files and generated metaobjects.
        path = Path(output)
        previous = (path.stat(), path.read_bytes()) if path.exists() else None
        subprocess.run([options.qt_host / tool, *args, "-o", path], check=True)
        if previous and previous[1] == path.read_bytes():
            st = previous[0]
            os.utime(path, ns=(st.st_atime_ns, st.st_mtime_ns))

    root = Path("source") / directory / "src"
    includes = ["-I" + str(p) for p in (root, *INCLUDES)]
    defines = ["-D" + d for d in DEFINES]
    flags = (
        "/nologo /w /MD /O1 /Gy /Gw /EHsc /std:c++20 /permissive- "
        "/Zc:__cplusplus /Zc:preprocessor /bigobj "
        f'/DGITID=\\"{options.revision}\\" '
    )
    write(name + ".rsp", flags + " ".join(defines + includes))
    sources = sorted(root.rglob("*.cpp"))
    objects = []
    directories = [root]
    resources = sorted(root.rglob("*.qrc"))
    if name == "mo":
        for component in ("githubpp", "bsatk", "esptk"):
            dep = UPSTREAM / component / "src"
            directories.append(dep)
            sources.extend(sorted(dep.glob("*.cpp")))
        write("gen/pch.cpp", '#include "pch.h"\n')
        ninja.append("build obj/mo_pch.obj: cc gen/pch.cpp | mo.rsp\n"
                     "  args = mo.rsp\n  opt = /Ycpch.h /Fpobj/mo.pch")
        objects.append("obj/mo_pch.obj")
        qml_resources(ninja, sources, root, options.qml_cache)
        resources.append(Path("gen/qml.qrc"))

    for form in sorted(root.rglob("*.ui")):
        qt("uic", form, output=f"gen/ui_{form.stem}.h")
    for rc in sorted(root.rglob("*.rc")):
        output = f"obj/{name}_{rc.stem}.res"
        ninja.append(f"build {output}: rc {rc}\n  inc = {root}")
        objects.append(output)
    for resource in resources:
        output = Path(f"gen/qrc_{resource.stem}.cpp")
        qt("rcc", "--name", resource.stem, "--no-compress", resource, output=output)
        sources.append(output)

    mocs, qml_types = [], []
    for folder in directories:
        for header in sorted(folder.rglob("*.h")):
            contents = header.read_text(encoding="utf-8", errors="replace")
            if not re.search(r"\bQ_(OBJECT|GADGET|NAMESPACE)\b", contents):
                continue
            moc = Path(f"gen/moc_{name}_{header.stem}.cpp")
            qt("moc", *includes, *defines, "-D_WIN32", "-D_WIN64", "-D_MSC_VER=1944",
               "--output-json", header, output=moc)
            if "QML_ELEMENT" in contents:
                qml_types.append(str(moc) + ".json")
            mocs.append(moc)
    if qml_types:
        qt("qmltyperegistrar", "--import-name=MO2Revamped", "--major-version=1",
           "--minor-version=0", *qml_types, output="gen/reg.cpp")
        sources.append(Path("gen/reg.cpp"))
    for offset in range(0, len(mocs), 8):
        output = Path(f"gen/{name}_meta_{offset}.cpp")
        group = [p.name for p in mocs[offset:offset + 8]]
        # QObject subclasses with inline unique_ptr destructors need complete types.
        if {"moc_mo_datatab.cpp", "moc_mo_moapplication.cpp", "moc_mo_modlistview.cpp"} & set(group):
            group = ["organizercore.h", "filetree.h", "filterlist.h"] + group
        write(output, "".join(f'#include "{h}"\n' for h in group))
        sources.append(output)

    for src in sources:
        output = f"obj/{name}_{src.stem}.obj"
        if output in objects:
            output = f"obj/{name}_{src.parent.name}_{src.stem}.obj"
        if output in objects:
            raise ValueError(f"Object name collision for {src}")
        objects.append(output)
        pch = name == "mo" and UPSTREAM not in src.parents
        deps = f"{name}.rsp" + (" obj/mo_pch.obj" if pch else "")
        ninja.append(f"build {output}: cc {src} | {deps}\n  args = {name}.rsp")
        if pch:
            ninja.append("  opt = /Yupch.h /FIpch.h /Fpobj/mo.pch")

    libs = LIBS + (ORGANIZER_LIBS if name == "mo" else [])
    prerequisites = [lib for lib in libs if "/" in lib]
    extra = "/manifest:embed"
    if name == "mo":
        manifest = root / "app.manifest"
        prerequisites.append(str(manifest))
        extra += f" /manifestinput:{manifest}"
    ninja.append(f"build out/{executable}: lk " + " ".join(objects) + " | " + " ".join(prerequisites))
    ninja.append("  libs = " + " ".join(libs))
    ninja.append("  extra = " + extra)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qt-host", type=Path, default=Path("/usr/lib/qt6"))
    parser.add_argument("--revision", required=True, help="Short commit ID plus optional Linux suffix")
    parser.add_argument("--qml-cache", action="store_true", help="Precompile with Windows Qt qmlcachegen")
    options = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9._-]{1,64}", options.revision):
        parser.error("Invalid revision")
    if not Path("source/modorganizer/src/pch.h").is_file() or not Path("qt/include").is_dir():
        parser.error("Run from the prepared SDK build directory")
    for folder in ("gen", "obj", "out"):
        Path(folder).mkdir(exist_ok=True)
    ninja = [RULES]
    target(ninja, options, "nx", "nxmhandler", "nxmhandler.exe")
    target(ninja, options, "mo", "modorganizer", "ModOrganizer.exe")
    write("cross.ninja", "\n".join(ninja) + "\n")


if __name__ == "__main__":
    main()
