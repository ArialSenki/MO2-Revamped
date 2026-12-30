# MO2 Revamped

[English](README.md) · [Español](README.es.md)

Manage mods for several games from one installation. Try a new load order in a separate profile, compare file conflicts and launch the game with the mods you choose.

**[Windows x64 · 2.0.2 stable](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.2)** · **[Linux x86-64 · 1.0.0 RC.1 preview](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)** · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files) · [Get help](#help)

## Which version should I use?

| Platform | Download | When to use it |
| --- | --- | --- |
| Windows x64 | **[2.0.2 stable](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.2)** · [What's new](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/docs/Windows-2.0.2.md) | New installations and updates from Windows 2.0.1, 2.0.0 or a release candidate. |
| Linux x86-64 | **[1.0.0 RC.1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)** · [Linux guide](https://github.com/ArialSenki/MO2-Revamped/blob/linux-v1.0.0-rc.1/docs/user-guide/linux-wine-proton.md) | Release candidate for testing with native Steam and Proton Experimental. Choose the Linux file under Main files on Nexus. |
| Windows x64 | [2.0.1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1) · [2.0.0](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [RC.7](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) · [Earlier builds](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/HISTORY.md) | If you need a specific older version. Back up your data first. |

### What's new in Windows 2.0.2

You can now use Nexus categories without signing in, even on first launch. I recommend updating for the fixes to setup, downloads and mod installation.

- Find the right category for your game with [1,066 built-in entries across 67 catalogues](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/docs/nexus-categories.md). Existing profiles keep custom categories. If an archive has no category information, you can still assign one by hand.
- **Elden Ring and Nightreign** start with mod DLL loading off. If you use DLL mods, enable `load_native_dlls` under **Settings → Plugins** in the game plugin, review each file and launch again.
- Reforged asks again if Gideon or its dependencies change. OMOD uses local images, and MO2 asks before running a C# FOMOD script or using the optional WinRAR fallback.
- MO2 accounts for active downloads when checking free space and checks Wabbajack redirects. If a download needs your browser, follow the manual prompt.

[Full changelog](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/CHANGELOG.md) · [Installation and recovery](docs/user-guide/installing-and-updating.md) · [Test results](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/docs/RELEASE-AUDIT.md) · [Previous Windows release](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1)

## Games

The standard installation works across the games supported by MO2. The examples below show where Revamped adds its own tools. [See the game guide](docs/user-guide/games.md) for plugin settings, supported editions and common problems.

| Game or series | What you can do |
| --- | --- |
| [Skyrim, Fallout, Starfield and other Bethesda games](docs/user-guide/games.md#bethesda-games) | Manage plugin order, check script extender versions and keep root files in mods. |
| [Baldur’s Gate 3](docs/user-guide/games.md#baldurs-gate-3) | Order packages by dependency, inspect PAK conflicts and track mods installed through mod.io. |
| [Cyberpunk 2077](docs/user-guide/games.md#cyberpunk-2077) | Check archive conflicts, manage REDmods and run through the virtual file system. |
| [The Witcher 3](docs/user-guide/games.md#the-witcher-3) | Manage mods and DLC and check for script conflicts. |
| [Stardew Valley](docs/user-guide/games.md#stardew-valley) and [Valheim](docs/user-guide/games.md#valheim) | Set up mods for SMAPI or BepInEx and check what the game needs. |
| [Elden Ring and Nightreign](docs/user-guide/games.md#elden-ring-and-nightreign) | Set DLL order and keep separate saves per profile for offline play. |

For a dedicated Elden Ring or Nightreign setup, open **Manage instances** and choose **Isolated copy**. For other games, create a standard instance. [How instances work](docs/user-guide/instances.md)

You can also install [Nexus Collections and Wabbajack lists](docs/user-guide/collections-and-wabbajack.md), open an existing Nolvus installation, and choose a Light, Dark or OLED Black theme. The interface supports 18 languages.

## Install

### Windows

1. Back up your profiles, mods, downloads and saves. Close MO2. For a new game, start it once from its usual launcher.
2. On GitHub, download `MO2-Revamped-Setup-2.0.2.exe` and `SHA256SUMS.txt` under **Assets**. On Nexus, use **Manual download** and extract the ZIP first.
3. Check the SHA-256, then run Setup. The installer is unsigned and needs administrator permission. Select **Update MO2 Revamped** and your existing folder, or **Install MO2 Revamped** for a new installation.
4. Start MO2 normally. Create or select your game instance. For Nexus downloads, choose **Settings → Nexus → Enter API key manually**. Keep the key private. To open Nexus links in this installation, select **Register MO2 for Nexus download links**.
5. Enable your mods, select the game or its required launcher and press **Run**.

To go back, open Setup and choose **Restore previous backup** before your next update. This restores program files. Keep your own backups of mods, profiles and saves. [Recovery guide](docs/user-guide/installing-and-updating.md)

**Coming from the original Mod Organizer 2?** Install Revamped in a separate folder. **Copy data** creates a portable copy. Check for shared folders before editing anything. Use **Update** only for an existing Revamped installation.

### Windows requirements

Windows 10 version 1809 or later, or Windows 11, on x64. Check the [game guide](docs/user-guide/games.md) for supported store editions. Microsoft Store and Game Pass editions are unsupported.

The full installation needs both Visual C++ runtimes, [x64](https://aka.ms/vc14/vc_redist.x64.exe) and [x86](https://aka.ms/vc14/vc_redist.x86.exe). The isolated edition needs x64 only. Python, Qt, LOOT and 7-Zip are included. A Nexus Mods account is needed for Nexus downloads. Without Premium, confirm each download yourself.

<details>
<summary>Frameworks and tools by game</summary>

Check the requirements of each mod before adding a framework.

| Game | Needs |
| --- | --- |
| Skyrim Special Edition | [SKSE64](https://www.nexusmods.com/skyrimspecialedition/mods/30379), [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444) |
| Fallout 4 | [F4SE](https://www.nexusmods.com/fallout4/mods/42147), [Address Library](https://www.nexusmods.com/fallout4/mods/47327) |
| Fallout: New Vegas | [xNVSE](https://www.nexusmods.com/newvegas/mods/67883) |
| Fallout 3 | [FOSE](https://fose.silverlock.org). Steam's 1.7.0.4 also needs the [Fallout Anniversary Patcher](https://www.nexusmods.com/fallout3/mods/24913) |
| Oblivion | [OBSE](https://obse.silverlock.org) |
| Starfield | [SFSE](https://www.nexusmods.com/starfield/mods/106) |
| Cyberpunk 2077 | [RED4ext](https://www.nexusmods.com/cyberpunk2077/mods/2380), [Cyber Engine Tweaks](https://www.nexusmods.com/cyberpunk2077/mods/107), [redscript](https://www.nexusmods.com/cyberpunk2077/mods/1511), [ArchiveXL](https://www.nexusmods.com/cyberpunk2077/mods/4198), [TweakXL](https://www.nexusmods.com/cyberpunk2077/mods/4197), [Codeware](https://www.nexusmods.com/cyberpunk2077/mods/7780). REDmods need the free REDmod DLC |
| Baldur's Gate 3 | [.NET 8 Runtime (x64)](https://dotnet.microsoft.com/download/dotnet/8.0) for `.pak` mods (MO2 asks before downloading LSLib). [Optional Script Extender](https://github.com/Norbyte/bg3se). BG3 Mod Manager needs the .NET 8 Desktop Runtime |
| The Witcher 3 | [Script Merger](https://www.nexusmods.com/witcher3/mods/484) when mods change the same script |
| Stardew Valley | [SMAPI](https://smapi.io), installed into the game folder with its own installer |
| Valheim | [BepInExPack_Valheim](https://thunderstore.io/c/valheim/p/denikson/BepInExPack_Valheim/), installed as a mod |
| Elden Ring, Nightreign | Use offline play. Check each mod for additional dependencies |

</details>

### Linux · 1.0.0 RC.1

Linux has its own installer and update channel. Back up your profiles, mods, downloads and saves. Extract the archive and run **Instalar MO2 Revamped** without sudo. If you installed [Dev Preview 1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6) with the managed installer, choose **Update**. [Requirements, installation and rollback](https://github.com/ArialSenki/MO2-Revamped/blob/linux-v1.0.0-rc.1/docs/user-guide/linux-wine-proton.md)

## Help

[User guide](docs/user-guide/README.md) · [Troubleshooting](docs/user-guide/troubleshooting.md) · [Known reports by version](docs/KNOWN-ISSUES.md) · [Report a problem](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose)

Include the **Revamped version**, game and edition, operating system, installation type and steps to reproduce the problem. If you saw it with several files from the same mod page, include their public file names and whether **Install without asking** was on. Review logs before sharing. Leave out personal paths, API keys, private links, saves and memory dumps.

## Source

The [2.0.2 tag](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2) contains the source for this Windows release. See the [release history](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/HISTORY.md) for older versions.

| Path | Contents |
| --- | --- |
| [source/modorganizer](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/modorganizer) | Application and UI |
| [source/revamped](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/revamped) | Game plugins, installer, themes, translations and tests |
| [source/mo2-python-plugins](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/mo2-python-plugins) | Python plugins |
| [source/upstream](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/upstream) | Libraries and upstream plugin sources |
| [source/usvfs](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/usvfs) and [source/nxmhandler](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.2/source/nxmhandler) | Virtual file system and Nexus link handler |

[Build 2.0.2](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.2/docs/BUILDING.md) · [Build Windows RC.7](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.7/docs/BUILDING.md) · [Build RC.6](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.6/docs/BUILDING.md) · [Upstream sources](docs/UPSTREAMS.md) · [Release checklist](docs/RELEASING.md) · [Contributing](CONTRIBUTING.md)

## Credits and license

MO2 Revamped is maintained by **ArialSenki** and builds on the work of the Mod Organizer 2 team and its contributors. This project is independent of the Mod Organizer 2 team, Nexus Mods, Wabbajack, Nolvus and the game publishers.

Mod Organizer 2 is distributed under GPL-3.0-or-later. USVFS and the bundled dependencies keep their own licenses. See [LICENSE](LICENSE), [third-party notices](THIRD-PARTY-NOTICES.md) and [component licenses](licenses).
