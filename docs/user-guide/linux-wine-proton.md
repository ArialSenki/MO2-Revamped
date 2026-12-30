# MO2 Revamped 1.0.0-rc.1 for Linux

[Leer en español](es/linux-wine-proton.md) · [User guide](README.md)

The Linux edition has its own installer and updates. It runs the
**Revamped 2.0.0 for Windows** code under Proton Experimental. This is why
**About** can show both versions.

## Install and start MO2

Use x86-64 Linux with glibc 2.34 or later, native Steam, Python 3.9 or later at `/usr/bin/python3`
and at least 2 GiB of free space at the destination. Allow extra space for
Proton, games and mods. For a graphical installer, use GTK 4.6 or later with
PyGObject, or use the simpler Zenity dialogs.

1. Sign in to Steam. Launch a newly installed game once from Steam to create
   its settings. Close the game and MO2. Back up profiles, mods, downloads
   and saves.
2. Check the SHA-256 checksum of the Linux `.tar.gz` archive and extract it.
   Double-click **Instalar MO2 Revamped** as your regular user, without
   `sudo`. If needed, allow execution in the file properties. Extract the
   archive to a location where applications can run.
3. Review the destination and choose **Install**. If prompted, confirm the
   Proton Experimental download in Steam. The installer waits up to 20
   minutes. If it times out, reopen it once Steam finishes.
4. Open **MO2 Revamped (Linux)** from the applications menu. Create an
   [instance](instances.md) for your game, select a profile and use **Run**
   in MO2 to play with the active mods.

A **prefix** is the folder where Proton keeps an application's Windows
environment. MO2 has its own prefix. On a fresh installation, **Prepare Steam
games** creates missing prefixes for Skyrim Special Edition and Fallout New
Vegas if those games are installed. It keeps existing prefixes intact.
If MO2 reports a version mismatch, check the game's compatibility settings
in Steam and launch it with Proton Experimental before trying again.

## Display and Nexus

MO2 includes the Inter typeface for interface text. To change text size,
open [Settings → Appearance → Display](settings.md#display) and restart MO2.
In a narrow pane, scroll the plugin list horizontally to see the other columns.

For `nxm://` links, install `xdg-mime` and open each game's instance.
In [Settings → Nexus](settings.md#nexus), enter your API key and choose
**Register MO2 for Nexus download links**. Manual registration can change
your default handler. If you switch instances or move a game, register
links again from the desired instance.

Under Wine, MO2's built-in browser disables the Chromium sandbox by default.
Use your desktop browser to sign in to Nexus and keep your API key private.

## Update and roll back

New installations use `$XDG_DATA_HOME/mo2-revamped/linux`, normally
`~/.local/share/mo2-revamped/linux`. If that destination does not exist,
the installer recognizes a managed RC.6 installation in
`mo2-revamped/linux-rc6` and updates it in place. The `mo2-revamped/rc6`
test copy and manual installations stay separate. The installer does not
import profiles or credentials from other copies.

Linux update notices link to the Linux package on GitHub. Close MO2,
your games and tools, extract the new package and open **Instalar MO2
Revamped → Update**. If interrupted, reopen the installer before starting
MO2. If a local file conflicts, keep that file and check what changed.

**Restore previous version** brings back the program files saved during
the last update. Your mods, profiles, downloads and saves keep any changes
made since then. Keep `versions.json` and the `versions` folder with the prefix.

## Check the installation

Run these checks in a terminal in the extracted folder.

```bash
./"Instalar MO2 Revamped" --check
./"Instalar MO2 Revamped" --verify
```

The first detects Steam, Proton and games. The second compares program
files against the current installation record. Without a graphical desktop,
run the same file with no options to install. Use `--only-mo2` to skip game
prefixes, `--update` to update or `--rollback` to restore the previous version.
Use `--lang en` or `--lang es` to select a language. `--yes` skips dialogs.

If MO2 won't start, check that the Steam library is mounted and Proton has
finished updating. In the installation folder, check `install.log` and
`pfx/drive_c/MO2 Revamped/logs/startup_diagnostics.log`. Remove personal
paths, keys and private links before [reporting the problem](troubleshooting.md).

## What was tested

Linux tests covered installation and recovery, Skyrim SE and New Vegas
instances, file visibility with mods enabled and simulated Nexus links.
Downloads with a live Nexus account on this build, saving and loading a game,
Steam Flatpak and Gaming Mode on a physical Steam Deck remain unverified.
