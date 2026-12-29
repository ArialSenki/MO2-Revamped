# Installing and updating MO2 Revamped on Windows

[Leer en español](es/instalar-y-actualizar.md) · [Instances](instances.md) · [Linux installer](linux-wine-proton.md)

Use Windows 10 version 1809 or later, or Windows 11, on x64. Windows asks for
administrator permission when you install, update or uninstall. Start MO2
normally to manage your mods.

## Before you start

1. Download the installer from [GitHub](https://github.com/ArialSenki/MO2-Revamped/releases)
   or [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files).
   Use **Manual download** on Nexus and extract the ZIP first.
2. Setup for 2.0.0 is unsigned. Compare the SHA-256 of
   `MO2-Revamped-Setup-2.0.0.exe` with its entry in `SHA256SUMS.txt` for the
   same version. Stop if the values differ.
3. Back up profiles, mods, downloads, saves and custom files separately.
   Close MO2, games and tools that use the installation.

Choose one of 18 languages from the top-right menu. MO2 uses your selection
on first launch if you have no saved preference. Updates keep your language.

## What the setup can do

Run the same setup again for any of these:

| Choice | What it does |
| --- | --- |
| **Install MO2 Revamped** | A new installation. The default folder is `C:\MO2 Revamped`. |
| **Update MO2 Revamped** | Replaces the program files of an installation with this version. |
| **Copy data** | Copies an existing MO2 setup's data into a new portable one. |
| **Restore previous backup** | Brings back the version saved by the last update. |
| **Uninstall MO2 Revamped** | Removes an installation. |

For a separate copy of **Elden Ring** or **Nightreign**, install MO2 first.
In MO2, open **Manage instances…**, create an instance and choose
**Isolated copy**. Pick the game and its installed folder. See
[Isolated instances](instances.md#isolated-instances) for where your data goes.
For unattended setup, use `/S /isolated` with `/dir` pointing to a dedicated
folder.

### Where to install

Use a folder you can write to, such as the default `C:\MO2 Revamped`. The setup
warns if you choose Program Files, where Windows protects the files and MO2
can run into permission problems.

### Options when it finishes

- Setup offers to open MO2 and create a Start menu shortcut by default.
  The desktop shortcut and automatic closing of Setup are optional.
- **Open Nexus links (nxm://) with this MO2** directs **Mod manager download**
  buttons to this installation. If another program already handles them, Setup
  shows which program and leaves the box clear. You can also register MO2
  later in [Settings → Nexus](settings.md#nexus).
- If files are in use, close the applications listed and try again.
  Forcing MO2 to close can lose unsaved changes.

### Visual C++ runtime

The full edition needs both **x64 and x86** Microsoft Visual C++ runtimes,
version **14.44 or later**, even on 64-bit Windows. The isolated edition for
Elden Ring and Nightreign needs **x64** only.

If a runtime is missing or outdated, Setup tries to download and run the
signed Microsoft installer. If it cannot finish, check the summary and install
the missing runtime ([x64](https://aka.ms/vc14/vc_redist.x64.exe) or
[x86](https://aka.ms/vc14/vc_redist.x86.exe)). Run Setup again. If Windows
asks for a restart, restart before opening MO2.

## Updating

Choose **Update MO2 Revamped** and the installation folder.

- Replaced files are backed up first.
- Profiles, mods and downloads are kept.
- Setup can move obsolete PyQt or OMOD libraries into the backup even
  when the package has no file at that path. Check the update summary.
- Existing shortcuts are kept. Select any missing shortcuts to add them.

The backup is in `%LOCALAPPDATA%\MO2 Revamped Installer\backups`. Setup can
restore only the latest backup. If the inventory is missing or unreadable,
setup leaves any unidentified copies in that folder for you to review.

If the files in an installation without a readable inventory differ from
the new package, the summary shows which backup is kept for manual review.
It can contain local edits and original files from an older release. It may
use several hundred MB. It survives another update, a restore and an
uninstall that keeps user data. Before deleting it, save the files you
want to recover elsewhere and check that it is no longer the active backup.

An update may replace a file you modified or added, such as a third-party
plugin, if the package contains a file at the same path. When the installer
detects the change, the update summary shows a warning and the backup
location. Save your changes elsewhere before choosing **Remove everything**.

The next update replaces that backup. Uninstalling while keeping your
data also removes it. Before either operation, the setup saves any known
edits it won't restore in place. You can find them under
`%LOCALAPPDATA%\MO2 Revamped Installer\preserved-edits`, in a separate
folder for each installation. It keeps one copy per path. If a different
version is already there, setup stops. Move the saved file named in the
warning somewhere safe and try again. Older installation records may lack
the information needed to identify an edit.

Isolated Elden Ring installations, including those from 1.0.1, are updated
the same way.

## Restoring the previous version

**Restore previous backup** puts back the program files saved by the last
update. Your profiles, mods, downloads and files you changed since then are
kept. It is only offered in the setup window, not in silent mode.

If a program is using a file and setup cannot finish restoring it, close
that program and choose **Restore previous backup** again before updating
or uninstalling. The folder may contain files from both versions until the
restore finishes.

## Copying data

**Copy data** copies an existing setup into a new portable folder, by default
`C:\MO2 Revamped\Portable`. You choose what to copy: profiles and saves,
installed mods, downloads, Overwrite, MO2 preferences, and categories and the
Nexus map. The source folder isn't changed.

If you copy preferences but skip installed mods or downloads, the new copy
may still use the original folders. Links to other locations can have the
same effect. Check the paths in the summary. Edits to a shared folder affect
both installations.

## Uninstalling

Choose **Uninstall MO2 Revamped** and check the folder. By default, Setup
removes the program and its shortcuts and keeps your data.

| Installation | To keep your data | If you choose to delete it |
| --- | --- | --- |
| Standard | Leave **Also remove my instances, mods, downloads and settings** unchecked. | Checking it removes global data under `%LOCALAPPDATA%\MO2 Revamped` and instance folders in the installation. It is available only for the last registered standard installation and the same user account. |
| Portable or isolated | Choose **Keep my mods and data**. | **Remove everything…** deletes that copy's data and update backup. It can also delete unrelated files added later if the folder was empty at installation time. |

**Removing a profile deletes saves stored in that profile.** Setup keeps
shared Elden Ring and Nightreign save folders and their backups. Save any
files you need elsewhere before confirming deletion.

Review the summary for retained files. If Setup offers to remove modified
files, check for changes you want to keep first. If you agree to remove
modified program files, Setup first copies them to a dated folder under
`%LOCALAPPDATA%\MO2 Revamped Installer\removed-files`. Look in
`preserved-edits` for edits replaced by updates instead.

## Silent install

The setup has switches for scripted installs:

```text
MO2-Revamped-Setup-<version>.exe /S /dir="C:\MO2 Revamped" [/isolated] [/nodesktop] [/nostartmenu] [/nonxm] [/launch] [/forceclose]
MO2-Revamped-Setup-<version>.exe /S /uninstall /dir="C:\MO2 Revamped" [/keepdata | /removeall [/removeappdata]] [/forceclose]
```

- `/S` can also be written `/quiet`, `/silent` or `/verysilent`; `/D=` works
  like `/dir=`.
- A silent run with an existing installation updates it, and never installs
  an older version over a newer one.
- `/keepdata` is the default for uninstalling. On a standard installation,
  `/removeall` also needs `/removeappdata`. Portable and isolated copies reject
  `/removeappdata`. Use the setup window for restore. Silent mode rejects `/restore`.
- `unins000.exe /S` in the installation folder uninstalls that folder.
- Exit codes: 0 done, 1 failed, 2 wrong command line (nothing was changed).
  Code 3 means the files were installed but Microsoft Visual C++ is missing.
  Install the required runtime and run setup again before starting MO2.

The setup's logs are in `%ProgramFiles%\MO2 Revamped Setup\Installer Logs`, or
`%TEMP%\MO2 Revamped\Installer Logs` when it runs without administrator
rights. The last ten are kept.

## The update notice

MO2 Revamped asks GitHub for new releases at most once a day. When a newer
version is out, a window **MO2 Revamped <version> is out** lists every newer
release with its notes, with these buttons:

- **Open on GitHub** and **Open on Nexus** open the download page. Nothing is
  downloaded or installed by MO2 itself: you update with the setup.
- **Remind me later** asks again on a later start.
- **Skip this version** stops the window for that version; it then only shows
  in the status bar.

Settings > General > **Updates**:

- **Tell me when a new MO2 Revamped version is out** turns the check on or off
  (on by default).
- **Versions to hear about**: **Stable releases**, **Stable and beta**, or
  **Stable, beta and development builds**. By default a beta build hears about
  betas and a stable build only about stable releases.

In offline mode (Settings > Workarounds) there is no check.

## MO2 Revamped and the original MO2

You can install both editions. Revamped stores global instances separately
in `%LOCALAPPDATA%\MO2 Revamped\Instances`. Use **Copy data** to import an
existing setup. Close the other edition before switching.
