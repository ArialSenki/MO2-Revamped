# Building the Linux UI with MSVC under Proton

This recipe rebuilds `ModOrganizer.exe` and `nxmhandler.exe` from the checkout.
The Linux installer supplies Qt, the plug-ins and the rest of the verified
Windows 2.0.0 runtime separately. Keep the two executables together. Do not copy
compiler tools, SDKs, import libraries, debug files or the build prefix into the
Linux package.

## Prepare a separate build directory

Use a native Linux filesystem with executable files and symlinks. Start with
an empty directory outside this repository. The commands below run in that
directory. Provide the following tools and development files there. Directory
names are relative to the build directory.

| Location | Contents |
| --- | --- |
| `tools/VC/Tools/MSVC/14.44.35207` | Visual Studio 2022 C++ tools for x64 with ATL, headers and libraries |
| `tools/Windows Kits/10` | Windows SDK 10.0.26100.0, including rc.exe |
| `ninja.exe` | Ninja 1.12.1 for Windows x64 |
| `qt` | Qt 6.12.0 msvc2022_64 with WebEngine 6.140.0 as in docs/BUILDING.md |
| `boost_1_85_0`, `spdlog-1.14.1`, `zlib-1.3.1`, `lz4-1.9.4` | Upstream source distributions |
| `bs` | libbsarch 0.0.12 release x64, with libbsarch_OOP.lib |
| `dx` | NuGet package directxtex_desktop_win10 2025.10.28.1 extracted with DirectXTex's DDS.h in dx/include |

For reference, the SHA-256 of `bs/libbsarch.dll` is
`7349f8a25564c3e4b2def869d02a1274bd21994cc5cfc1807932454892335f71`.
The SHA-256 of `dx/include/DDS.h` is
`46e2dedcf30128daf1ca7a753c1d03d214e85108f23a427c1b45786f9290e0bd`.

On Linux, use Python 3, pefile 2024.8.26, rsync, Git, Qt host tools 6.12.x
(moc, rcc, uic and qmltyperegistrar) and Proton Experimental. Pass
`--qt-host /path/to/qt/libexec` to build_linux_ui.py if the host tools are
outside /usr/lib/qt6. Qt's Windows qmlcachegen builds the QML bytecode with
the same version of Qt as the released runtime. The original QML sources
also remain embedded.

## Build

Set `repo` to this checkout, `recipe` to the directory containing this guide
and `payload` to the verified Mo2RevampedSetup.payload.zip created by
extract_windows.py. Keep the working directory dedicated to the build.
Use a fresh build directory after changing compiler versions or SDKs.

```bash
set -e
cp "$recipe"/{env,build}.bat .
rsync -rcl --delete "$repo/source/" ./source/
python3 "$recipe/build_linux_deps.py" "$payload"
python3 "$recipe/build_linux_ui.py" --revision "$(git -C "$repo" rev-parse --short=8 HEAD)-linux" --qml-cache
```

The dependency generator checks the Windows payload digest, creates four
import definitions from the matching DLLs and selects the Boost and zlib
sources for the static library. The UI generator includes the checkout's
GitHub++, bsatk and esptk sources and builds separate Qt resources for both
executables.

Run the compiler inside a disposable Proton prefix. Use a private X display
on build servers, for example with xvfb-run. Adjust the Steam or Proton
location for libraries outside the default Steam folder.

```bash
export STEAM_COMPAT_CLIENT_INSTALL_PATH="$HOME/.local/share/Steam"
proton="$STEAM_COMPAT_CLIENT_INSTALL_PATH/steamapps/common/Proton - Experimental/proton"
export STEAM_COMPAT_DATA_PATH="$PWD/build-prefix"
export WINEDLLOVERRIDES='winemenubuilder.exe=d'
mkdir -p "$STEAM_COMPAT_DATA_PATH"
"$proton" getcompatpath "$PWD" >/dev/null
drive="$STEAM_COMPAT_DATA_PATH/pfx/dosdevices/x:"
if [ ! -e "$drive" ]; then ln -s "$PWD" "$drive"; fi
test "$(readlink -f "$drive")" = "$(pwd -P)"
"$proton" runinprefix cmd.exe /c 'X:\build.bat'
sha256sum out/ModOrganizer.exe out/nxmhandler.exe
```

For incremental changes, sync the checkout again, rerun build_linux_ui.py
and rerun build.bat in that prefix. Rerun build_linux_deps.py only when
preparing a new build tree. Rebuild both binaries after changing shared
headers. Validate the package on a clean prefix and an upgraded one before
distributing it. The compiler builds Windows x64 programs that run through
Proton on Linux.
