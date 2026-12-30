MO2 Revamped 1.0.0 RC.1 is ready for testing on Linux x86-64 with native Steam and Proton Experimental. Users of Linux Dev Preview 1 can update in place if they used the managed installer. Windows users can stay on [2.0.0 stable](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0).

## Download

- [Linux x86-64 release candidate, 210 MiB](https://github.com/ArialSenki/MO2-Revamped/releases/download/linux-v1.0.0-rc.1/MO2-Revamped-Linux-1.0.0-rc.1-x86_64.tar.gz)
- [SHA-256 checksums](https://github.com/ArialSenki/MO2-Revamped/releases/download/linux-v1.0.0-rc.1/SHA256SUMS.txt)

The installer is unsigned. Verify the checksum and back up your profiles, downloads, saves and mods before updating.

## Linux changes since Dev Preview 1

- **Installation and updates** — The native installer finds Steam libraries and can request Proton Experimental. It prepares missing game prefixes for Skyrim Special Edition and Fallout New Vegas. Linux now has its own update channel.
- **Readability** — The editor uses bundled Inter fonts, improved column widths and updated light and dark themes.
- **Categories** — Auto assignment can recover missing Nexus category information from matching download metadata. Selected subcategories such as Overhauls remain visible even if their parent is unchecked.
- **Mod installation** — Collections ask for confirmation before running a C# installer. Some third-party Wabbajack files require a manual browser download. MO2 checks the downloaded file against its expected hash.

## Install or update

Use native Steam, Proton Experimental, glibc 2.34 or later and Python 3.9 or later at `/usr/bin/python3`. Allow at least 2 GiB for MO2 plus space for games, prefixes and mods. GTK 4.6 or later with PyGObject enables the full graphical assistant. Zenity and terminal prompts are also available.

Close MO2 and the games, extract the archive to a local filesystem and run **Instalar MO2 Revamped** without sudo. Choose **Update** for a managed installation. Start **MO2 Revamped (Linux)** from your applications menu. The installer can restore the previous program version after an update. Keep your user data backups.

[Installation and rollback](https://github.com/ArialSenki/MO2-Revamped/blob/linux-v1.0.0-rc.1/docs/user-guide/linux-wine-proton.md) · [Guía en español](https://github.com/ArialSenki/MO2-Revamped/blob/linux-v1.0.0-rc.1/docs/user-guide/es/linux-wine-proton.md)

## What was tested

- **Arch Linux** — Installation and verification of 1,834 files, FOMOD XML installation and mod visibility with both the 32-bit New Vegas and 64-bit Skyrim SE profiles under Proton Experimental.
- **Ubuntu 24.04** — Installer checks, updates and rollback in an isolated userspace with simulated Steam and game prefixes.

## Known limitations

Authenticated Nexus downloads, full gameplay with saving and loading, Flatpak Steam and physical Steam Deck hardware still need testing. An earlier Gamescope test with New Vegas encountered a transient memory error.

[Report a problem](https://github.com/ArialSenki/MO2-Revamped/issues) with your Linux distribution, Proton version, game and steps to reproduce it. Remove account information and private links from logs before sharing them.
