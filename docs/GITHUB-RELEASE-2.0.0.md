**Unstable development pre-release for Windows 10 and 11 x64.** Please test with a separate installation and a disposable profile. Back up profiles, saves, downloads and mods before starting. Keep your everyday setup on its current release.

## What to try

- Install a script extender such as SKSE as a mod and switch between test profiles.
- Check game files for changes and try the optional game-folder deployment for Cyberpunk 2077 on a test copy.
- Test the installer in your language. This build includes changes to Windows registry permissions, migration from previous installations, backup verification and handling of Nexus links.

## Download

Download `MO2-Revamped-Setup-2.0.0-dev.1.exe` and compare its SHA-256 with `SHA256SUMS.txt`. The installer is unsigned. Windows may show a SmartScreen warning or request administrator approval. Close MO2 and use **Install MO2 Revamped** in a separate folder. Keep test data separate too.

## Updates and recovery

The development update channel includes this build. You can choose your channel in Settings > General > Updates. To test **Update** use a backed-up test installation. **Restore** requires a verified backup. Legacy installations may need a fresh update to create one. Use the uninstaller to remove the test build. Keep your independent backups until you have verified your data.

## Testing and limitations

Both Windows payloads passed file integrity and startup checks. Testing used isolated environments. Real game sessions, large mod lists and every possible upgrade path still need testing. Please [report issues](https://github.com/ArialSenki/MO2-Revamped/issues) with your game, Windows version, previous MO2 version, steps, expected result and actual result. Remove personal paths, API keys and private links from logs.

## Help test Linux support

Linux support is planned for a future update after further testing. Volunteers for Wine, Steam, Proton and Steam Deck are welcome. Tell us your distribution, GPU, drivers, runtime version and games you can test in [GitHub Issues](https://github.com/ArialSenki/MO2-Revamped/issues).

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
