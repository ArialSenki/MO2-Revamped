# MO2 Revamped 2.0.2 for Windows x64

[Español](Windows-2.0.2.es.md) · [Download](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.2) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

You can now use your game’s Nexus categories offline, even on first launch. If you play Elden Ring or Nightreign with DLL mods, check the new approval settings below before starting the game.

## Nexus categories

- **New instances.** MO2 includes [1,066 categories across 67 game catalogues](nexus-categories.md). You can browse and assign your game’s categories without linking an account. When you connect, MO2 can refresh the list for the current game.
- **Existing instances** keep your custom categories, assignments and parent categories. The editor handles duplicate IDs from older lists and keeps your edits pending if it can’t save both category files. You can retry after unlocking the files.
- **Missing categories.** MO2 can fill gaps from saved Nexus metadata without changing manual choices. For example, NGIO NG 2.4.0 Beta 8 for Skyrim SE belongs in **Bug Fixes**. If the details are only in your downloads folder, try **All mods > Auto assign categories**. This command can replace manual choices. For an archive with no metadata, choose the category yourself.

## Permissions and mod installation

- **Elden Ring and Nightreign.** Mod DLL loading is off by default. To use it, enable `load_native_dlls` in the game plugin under **Settings > Plugins**. Review each file, then launch the game again from MO2. Changed DLLs need fresh approval. Turning the setting off clears previous approvals.
- **Elden Ring Reforged.** MO2 now checks Gideon and its dependencies together. You may see a new prompt even if you previously approved the executable. **Not now** keeps the mod installed. You can create the images later under **Tools > Reforged UI images**.
- **FOMOD and OMOD.** MO2 asks each time before running a C# FOMOD script and loads wizard images as needed. OMOD previews and image windows only read local pictures from the extracted mod data. You can still select an option if its picture is unavailable.
- **WinRAR.** If the built-in reader fails, MO2 asks before using a signed installation of WinRAR 7.13 or later. External extraction runs with restricted permissions and stops if Windows can’t apply them. WinRAR is optional and available separately.

## Setup, downloads and previews

- **Windows setup** verifies its components before launching them and asks before migrating external folders listed in your old settings.
- **Collections and Wabbajack.** MO2 checks list sizes and extraction limits, and accounts for other active downloads when checking free space. Wabbajack checks each HTTPS destination and redirect. If a proxy prevents verification, use the manual download option.
- **Nexus, NXM and LOOT.** MO2 limits formatting in mod descriptions, keeps download link details out of logs and retains temporarily unavailable NXM handlers. LOOT displays messages as text and opens web links only when you click them.
- **Large files.** MO2 checks DDS textures before decoding them and reads ESP, ESM and ESL headers in smaller chunks to limit memory use.

## Update or roll back

Back up your profiles, mods, downloads and saves. Close MO2 and your games. Check the unsigned installer against `SHA256SUMS.txt`, choose **Update MO2 Revamped** and select your existing folder. Setup needs administrator permission. Run MO2 normally afterwards.

To recover the previous program files, choose **Restore previous backup** before your next update. Keep separate backups of your data.

[Recovery guide](user-guide/installing-and-updating.md) · [Windows 2.0.1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1) · [Linux 1.0.0 RC.1 preview](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)
