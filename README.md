# MO2 Revamped

> **Review branch · Unreleased** — This branch tests selected fixes for Nexus downloads and notifications against the beta 22 work in progress. [Changes and test results](docs/REVIEW-NEXUS.md) · [Published builds](https://github.com/ArialSenki/MO2-Revamped/blob/main/HISTORY.md)
>
> **Rama de revisión sin publicar como versión.** Los cambios de esta rama todavía no forman parte del instalador de la beta 21. [Resumen en español](docs/REVIEW-NEXUS.md#en-español) · [Guía de la beta publicada](https://github.com/ArialSenki/MO2-Revamped/blob/main/README.es.md)

An unofficial community edition of
[Mod Organizer 2](https://github.com/ModOrganizer2/modorganizer) 2.5.2: the
workflow you know, with a new Windows 11 style interface, new game plugins and
new tools. Maintained by **ArialSenki**.

> Not affiliated with the Mod Organizer 2 team, Nexus Mods, Wabbajack, Nolvus
> or any game's publisher.

## Download

**[v1.1.0-beta.21](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.1.0-beta.21)**
(published beta): `MO2-Revamped-Setup-1.1.0-beta.21.exe` and its
`SHA256SUMS.txt`. Also on
[Nexus Mods](https://www.nexusmods.com/site/mods/2612). Back up your saves and
mods folder.

Last stable release:
[v1.0.2](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v1.0.2).

## What it adds

- **New interface** in Light, Dark and OLED Black, seven languages (English,
  Spanish, German, French, Italian, Brazilian Portuguese, Russian), interface size and
  your own `.qss` themes.
- **Nexus collections** and **Wabbajack lists**, installed by MO2 itself.
- **Nolvus:** open your Nolvus install in MO2 Revamped.
- **Faster with huge lists.**
- **Root folders without Root Builder**, script extender install and version
  checks, and a borderless window for Bethesda games.
- **Baldur's Gate 3:** mods put in the game's folders for real, mod.io mods with
  update arrows, load order by dependencies and pak conflicts.
- **Elden Ring and Nightreign:** mod installer, DLL load order and separate
  saves per profile.
- **A built-in guide** with first steps and a page per game.

## What you need

- Windows 10 or 11, 64-bit.
- Your game from Steam or GOG (Epic also works for Skyrim Special Edition,
  Fallout 3, New Vegas, Cyberpunk 2077 and The Witcher 3), started once from its
  own launcher. Microsoft Store / Game Pass editions don't work.
- Microsoft's [Visual C++ 2015-2022 runtime](https://aka.ms/vc14/vc_redist.x64.exe):
  the setup downloads and installs it if it's missing.
- For collections, Wabbajack lists and Nexus downloads: a Nexus Mods account.
  Without Premium you click each download yourself.

Python, Qt, LOOT and 7-Zip are included. Mod Engine 2, me3, Root Builder and
the Wabbajack app aren't needed.

### What each game needs

The frameworks are only needed if your mods ask for them.

| Game | Needs |
| --- | --- |
| Skyrim Special Edition | [SKSE64](https://www.nexusmods.com/skyrimspecialedition/mods/30379), [Address Library](https://www.nexusmods.com/skyrimspecialedition/mods/32444) |
| Fallout 4 | [F4SE](https://www.nexusmods.com/fallout4/mods/42147), [Address Library](https://www.nexusmods.com/fallout4/mods/47327) |
| Fallout: New Vegas | [xNVSE](https://www.nexusmods.com/newvegas/mods/67883) |
| Fallout 3 | [FOSE](https://fose.silverlock.org); Steam's 1.7.0.4 also needs the [Fallout Anniversary Patcher](https://www.nexusmods.com/fallout3/mods/24913) |
| Oblivion | [OBSE](https://obse.silverlock.org) |
| Starfield | [SFSE](https://www.nexusmods.com/starfield/mods/106) |
| Cyberpunk 2077 | [RED4ext](https://www.nexusmods.com/cyberpunk2077/mods/2380), [Cyber Engine Tweaks](https://www.nexusmods.com/cyberpunk2077/mods/107), [redscript](https://www.nexusmods.com/cyberpunk2077/mods/1511), [ArchiveXL](https://www.nexusmods.com/cyberpunk2077/mods/4198), [TweakXL](https://www.nexusmods.com/cyberpunk2077/mods/4197), [Codeware](https://www.nexusmods.com/cyberpunk2077/mods/7780); REDmods need the free REDmod DLC |
| Baldur's Gate 3 | [.NET 8 Runtime (x64)](https://dotnet.microsoft.com/download/dotnet/8.0) for `.pak` mods (MO2 asks before downloading LSLib). Optional: [Script Extender](https://github.com/Norbyte/bg3se); BG3 Mod Manager needs the .NET 8 Desktop Runtime |
| The Witcher 3 | [Script Merger](https://www.nexusmods.com/witcher3/mods/484) when mods change the same script |
| Stardew Valley | [SMAPI](https://smapi.io), installed into the game folder with its own installer |
| Valheim | [BepInExPack_Valheim](https://thunderstore.io/c/valheim/p/denikson/BepInExPack_Valheim/), installed as a mod |
| Elden Ring, Nightreign | Nothing else. Mods are for offline play |

## Install

1. Run the setup. It isn't digitally signed, so Windows SmartScreen may warn
   you.
2. Choose **Install MO2 Revamped** and a folder you can write to, not Program
   Files.
3. Create an instance for your game. For Nexus downloads, add your API key in
   Settings > Nexus (browser sign-in isn't available yet).
4. Install mods, turn them on and press **Run**. Always start the game from
   MO2.

Run the setup again to update, restore, copy data or uninstall. MO2 Revamped
keeps its global instances in `%LOCALAPPDATA%\MO2 Revamped` and doesn't touch
your original Mod Organizer 2; only one of the two can run at a time.

## Help

- [User guide](docs/user-guide/README.md)
  ([Spanish](docs/user-guide/es/README.md))
- [Changelog](CHANGELOG.md): what changed in each version, with known issues in
  each release's notes.
- Problems: open an [issue](https://github.com/ArialSenki/MO2-Revamped/issues)
  with the version, the steps and the bug-report ZIP (Ctrl+H). Don't attach
  saves or account data.

## Source

| Path | Contents |
| --- | --- |
| `source/modorganizer/` | Mod Organizer 2 application source with Revamped changes |
| `source/revamped/` | Revamped plugins, Elden Ring native bridge, installer, themes and translations |
| `source/mo2-python-plugins/` | Baseline MO2 Python plugins |
| `source/usvfs/` | USVFS v0.5.7.2 source |
| `licenses/` | License texts and component notices |
| `docs/` | Build notes, upstream provenance, release audit and history |

See the [build notes](docs/BUILDING.md), [upstream provenance](docs/UPSTREAMS.md),
[release audit](docs/RELEASE-AUDIT.md) and [releasing](docs/RELEASING.md). The
installer is produced by `source/revamped/installer/Build-Release.ps1`.

## License

Mod Organizer 2 is distributed under GPL-3.0-or-later. USVFS and the bundled
dependencies keep their own licenses. See [`LICENSE`](LICENSE),
[`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md) and [`licenses/`](licenses/).
