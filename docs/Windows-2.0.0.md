# MO2 Revamped 2.0.0 for Windows

[Español](Windows-2.0.0.es.md)

If you use several instances, you can now start two at once without losing your Nexus link settings. Collection links reach the handler for the right game, and your custom launch arguments stay in place.

## What changed since RC.7

- If you pause a collection or skip a mod just before its installation starts, MO2 respects that choice. Refresh the list to retry missing thumbnails.
- FOMOD now reads ZIPs that mix uppercase and lowercase in folder names and releases the page conditions when you close the installer.
- When you cancel a download, hiding the row immediately no longer leaves a partial file behind. Pausing keeps the partial file so you can resume.
- The installer keeps your choice for Nexus links during confirmation. Updates with a valid inventory leave your own PyQt type files in place. If an incompatible library you added or edited has to be removed, check the backup before restoring or the preserved-edits folder after a second update or a keep-data uninstall.
- If the mod list changes while you choose a file, name or color, MO2 asks you to select the destination again when it can no longer identify the original row. Merging or replacing a mod in a batch keeps the next new mod in the requested position.
- Collection links now distinguish a specific revision from the latest one. Invalid revision numbers are rejected. In offline mode, the collection window skips requests for page details and thumbnails.
- In **Settings > Appearance > Toolbar and panels**, turn on **All mods** to install mods, check for updates or assign categories. Turn on **Add to list** to insert a mod or separator at the selected row. Sort by priority and select one mod or separator. Both menus start hidden.
- If you correct the game in a Nexus collection link, the open window checks the new link even when the collection and revision stay the same.
- Downloading a file again keeps the original entry visible, even if the list refreshes while you decide.
- Refreshing picks up collections that were temporarily locked. Matching timestamps no longer make downloads switch groups.
- The setup language now updates the release notes button and the screen reader label for the language menu.

## Install or update

Use Windows 10 version 1809 or later, or Windows 11, on x64. Check `MO2-Revamped-Setup-2.0.0.exe` against `SHA256SUMS.txt`. The installer is unsigned and needs administrator permission. Run MO2 normally afterwards.

Back up profiles, mods, downloads and saves. Close MO2, choose **Update MO2 Revamped** and select its current folder. For a new installation, choose **Install MO2 Revamped**. To keep Elden Ring or Nightreign separate, create an **Isolated copy** in MO2.

To go back, select **Restore previous backup** before your next update. If a file is locked, close the program using it and retry. Keep any backup marked for manual review until you have checked your local changes.

[Installation and recovery guide](user-guide/installing-and-updating.md) · [Previous release notes](GITHUB-RELEASE-2.0.0-rc.7.md)
