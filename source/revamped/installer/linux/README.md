# MO2 Revamped for Linux 1.0.0-rc.1

[Guía en español](../../../../docs/user-guide/es/linux-wine-proton.md) · [English guide](../../../../docs/user-guide/linux-wine-proton.md)

The native x86-64 installer deploys MO2 Revamped 2.0.0 with a Linux-specific build of the editor and Nexus handler. MO2, plugins and Windows games run under Proton Experimental. The Linux package has its own release numbers and checks for GitHub tags starting with `linux-v`.

## Installation

Extract the Linux archive on a filesystem that allows programs to run and open **Instalar MO2 Revamped**. Use native Steam, glibc 2.34 or later, Python 3.9 or later at `/usr/bin/python3` and 2 GiB free before preparing game prefixes. GTK 4.6 with PyGObject enables the full assistant. Zenity and a terminal prompt are fallbacks. Run without sudo.

The desktop entry **MO2 Revamped (Linux)** starts a small Python helper. It checks the active executable and finds Proton again on each launch. It does not replace the browser's Nexus association. Open the game instance to register its links. Use **Settings → Nexus** to change the default handler.

| Option | Effect |
| --- | --- |
| `--check` | Show the destination, native Steam, Proton and detected games without writing files. |
| `--verify` | Compare the installed program files against the active receipt. |
| `--only-mo2` | Skip game prefix preparation during a fresh installation. |
| `--update` | Apply the program files in this bundle to an existing installation. |
| `--rollback` | Exchange the current and previous program files. |
| `--yes` | Skip installer dialogs. Steam can still require download confirmation. |
| `--lang es` or `--lang en` | Choose the initial installer language. A fresh setup passes the choice to the instance wizard. |

## Storage and recovery

New installations use `$XDG_DATA_HOME/mo2-revamped/linux`. Without XDG overrides the parent is `~/.local/share`. If only a managed `linux-rc6` installation exists, it keeps its prefix, desktop ID and marker. Manual installations and the old `rc6` test prefix stay separate.

Close MO2, games and utilities before maintenance. The installer checks the lock and running processes. It stages changed files by hash in `versions`, records a pending operation in `versions.json`, then updates the program. It preserves unrelated files. An update also restores missing package files shared by the two versions, includes a digest check for common DLLs and executables, and leaves edited files intact. Local changes to files that an operation would replace stop that operation. Keep the receipt and store with the prefix. Reopen the installer after an interruption. If a folder is full, make room for the staging and old copies first. A forced shutdown may leave an incomplete file under `.staging`. On the next run the installer removes complete, identifiable temporary copies. A program rollback leaves profiles, mods, downloads, saves and settings at their most recent state. Keep independent backups.

## Build the package

Use the official [Windows 2.0.0 release](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0), the [RC.6 Linux archive](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6) and [Inter 4.1](https://github.com/rsms/inter/releases/tag/v4.1). Check the release hashes. Start with a clean output directory. Set `repo` to an absolute checkout path and run the following in a build workspace containing the three downloads.

```bash
set -eu
linux="$repo/source/revamped/installer/linux"
python3 "$linux/extract_windows.py" MO2-Revamped-Setup-2.0.0.exe resources
python3 "$linux/extract_inter.py" Inter-4.1.zip overrides/fonts/inter
old=MO2-Revamped-2.0.0-rc.6-Linux-Dev-Preview-1-x86_64.tar.gz
echo "02cd8a13b982b4f3bd5dea4f82daa78bf92855f37622ae312882c9d4abb168f4  $old" | sha256sum -c -
tar -xOzf "$old" "Instalar MO2 Revamped" > previous-installer
```

Build both executables in a separate directory following the [MSVC and Proton recipe](toolchain/BUILD.md). Set `build` to its absolute path. Return to this workspace and run the packaging steps.

```bash
cp "$build/out/ModOrganizer.exe" "$build/out/nxmhandler.exe" overrides/
printf '1.0.0-rc.1\n' > overrides/linux-version.txt
cc -Wall -Wextra -Werror -O2 -s -no-pie -Wl,-z,relro,-z,now "$linux/desktop.c" -o stub
python3 -B "$linux/package.py" resources/Mo2RevampedSetup.payload-manifest.json \
  "$repo/source/revamped/branding/MO2-Revamped-icon.png" \
  "Instalar MO2 Revamped" stub overrides previous-installer
./"Instalar MO2 Revamped" --version
./"Instalar MO2 Revamped" --check
```

The build verifies the pinned Windows setup and source ZIP. The Linux installer embeds only the final files, including the two new executables, Wine runtime copies and licensed fonts. It reads legacy manifests from the old installer without running it. Neither Windows Setup nor the old executables are shipped inside the new installer.

## Tests

Run the following before publishing a Linux build. The optional font test takes an absolute path to the overrides directory. Run the Python suite with a private X display for the GTK cases. If bubblewrap is available, set `MO2_TEST_LARGE_DIRECTORY` to a writable directory with over 2 GiB free to test the disk-space checks against a separate 256 MiB mount. Repeat a clean install, upgrade, interrupted update and rollback on disposable copies of both prefixes.

```bash
overrides="$PWD/overrides"
cd "$repo"
python3 -B -m unittest discover -s source/revamped/installer/linux -v
bash source/revamped/tests/qt/check-wine-ui.sh "$overrides"
python3 -B source/revamped/tests/qt/test_linuxnxm.py
python3 -B source/revamped/tests/qt/test_protonprefix.py
```
