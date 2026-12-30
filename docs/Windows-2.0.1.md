# MO2 Revamped 2.0.1 for Windows x64

[Español](Windows-2.0.1.es.md) · [Download](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.1) · [Nexus Mods](https://www.nexusmods.com/site/mods/2612?tab=files)

I recommend updating from 2.0.0. This patch adds security checks to Windows setup and mod installation, helps recover missing Nexus categories and keeps companion files together when you transfer saves.

## Security and installation

- **Windows setup** checks the files it copies and the uninstaller it opens. If setup can’t confirm that you’re using the signed-in Windows account, it stops data migration. Use the same account for migration and the administrator prompt.
- **Keeping local changes.** When you uninstall and keep your data, setup can save a local edit from the previous update without starting a data migration. It verifies the backup and keeps any different edit already saved.
- **Mod installation** asks before running a C# FOMOD script, even in a collection. Pressing Enter while naming a mod won’t run the script. Only approve scripts from authors you trust.
- **Archives and plugins** get stricter checks on extraction paths and ESP text. If 7-Zip can’t open an archive and you choose to use WinRAR, you’ll need WinRAR 7.13 or later.
- **Wabbajack** can download directly from Nexus and Wabbajack. Double-click other supported links to open them in your browser. Save the file in the downloads folder so MO2 can check its hash.

## Categories, collections and saves

- **Nexus and collections.** Auto assignment can recover missing categories from matching download information. Selected subcategories such as Overhauls stay visible. You can resume a collection after adding a skipped mod back from the summary.
- **Profiles and saves** keep your latest settings when you copy a profile. When transferring a save, MO2 checks for file conflicts before moving the save and its companion files, such as Skyrim’s `.ess` and `.skse`.

## Update or roll back

Back up your profiles, mods, downloads and saves. Close MO2 and your games. Verify the unsigned installer against `SHA256SUMS.txt`, then choose **Update MO2 Revamped** and select your existing folder. Setup needs administrator permission. Run MO2 normally afterwards.

To restore the previous program files, choose **Restore previous backup** before your next update. Keep separate backups of your data.

[Recovery guide](user-guide/installing-and-updating.md) · [Windows 2.0.0](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0) · [Linux 1.0.0 RC.1 preview](https://github.com/ArialSenki/MO2-Revamped/releases/tag/linux-v1.0.0-rc.1)
