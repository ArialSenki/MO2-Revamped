# MO2 Revamped

[English](README.md) · [Español](README.es.md)

**[Windows RC.7 · Under review](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7)** · [Beta 21](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.1.0-beta.21) · **[Linux RC.6 preview](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6)** · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files) · [Release history](HISTORY.md) · [Get help](#help)

MO2 Revamped is an unofficial community edition of [Mod Organizer 2](https://github.com/ModOrganizer2/modorganizer) 2.5.2. Manage several games from one installation and switch profiles to try a new mod list without rebuilding your usual setup.

## Which version should I use?

| Platform | Download | Best for |
| --- | --- | --- |
| Windows x64 | [2.0.0-rc.7 · EXE](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) | **Main download, still under review.** Try it in a separate folder. Windows 10 and real game launches still need testing. |
| Windows x64 | [RC.6](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6) · [1.1.0 beta 21](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.1.0-beta.21) | Previous builds if you want to keep your current setup. |
| Linux x86-64 | [2.0.0-rc.6 · Dev Preview 1 · TAR.GZ](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6) | Experimental testing with Steam and Proton |

Back up your profiles, mods, downloads and saves. Under **Assets**, choose the file for your platform and check it against `SHA256SUMS.txt`. If you selected **Stable** in MO2, you won't see an update notice for RC.7. You can still [download it manually](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7).

### What's new in the test builds

- **Windows RC.7** — Setup warns you when an update replaces a file you edited. You can [restore the previous version](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.7/docs/user-guide/installing-and-updating.md) before the next update. If RC.6 works for you, there's no rush to switch.
- **Linux RC.6** — The installer finds Steam libraries and prepares missing Proton prefixes. Nexus links can open the matching game instance even when MO2 is closed. Compact dialogs fit 1280 × 800 screens.

[What was tested and known limitations](CHANGELOG.md) · [Windows RC.7 source](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.0-rc.7) · [Linux RC.6 source](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.0-rc.6)

## Games

The standard installation works across the games supported by MO2. The examples below show where Revamped adds its own tools. [See the game guide](docs/user-guide/games.md) for plugin settings, supported editions and common problems.

| Game or series | What you can do in beta 21 |
| --- | --- |
| [Skyrim, Fallout, Starfield and other Bethesda games](docs/user-guide/games.md#bethesda-games) | Manage plugin order, check script extender versions and keep root files in mods. |
| [Baldur’s Gate 3](docs/user-guide/games.md#baldurs-gate-3) | Order packages by dependency, inspect PAK conflicts and track mods installed through mod.io. |
| [Cyberpunk 2077](docs/user-guide/games.md#cyberpunk-2077) | Check archive conflicts, manage REDmods and run through the virtual file system. |
| [The Witcher 3](docs/user-guide/games.md#the-witcher-3) | Manage mods and DLC and check for script conflicts. |
| [Stardew Valley](docs/user-guide/games.md#stardew-valley) and [Valheim](docs/user-guide/games.md#valheim) | Set up mods for SMAPI or BepInEx and check what the game needs. |
| [Elden Ring and Nightreign](docs/user-guide/games.md#elden-ring-and-nightreign) | Set DLL order and keep separate saves per profile for offline play. |

The **isolated** setup option is specific to Elden Ring and Nightreign in this beta. For other games, choose **Install MO2 Revamped** and create an instance. [How instances work](docs/user-guide/instances.md)

You can also install [Nexus Collections and Wabbajack lists](docs/user-guide/collections-and-wabbajack.md), open an existing Nolvus installation, and choose a Light, Dark or OLED Black theme. The beta 21 interface is available in English, Spanish, German, French, Italian, Brazilian Portuguese and Russian.

## Install

### Linux · Dev Preview 1

Use native Steam, Python 3.9+ and Zenity. Extract the Linux archive and open **Instalar MO2 Revamped**. The installer can request Proton Experimental if needed. [Installation, updates and rollback](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.6/source/revamped/installer/linux/README.md)

### Windows

1. **Back up your profiles, saves, downloads and mods.** Start your game once from its normal launcher. Select the Windows 10 or 11 x64 setup from the release you chose.
2. Check the installer against its published SHA-256. The installer is unsigned. Choose **Install MO2 Revamped** and a writable folder outside Program Files.
3. Create an instance for your game. For Nexus downloads, go to **Settings → Nexus → Enter API key manually** in beta 21. Keep the key private.
4. Install a mod and enable it in the left pane. Select the game or its required launcher and press **Run** in MO2.

Use the setup again to update, restore or uninstall. Keep separate backups of your saves and mods. Restoring the program does not undo changes made to your game or saves. [RC.7 installation and recovery](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.7/docs/user-guide/installing-and-updating.md) · [Beta 21 guide](docs/user-guide/installing-and-updating.md)

### Windows requirements

Steam and GOG editions are supported depending on the game. Check the [game guide](docs/user-guide/games.md) for Epic editions and other exceptions. Microsoft Store and Game Pass editions are unsupported. For Wine and Proton, read the [beta 21 limitations](docs/user-guide/linux-wine-proton.md).

Setup checks for the [Visual C++ x64 runtime](https://aka.ms/vc14/vc_redist.x64.exe). For 32-bit games, you also need the [x86 runtime](https://aka.ms/vc14/vc_redist.x86.exe). Python, Qt, LOOT and 7-Zip are included. A Nexus Mods account is needed for Nexus downloads. Without Premium, confirm each download yourself.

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

## Help

[User guide](docs/user-guide/README.md) · [Troubleshooting](docs/user-guide/troubleshooting.md) · [Known reports by version](docs/KNOWN-ISSUES.md) · [Report a problem](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose)

Include the **Revamped version**, game and edition, operating system, installation type and steps to reproduce the problem. If you saw it with several files from the same mod page, include their public file names and whether **Install without asking** was on. Review logs before sharing. Leave out personal paths, API keys, private links, saves and memory dumps.

## Source

The `source/` directory on `main` matches [1.1.0-beta.21](https://github.com/ArialSenki/MO2-Revamped/tree/v1.1.0-beta.21). For another build, select the version number in the [release history](HISTORY.md). The tag preserves the files from that build, including any older README text. Use the release row for downloads.

| Path | Contents |
| --- | --- |
| [source/modorganizer](source/modorganizer) | Application and UI |
| [source/revamped](source/revamped) | Game plugins, installer, themes, translations and tests |
| [source/mo2-python-plugins](source/mo2-python-plugins) | Python plugins |
| [source/upstream](source/upstream) | Libraries and upstream plugin sources |
| [source/usvfs](source/usvfs) and [source/nxmhandler](source/nxmhandler) | Virtual file system and Nexus link handler |

[Build beta 21](docs/BUILDING.md) · [Build Windows RC.7](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.7/docs/BUILDING.md) · [Build RC.6](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.6/docs/BUILDING.md) · [Upstream sources](docs/UPSTREAMS.md) · [Release checklist](docs/RELEASING.md) · [Contributing](CONTRIBUTING.md)

## Credits and license

MO2 Revamped is maintained by **ArialSenki** and builds on the work of the Mod Organizer 2 team and its contributors. This project is independent of the Mod Organizer 2 team, Nexus Mods, Wabbajack, Nolvus and the game publishers.

Mod Organizer 2 is distributed under GPL-3.0-or-later. USVFS and the bundled dependencies keep their own licenses. See [LICENSE](LICENSE), [third-party notices](THIRD-PARTY-NOTICES.md) and [component licenses](licenses).
