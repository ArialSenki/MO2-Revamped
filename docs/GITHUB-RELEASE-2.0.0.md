# MO2 Revamped 2.0.0-rc.6 · Windows RC.6 and Linux Dev Preview 1

**Pre-release for testing.** Windows is approaching 2.0.0 stable. Linux is an early development preview. Back up your profiles, mods, downloads and saves before testing. Choose one installer and check its SHA-256 against `SHA256SUMS.txt`.

| Platform | Package | Status |
| --- | --- | --- |
| Windows 10/11 x64 | `MO2-Revamped-Setup-2.0.0-rc.6.exe` | Release candidate |
| Linux x86-64 | `MO2-Revamped-2.0.0-rc.6-Linux-Dev-Preview-1-x86_64.tar.gz` | Dev Preview 1 · experimental |

## Windows

Use a separate test folder. Check setup, update and Restore with backed-up profiles. Report any regressions since RC.5, especially FOMOD installation and Nexus downloads. Native Windows verification of this build is pending.

## Linux Dev Preview 1

Extract the archive and open **Instalar MO2 Revamped**. Use native Steam, Proton Experimental, Python 3.9 or later and Zenity for the graphical installer. The Linux package runs the shared Windows program through Proton. The program and its menu entry still identify the common RC.6 build.

The installer can request Proton from Steam, prepare missing game prefixes and update or roll back managed application files. Keep your own data backups. The preview targets Skyrim Special Edition and Fallout New Vegas on Steam. It includes Wine-specific text and window fixes, compact layouts and Nexus link handling. Check the [Linux guide](../source/revamped/installer/linux/README.md) for supported upgrades.

**Steam Deck and Gaming Mode remain experimental.** Desktop and Gamescope window tests do not establish controller, suspend/resume or signed-in library compatibility. Other distributions, Steam Flatpak and additional game configurations need testing.

[Report an issue](https://github.com/ArialSenki/MO2-Revamped/issues) with your game, platform, previous version and steps to reproduce it. On Linux include the Proton version, desktop, display server, resolution and scale. Remove API keys, signed links and personal paths.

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
