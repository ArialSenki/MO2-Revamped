**Windows 10 and 11 (64-bit) · Release candidate for testing**

## Changes since RC.2

- Prefer the bundled FOMOD installer when another copy with the same Qt plugin ID and class is present. Log which copy is skipped. This may help with missing ModuleConfig.xml errors on mixed installations.
- Wait for directory refreshes on normal exit so recent plugin changes can be saved.
- Save pending archive selections before the window closes.

## Testing FOMOD installs

If RC.2 failed to open an installer that worked in beta 21, try the same archive with RC.3 in a separate folder. Start with the bundled plugins. I reproduced a missing XML error with an older copy of the FOMOD installer alongside the current one. Other causes are possible. If the bundled DLL itself has been replaced, install a fresh copy first.

## Download

1. Back up your profiles, saves, mods and downloads. Close MO2.
2. Download `MO2-Revamped-Setup-2.0.0-rc.3.exe` and check its SHA-256 against `SHA256SUMS.txt`. The installer is unsigned, so Windows may show a SmartScreen warning or ask for administrator approval.
3. Choose **Install MO2 Revamped** and select a separate folder. Keep your test files separate from your everyday setup.

For release candidates, choose the beta or development channel in **Settings > General > Updates**.

## How to go back

**Restore** rolls back the program using a verified backup. Older installations may need an update to create one. To remove a separate test installation, run its uninstaller. Keep your own backups of saves and mods, since rolling back MO2 won’t undo changes to them.

## Test coverage and limits

Both Windows editions passed payload integrity and command-line startup checks. Private desktop tests used synthetic profiles and an instrumented installer to check updates and restoration. Please keep backups. Automatic prerequisite installation on clean Windows and real game sessions still need verification.

[Report an issue](https://github.com/ArialSenki/MO2-Revamped/issues) with your game, Windows version, previous MO2 version and exact error. For FOMOD issues, include the mod link, archive version and relevant installer log lines. Remove personal paths and private information first.

## New since 1.0.2

- A Windows 11 style interface in Light, Dark and OLED Black, with your own
  themes and interface size.
- **Nexus collections** and **Wabbajack lists** installed by MO2 itself, and
  Nolvus installations opened in MO2 Revamped.
- Own game plugins for Skyrim, Fallout and the other Bethesda games, Baldur's
  Gate 3, Cyberpunk 2077, The Witcher 3, Stardew Valley, Valheim, Elden Ring and
  Nightreign.
- **Baldur's Gate 3:** mods put in the game's folders for real, mod.io mods with
  update arrows, load order by dependencies and pak conflicts.
- `Root` folders without Root Builder.
- Faster with huge lists, and a faster virtual file system.

## New since beta 21

- **Profile order** is preserved when a mod first appears in another profile. MO2 uses the recorded section when available. For older mods it can use a consistent section from existing profiles. Existing entries keep their priority and enabled state. Mods already at the end stay there until you choose to move them.
- **Reposition legacy mods** lets you check suggested moves together or clear the check marks without losing your manual destinations. You can reset all destinations in the current profile or just the checked ones, then undo the last reset in the open preview.

- **Script extenders as a mod:** the first option when you install one. MO2 puts
  the loader in the game folder for the run and takes it out when the game
  closes. Installing it in the game folder is still there.
- **Put the mods in the game's folders for real** (Settings > Workarounds): on by
  default in Baldur's Gate 3, and new for Cyberpunk 2077, where it is off by
  default. Everything is taken out when the game closes.
- **Tools > Check the game's files…** for games installed with Steam.
- **New Vegas and Tale of Two Wastelands** warn when the game doesn't have the
  4 GB patch.
- **A notice when a mod's paths are too long for Windows**, with what to do.
- **Collections:** Pause stops the mod being unpacked.
- **Categories from A to Z** everywhere.
- **Eleven more complete languages:** Czech, Hungarian, Dutch, Polish, Swedish,
  Turkish, Ukrainian, Simplified and Traditional Chinese, Japanese and Korean.
  They are machine translations; corrections are welcome.

## Fixes

- **Renaming a mod right after switching or moving mods** no longer loses those
  changes.
- **Fallout 3, New Vegas and other 32-bit games** that stopped starting after MO2
  had been run once as administrator start again.
- **Cyberpunk 2077 and Baldur's Gate 3:** the files of the game folder always go
  back to their place, also when an antivirus holds one for a moment.
- **Merging mods, moving a Nolvus instance and Wabbajack installs** that were
  stopped halfway can be finished or undone.
- **BAIN wizards, the INI editor and the extraction with WinRAR** work as they
  should in cases that failed.
- **Elden Ring and Nightreign:** exporting all saves takes every save, whatever
  its extension.

The full list is in `CHANGELOG.md`.

## Known limits

- For Nexus downloads you add your personal API key in Settings > Nexus; signing
  in with the browser waits for Nexus.
- Microsoft Store and Game Pass editions of the games don't work.
- MO2 Revamped and the original Mod Organizer 2 can't run at the same time.
- Version 2.0.0 supports Windows only. Linux support is planned for a future
  update after more testing with Wine, Steam, Proton and Steam Deck.
