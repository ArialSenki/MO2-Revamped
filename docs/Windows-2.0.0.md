# MO2 Revamped 2.0.0 for Windows

[Español](Windows-2.0.0.es.md) · [Download](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

If you manage several games, you can register Nexus links for each one without losing your other settings. You can also choose which mod actions appear on the toolbar.

## Changes since RC.7

### Collections and downloads

- MO2 keeps each game's Nexus link association and launch arguments when several instances register links. Collection links distinguish a specific revision from the latest one. Correcting the game makes MO2 check the link again.
- Pause a collection or skip a mod right up to the start of installation. Refresh the list to retry missing thumbnails or show collections that were temporarily locked. In offline mode, the collection window skips requests for details and thumbnails.
- Pausing keeps the partial download for later. Cancelling removes it even if you immediately hide the row. When you download a file again, the original entry stays visible while you decide what to do. Files with identical timestamps keep their groups after a refresh.

### Installing and organizing mods

- FOMOD recognizes ZIP folders even when their names use inconsistent capitalization. The **Back** button respects hidden steps and prevents files from unshown options being installed. Animated previews work with uppercase `.GIF` extensions. Closing the installer releases the conditions for each page.
- In **Settings → Appearance → Toolbar and panels**, enable **All mods** to install mods, check for updates or assign categories. Enable **Add to list** to insert a mod or separator at the selected row. Sort by priority and select one mod or separator first. Both menus start hidden.
- If the list changes during a file, name or color selection, MO2 asks you to choose again when it can no longer identify the target. When you merge or replace a mod in a batch, the next new mod keeps its requested position.
- Double-clicking a conflict opens the intended entry. Saved filters use the category type and ID, so a change of language or order no longer selects a different category.

### Windows and the interface

- Setup checks the destination before it says it is ready, keeps your Nexus link choice and reports missing Visual C++ components together. If Windows needs a restart, restart before launching MO2.
- Setup explains when a restore is available and warns about unsaved changes before forcing MO2 to close. With a valid installation record, your own PyQt type files stay in place. If Setup replaces a modified library, check the backup and the recovery instructions below.
- Long paths and labels fit better in smaller windows. Focusing a text field keeps its text aligned. Menu marks and separators render more consistently at different scales. Setup respects the Windows animation setting.
- The guide shows another matching topic when you change a search. Spanish menu and search labels are clearer. Review diagnostic files before sharing them.

## What’s next

I’ll follow up with security-focused patches and document each fix in the changelog.

## Install, update or go back

1. Use Windows 10 version 1809 or later, or Windows 11, on x64. Back up profiles, mods, downloads, saves and custom files. Close MO2.
2. On GitHub, download `MO2-Revamped-Setup-2.0.0.exe` and `SHA256SUMS.txt`. On Nexus, use **Manual download** and extract the ZIP. Verify the EXE against the checksum. Setup is unsigned and needs administrator permission.
3. Choose **Update MO2 Revamped** and select the existing folder. For a new installation, choose **Install MO2 Revamped**. Run MO2 normally afterwards.

Setup keeps one automatic rollback point. Before another update, choose **Restore previous backup** to recover the program files. If a file is locked, close the application using it and retry. A rollback does not revert changes to mods, profiles or saves.

Before replacing the backup or uninstalling while keeping data, Setup copies recognized edits it cannot restore in place to `%LOCALAPPDATA%\MO2 Revamped Installer\preserved-edits`. Older records can miss edits. Keep backups marked for manual review until you have checked them.

[Installation and recovery](user-guide/installing-and-updating.md) · [Test coverage](RELEASE-AUDIT.md) · [Previous release](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) · [Report a problem](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose)
