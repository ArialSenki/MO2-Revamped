# MO2 Revamped 2.0.0-rc.6 — Windows RC.6 · Linux Dev Preview 1 (experimental)

> These are the archived RC.6 notes. For Windows 2.0.0, see the [stable release notes](Windows-2.0.0.md) or [las notas en español](Windows-2.0.0.es.md).

**RC.6 brings MO2 Revamped to Linux through Proton for the first time in the 2.0.0 series.** Linux Dev Preview 1 is experimental. If RC.5 works well on Windows, there’s no need to switch unless you’d like to help test the next release.

## Download

- **Windows 10/11 x64** · [Release Candidate 6 · 264 MB](https://github.com/ArialSenki/MO2-Revamped/releases/download/v2.0.0-rc.6/MO2-Revamped-Setup-2.0.0-rc.6.exe)
- **Linux x86-64** · [Dev Preview 1 · 262 MB](https://github.com/ArialSenki/MO2-Revamped/releases/download/v2.0.0-rc.6/MO2-Revamped-2.0.0-rc.6-Linux-Dev-Preview-1-x86_64.tar.gz)

Choose one package. Both are unsigned and reuse some RC.5 components. [Verify the checksum](https://github.com/ArialSenki/MO2-Revamped/releases/download/v2.0.0-rc.6/SHA256SUMS.txt) and back up your profiles, mods, downloads and saves.

## Windows · RC.5 to RC.6

The Windows installer includes the shared RC.6 build. The new font, networking and window adjustments apply under Wine. Windows keeps its usual display defaults, system TLS and installer permission checks.

For a useful side-by-side test, install RC.6 in a separate folder and try the same FOMOD archive, Nexus download and game launch you use on RC.5. Native Windows validation is still pending.

## Linux · Dev Preview 1

- **Setup** — Detects Steam libraries, requests Proton Experimental if needed and prepares missing game prefixes. Existing prefixes stay in place.
- **Nexus** — Registered browser links can open the matching game instance even when MO2 is closed. Download notifications lose the white border and redundant sign-in message.
- **Interface** — Clearer text, better aligned icons and compact dialogs keep controls accessible at 1280 × 800. Repeated restore and maximize actions now preserve the window size on tested desktops.
- **Games** — Addresses black windowed output in Fallout New Vegas with or without xNVSE. Window placement accounts for the selected resolution and monitor in New Vegas and Skyrim SE.

Extract the archive and open **Instalar MO2 Revamped**. The graphical installer requires native Steam, Python 3.9+ and Zenity. Reopen it to update or return to the previous program build. Mods and profiles keep their latest changes. [Installation and rollback guide](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.6/source/revamped/installer/linux/README.md)

## What was tested

- All 18 Linux installer checks passed. Upgrade and rollback preserved test profiles and a mod added after updating.
- New Vegas completed six restore/maximize cycles at 110% scale and Skyrim SE completed three at 125%. Both main windows opened under Gamescope at 1280 × 800.

## Known limitations

**Steam Deck Gaming Mode remains experimental.** Signed-in library launches, controller navigation and suspend/resume still need hardware testing. Steam Flatpak and other distributions remain unverified.

[Full RC.5 to RC.6 comparison](https://github.com/ArialSenki/MO2-Revamped/compare/v2.0.0-rc.5...v2.0.0-rc.6) · [Report an issue](https://github.com/ArialSenki/MO2-Revamped/issues)

Please include the game, OS, previous version and steps to reproduce. On Linux, add the Proton version and desktop. Remove API keys, signed URLs and personal paths.
