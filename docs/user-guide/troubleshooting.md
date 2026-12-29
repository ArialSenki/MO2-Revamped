# Troubleshooting and bug reports

## Where to look first

- **The notification bell** on the command bar lists the problems that plugins
  found, such as a missing script extender or a mod that needs another. A dot
  on the bell means there is something to read; **Fix it** solves a problem
  when it can.
- **The log panel:** **…** > **Log panel** shows MO2's log at the bottom of the
  window.
- **The game's page** in [Games](games.md) lists its usual problems.

## Common problems

**The game starts without mods.** Start it from MO2 (**Run**), not from Steam,
GOG or its launcher. For a program you added yourself, check it in
**Executables**.

**A mod doesn't seem to do anything.** Another mod lower in the list may win
the conflict: the **With conflicts** tile and the mod's conflict colors show
it. For games with plugins, check that its plugin is ticked in the **Plugins**
tab.

**Files the game or a tool creates are missing.** They go to **Overwrite**;
the **Overwrite** tile opens it. Move them into a mod to keep them apart.

**Downloads from Nexus don't reach MO2.** Open the desired instance, connect
your account in **Settings → Nexus** and choose **Register MO2 for Nexus
download links**. On [Linux](linux-wine-proton.md#display-and-nexus), register
each game's instance with the same desktop handler.

**Nexus says the request limit is reached.** MO2 waits for the limit to reset;
collections and lists continue where they stopped.

**MO2 doesn't open.** On Windows, starting a second copy brings the open
window to the front. Close that copy first, including the original Mod Organizer 2.
On Linux, [check the installation and Proton](linux-wine-proton.md#check-the-installation).

**A plugin crashes MO2 at start.** The next start offers to skip or blacklist
it. Settings > Plugins > **Plugin blacklist** lists the blacklisted ones.

**The window looks wrong after a monitor change.** Settings > Workarounds >
**Reset window geometry**.

## After a crash

When MO2 closes unexpectedly, it saves a crash dump. On the next start a
notice says so, with these buttons:

- **Create bug report** makes the report described below;
- **Open the folder** opens the crash dumps folder;
- **Close**.

The dumps are in the instance's `crashDumps` folder as
`ModOrganizer-<version>-<date>.dmp`. Settings > Diagnostics sets how detailed
they are and how many are kept.

## Create a bug report

Press **Ctrl+H** to open the **…** menu, then select **Create bug report**.
If the command is missing, enable **MO2 Revamped Information** in
**Settings → Plugins** and restart MO2. The report can still contain
personal information. Review the preview before sharing any part of it.

The preview, **This is exactly what the report will share**, lists every file
and shows its content. **Save ZIP…** saves it, and **Copy summary** copies the
main text.

**What it contains**

- `report.txt`: the MO2 Revamped version and channel, Qt, Python and the
  system, the game and its version, the instance, the profile with its mods,
  the plugins, and the crash dumps found (their names only).
- The end of MO2's log, of the newest virtual file system logs and of the
  memory diagnostics.
- For Elden Ring and Nightreign, the bridge logs and the tools' state.
- `included-files.txt`, the list of files.

**What it never contains:** mods, downloads, saves or the crash dumps
themselves.

**What the report tries to remove**

| Private data | Replaced with |
| --- | --- |
| Your Windows user name, also in short and URL forms | `%USERNAME%` or `\Users\<user>` |
| Your PC's name and domain | `<pc>` |
| E-mail addresses | `<email>` |
| API keys, tokens, passwords, cookies and Nexus keys | `<removed>` |
| Steam account IDs | `<steamid>` |

## Report a problem

Open a [GitHub issue](https://github.com/ArialSenki/MO2-Revamped/issues/new/choose).
Include your Revamped version, installation type, game version and edition,
and your Windows version or Linux distribution and Proton version. Describe
the steps, what you expected and what actually happened.

Check the preview and every file before sharing anything. Remove personal
paths, account details, keys and private links. If you are unsure, share a
short summary instead. Leave out saves and crash dumps. A dump can contain
private data from the program's memory.

## Logs and files

| What | Where |
| --- | --- |
| MO2's log | `<instance>\logs\mo_interface.log` (replaced at each start) |
| Virtual file system logs | `<instance>\logs\usvfs-*.log` (the last five are kept) |
| Crash dumps | `<instance>\crashDumps` |
| Startup and memory diagnostics | `<MO2 folder>\logs`, or `%TEMP%` |
| Instance settings | `<instance>\ModOrganizer.ini` |
| MO2's own settings | `%LOCALAPPDATA%\MO2 Revamped\MO2-Revamped-Global.ini` |
| Windows setup logs | `%ProgramFiles%\MO2 Revamped Setup\Installer Logs`, or `%TEMP%\MO2 Revamped\Installer Logs` |

On [Linux](linux-wine-proton.md#check-the-installation), the installer writes
`install.log` in the installation folder. Startup diagnostics are on by default
under Proton. On Windows, set `MO2_REVAMPED_DIAGNOSTICS=1` before starting MO2
to enable detailed startup diagnostics.
[DIAGNOSTICS.md](../DIAGNOSTICS.md) has the details.
