MO2 Revamped 1.1.0 beta 20 is the **newest version**, still a beta. It comes
after beta 18 and **includes everything made for beta 19, which was never
published**:

- **Baldur's Gate 3 mods working again** (the game was turning them off).
- A **safer installer and uninstaller**, and a much smaller download.
- A **faster and steadier virtual file system** that handles more cases.
- **Tester mode**, to measure and report how MO2 runs on your computer.
- **Wabbajack lists:** a window for the manual steps, and many fixes.
- Lists and saves that **can't be read are no longer overwritten**.
- Many fixes in Nexus, Collections, downloads, windows, settings and games,
  and many texts translated or corrected.

The **Nexus sign-in** in the browser stays hidden until Nexus issues MO2
Revamped's client id.

## Download

- `MO2-Revamped-Setup-1.1.0-beta.20.exe`: run it and choose **Update MO2
  Revamped** to keep an existing installation and its data (beta 18 or
  earlier), or **Install MO2 Revamped** for a new one.
- `SHA256SUMS.txt`: checksum of the installer.

The installer is not digitally signed, so Windows SmartScreen may warn about it.
It is much smaller than beta 18's and installs the same.

## Baldur's Gate 3: mods were turned off when the game started

If you play Baldur's Gate 3, this is the most important fix (**beta 16, 17 and
18 have the problem**). The game started with almost every mod disabled: Mod
Configuration Menu listed no other mod, the game's Mod Manager showed them as
installed but not enabled, and loading a save asked about "Different Mod
Settings". MO2 made an empty `ModCrashSanityCheck` folder at every start, and
the game takes that folder as "the last start crashed because of mods" and turns
them all off. MO2 no longer makes it, and removes one that is there before the
game starts. Nothing to do on your side: update and start the game from MO2. If
you answered "Yes" to "Different Mod Settings" and saved, load an earlier save.

A second, smaller fix: some mods got a version number in `modsettings.lsx` too
big for the game.

## What was tried

On one Windows 11 PC:

- Builds made while this beta was developed were started from MO2, up to the
  main menu and closed: Skyrim Special Edition, Fallout: New Vegas, Fallout 3,
  Fallout 4, Cyberpunk 2077, Elden Ring (The Convergence), Nightreign and
  Baldur's Gate 3.
- By hand, with this beta: the main window's tabs, turning mods on and off,
  changing plugins and starting the game with them, Elden Ring, uninstalling,
  and the Wabbajack window's keys.
- Baldur's Gate 3 with the final fix, with a list of about 260 mods and the
  Script Extender: the main menu, Mod Configuration Menu with its mods, and a
  save loaded without the "Different Mod Settings" question.
- Installing, updating (also from the published beta 18) and uninstalling, on
  test installations.
- The published installer: installed, repaired and uninstalled in a test
  folder, and an installation updated with it reached Baldur's Gate 3's main
  menu with Mod Configuration Menu.

Not every game was tried again with the final build, there were no long play
sessions, and nothing was tried on Wine, Proton, Steam Deck or Linux.

## Questions MO2 asks now

- Before running Reforged's `Gideon.exe` at the end of an installation. The
  answer is kept for that exact file.
- When you continue a collection after deleting some of its mods: install them
  again or leave them out.
- A Wabbajack list's install question names the programs and DLLs it would copy
  into the game's folder, and the question before a start can remember the
  versions you decide to keep.
- Installing into a OneDrive folder.

## Installer and uninstaller

- Unsafe install folders (your user profile, Downloads, Desktop, System32,
  network paths) are refused; very long and temporary paths get a warning.
- Windows' uninstall entry runs a protected copy of the uninstaller, and what
  is changed as administrator no longer goes through links swapped in.
- Uninstalling keeps the Elden Ring and Nightreign shared saves and their
  backups, whatever option you choose. Keeping your data no longer deletes
  folders and files that were there before MO2.
- Program files you replaced can be removed too (a copy is kept first).
- Folders deleted by hand leave Windows' list of installed apps, and their
  records and update backups go.
- A damaged install record or a file held by another program no longer costs
  you the earlier backup or the file.
- Copying an installation without its mods or downloads now uses them where
  they are, and "Delete instance" no longer offers another installation's
  folders.

## Virtual file system and starting programs

- Programs that use short (8.3) folder names, such as Dynamic Interface Patcher,
  find the mods' files.
- Mods kept in a network folder open again.
- A handle is no longer left behind by each thread of a game or tool.
- Fixes for older (ANSI) programs, paths starting with a backslash, `CopyFile2`
  over an existing file and several rarer cases.
- When a 32-bit program can't be hooked, the usvfs log now says so.
- Fixed a crash when a second program was started from a shortcut or the
  command line while the first was running that way.

## Mods, plugins, profiles and saves

- Plugin lists, `modlist.txt`, game INIs, categories and other files that can't
  be read (held by another program, a drive or cloud folder that stops
  answering) are no longer taken as empty, saved over, or the cause of a hang.
- A full temporary drive no longer replaces a saved file with an empty or cut
  one.
- Moving several plugins at once keeps their order.
- Several fixes for Morrowind, Starfield, Skyrim and Creation Club plugins, and
  for settings and saves kept in the profile.
- Fallout 4 VR and Morrowind co-saves go with their save when you delete, copy
  or move it.
- Fixed damaged saves and saves with unusual names in the Saves tab.

## Nexus, downloads, Collections and Wabbajack

- Signing in to Nexus no longer fails with an SSL error on computers affected by
  Nexus' newer certificate: MO2 uses Windows' own TLS.
- "Check for updates" fixed for several games: endorsements, tracked mods, the
  GTA trilogy, removed and archived files.
- Many fixes in the Wabbajack list window and gallery: stopping, closing and
  quitting, partial downloads, manual steps and "Copy now".
- Collections: a mod only stands in for a missing one when it is the exact same
  Nexus file, and offline mode is reported as such.
- A downloads folder on a missing drive no longer keeps MO2 from starting.

## Programs, windows and settings

- Fixed several possible crashes and freezes (update check, Archives tab,
  Overwrite window, message boxes, new instance window, running programs).
- Many fixes in Settings, Mod information, filters, sorting, the log panel,
  notices and the update notice.
- Enter no longer answers a question with another button than the default one.

## Games and tools

- Fixes for Elden Ring (Reforged UI images and online saves, native DLLs, tools
  launched by swapping files), Baldur's Gate 3, The Witcher 2 and 3, Black &
  White 2, Dark Messiah, BAIN wizards, Origin games and the script extender and
  Form 43 checks.

## Translations

- About 85 texts that showed in English in German, French, Italian and
  Brazilian Portuguese are translated, and many Spanish texts are corrected.

## Known issues

- **Baldur's Gate 3 with the Script Extender:** Windows' Event Viewer may record
  an "Application Error" of `bg3.exe` in `ntdll.dll` at start. The game goes on.
  It is a start-up race inside the Script Extender that MO2 (or Native Mod
  Loader) makes show.
- **Baldur's Gate 3 and Mod Configuration Menu:** MCM may warn that a mod loads
  before it ("Load order precedence"), and MO2 may say a mod needs one that
  loads after it. Move Mod Configuration Menu above those mods in MO2's list.
- **Nexus sign-in in the browser** stays hidden until Nexus issues MO2
  Revamped's client id; use a personal API key.
- **Downloads:** dragging downloads between groups with the mouse may not drop.
  Use **Move to category** in the menu instead.
- **Linux, Steam Deck, Wine and Proton** have not been tried with this beta, and
  a problem on Linux has been reported; it is still to be looked into. Please
  report what fails there.
- **Elden Ring Nightreign with Damage Competition:** about one start in fifteen
  may close inside that mod's DLL. Start the game again.
- **Fallout: New Vegas, first start of a new profile:** if the game closes after
  a few seconds and opens its launcher, the profile's `falloutprefs.ini` is
  still empty; run the launcher once from MO2.
- **The installer is not digitally signed**, so Windows SmartScreen may warn.
- The installer was not tried on Wine, and this beta has had no long play
  sessions: keep a copy of the saves you care about.

Everything else is as in beta 18 and earlier.

## Every change in this beta

### Baldur's Gate 3: the game turned the mods off when it started

- **The game started with almost every mod disabled** (Mod Configuration Menu
  listed no mods, and loading a save asked about "Different Mod Settings"). The
  plugin made an empty `ModCrashSanityCheck` folder in Overwrite at every start
  and showed it to the game, which takes that folder, even empty, as a crash
  caused by the mods and turns them all off. The folder is no longer made, and
  one that is there (in Overwrite or in the game's AppData folder) is removed
  before the game starts; anything inside it is moved to the plugin's
  `crash-checks` folder first.
- A mod whose `meta.lsx` keeps a 64-bit number in the old `Version` attribute no
  longer gets a version too big for the game's `modsettings.lsx`. Paks are read
  again once after the update.

### Questions MO2 asks now

- **Installer, a folder inside OneDrive:** OneDrive can keep mods and MO2's files
  online only, or lock them while it syncs, and games then fail. Installing there
  now asks first, as Program Files does.
- **Reforged UI images after an install:** MO2 now asks before it runs
  Reforged's `Gideon.exe` at the end of an installation ("Allow" is the
  default). The answer is kept for that exact file: the same `Gideon.exe` is
  not asked about again, an updated one is. "Not now" leaves the mod installed
  without the images, and isn't remembered. Tools > Reforged UI images... and
  the check before a start still run it from their own button.
- **Wabbajack lists, install question:** under "copy the files the list leaves
  for the game's folder" (still ticked), the question now names the programs
  and DLLs that would go there (the script extender, `dinput8.dll` and the
  like): the first six, and Show all for the rest.
- **Wabbajack lists, the question before a start:** a program or DLL of the game's
  folder that isn't the list's (a script extender you updated, also in instances
  installed with beta 18) no longer asks before every start once you keep it:
  tick "Keep these versions of the programs and DLLs", then press Start anyway,
  or Copy now, which leaves those files as they are and copies only the others.
  MO2 remembers that exact content, so a different version asks again; a file
  of the manual steps that is missing still asks. The instance's own "Don't ask
  again" box still turns the question off for every file.
- **Collections, a mod whose folder is gone:** when you continue a collection,
  another installed mod stands in for it only when it comes from the exact same
  Nexus file (mod and file id), and its row now says so: "Uses your mod "X"".
  Such a mod counts as yours, as one kept at the start: the collection's file
  replacements, categories and updates leave it alone. A mod is no longer taken
  only because its installation file has the same name. A folder the collection
  installed and you renamed is still followed, also for bundled and external
  mods.
- **Collections, continuing after you deleted some of its mods:** a mod the
  collection had installed and you deleted since was installed again without
  a word. Continue now asks once, with the list of those mods: "Install them
  again" or "Leave them out" (Cancel changes nothing). The answer is kept in
  the collection's progress, so the same mods aren't asked about again.
  Left-out mods show "Left out: you deleted it" in their row, and Try again in
  the row's right-click menu installs one later. Mods that failed, were never
  installed or are still waiting go on as before.

### Installer and uninstall

- **Installer, an update right after an install:** it could stop saying a program
  was using the installation's files when only a Windows service (the scan of
  newly written programs) still held them for a moment. The setup now waits up to
  half a minute when every holder is a service; other programs are named as
  before.
- **Uninstall and Python's caches:** a `.pyc` in a `__pycache__` folder of the
  installation that Python had written again (for example after an update removed
  the old one and MO2 started) counted as a file the user changed, so the
  uninstall ended "with files kept or pending" and only a second try finished it.
  Python's caches now go (or, at a restore, come back) like any unchanged program
  file, also when an update drops them.
- **Uninstall of an installation whose program files were replaced:** program
  files that changed after the installation (development builds copied over a
  setup's, say) are still kept, but "Try again" could never change that and the
  uninstall stayed unfinished for good. The window now offers "Also remove the
  modified files…", which asks first with how many; it removes them, after saving
  a copy of each in `%LOCALAPPDATA%\MO2 Revamped Installer\removed-files`, and
  never touches profiles, mods, downloads, overwrite, settings, saves or any file
  the installer didn't install. "Try again" stays for what another run can fix (a
  file in use); a silent uninstall behaves as before. An update now keeps such a
  file of the earlier version in its record, so a later uninstall still finds it.
  A long list of kept files shows the first ten and how many more; the full list
  is in the installer's log.
- **Installer, copying an installation's data without its mods or downloads:** the
  new installation pointed at an empty `mods` (or `downloads`) folder of its own, so
  its profiles found none of their mods. It now uses them from their original
  folder (the summary names it); nothing there is moved or changed, and
  uninstalling the new installation never touches that folder.
- **Delete instance and another installation's folders:** for an instance whose
  mods, downloads, profiles or overwrite folder lies outside it, the list of what
  to delete offered that folder too, even when it belonged to another MO2
  installation (a copy made without its mods uses the original's) or another
  instance used it: ticking it deleted the other one's mods. A folder that holds,
  or sits right beside, a `ModOrganizer.ini` or `ModOrganizer.exe`, or that another
  known instance uses, is no longer offered.
- **Installer, an installation deleted by hand:** its install record and update
  backups (which can take hundreds of MB) stayed in
  `%LOCALAPPDATA%\MO2 Revamped Installer`. They now go with its Windows entry once
  the folder is gone; not while the folder is there, nor on a drive that isn't
  connected, nor when a backup holds anything that looks like a save.
- **Uninstall keeping the data:** a `logs`, `crashes` or `diagnostics` folder, and
  any `.log` or `.dmp` file at the top of the installation, were deleted by name,
  even when they were there before MO2. They now go only when the install record
  shows the folder didn't have them before MO2 was first installed; without a
  record (older installations) they stay and are named. Without a record, another
  program's `unins001.exe`, or a DLL whose name only starts with "Qt", no longer
  counts as MO2's either.
- **Windows' list of installed apps:** an installation whose folder was deleted by
  hand stayed listed, and Uninstall there could only fail. Each run of the setup
  now removes the entries of its own installations that are gone (never one on a
  drive that isn't connected), and uninstalling such a folder from the setup
  removes its entry and shortcuts without touching anything else.
- **Uninstalling from Installed apps:** the setup window could open behind
  Settings, so the uninstall seemed stuck. It now comes to the front.
- **Installer, an update with a damaged install record:** a record that couldn't be
  read (emptied by a power cut) let the next update delete the earlier backups,
  which could be the only copy of the version before. They are kept now.
- **Installer, a file that can't be replaced:** when another program (an antivirus
  reading the new copy) kept Windows from swapping it in, the setup deleted the old
  file and then failed to move the new one: the file (an install record,
  `nxmhandler.ini`, a program file) was lost. The old one now stays.
- **Elden Ring and Nightreign shared saves on uninstall:** "Remove everything"
  and removing the instances (inside the folder or in AppData) deleted the
  `Elden Ring` / `Nightreign Shared Saves` folders, their backups and the global
  save backups, which can be a save's only copy. Every uninstall option now keeps
  them where they are (a link to them too), and the uninstaller says so.
- **Isolated copy** (New instance): a folder of MO2's that Windows didn't let it
  read was left empty in the copy, and the copy was reported as made. It now
  fails and says which folder.
- **Uninstall, the link handler's list:** when `nxmhandler.ini` (in
  `AppData\Local\ModOrganizer`) couldn't be rewritten without the uninstalled
  MO2's entries (open in another program, read-only), a half-written
  `nxmhandler.ini.mo2setup.tmp` stayed beside it. The list stays as it was and
  nothing is left beside it.
- **Uninstall, read-only links:** a read-only link (junction) in a folder that
  an uninstall removes by name (`logs`, `downloads`, a program folder…)
  couldn't be removed, and the uninstall always ended with something pending.
  The link goes; the folder it points to is never touched.

### Virtual file system

- **Programs that use short (8.3) folder names:** a program started from MO2 that
  reaches its files through the short name of a folder (`C:\PROGRA~2\...`), as
  programs made with Nuitka do (Dynamic Interface Patcher), didn't find the files
  of the mods there and didn't start. They are found now.
- **Handles left by the virtual file system:** each thread of the game or of a
  tool that called a file function and ended left an open handle behind, up to
  about a thousand a second in programs that start many threads. None is left now.
- **Mods in a network folder:** the program started from MO2 couldn't open the
  files of a mod kept in a network path (`\\server\share\...`), as when the
  mods or overwrite folder is on another computer. The virtual file system gave
  Windows a malformed name for them. They now open.
- **Blacklisted programs:** `usvfs_proxy`, which hooks programs of the other
  bitness (32-bit games and tools), crashed when the program it was given was on
  the executable blacklist, instead of just leaving it alone.
- A game or tool could take 30 seconds to close when one of its threads was
  killed at the wrong moment while reading mod files.
- A program that created a file "inside" another file (data\mod.txt\x) no
  longer got folders named like the file in Overwrite; it gets the same error
  as Windows gives.
- Every program started through the virtual file system no longer leaves a
  handle open in the program that started it (MO2 or the game), and a failed
  injection no longer leaves the program frozen.
- Older programs that ask for the current folder in ANSI get its right length,
  and asking only for the size no longer reads past the end of a buffer.
- A path that starts with a backslash (`\folder\file`) now points to the root of
  the drive, not into the current folder, and older programs keep accented
  letters in relative paths.
- On Windows set to Chinese, Japanese or Korean, older programs get the whole
  path of a DLL loaded from a mod instead of a cut one.
- Copying a file over an existing one with `CopyFile2` (used by newer
  programs) now works, and a refused copy reports the real reason.
- A program started with an unclosed quote in its command line no longer has
  memory past the command line read and changed (it could get wrong
  arguments).
- A program that asks for the name of an open mod file with a small buffer is
  told the size it really needs, instead of retrying with one that is still too
  small.
- Creating a file with its own security settings inside a folder that only a
  mod has no longer fails.
- **Virtual file system:** a path given as `\\localhost\C$` alone now means the
  root of C:, not the drive's current folder, and shares that only start like a
  drive's (`\\localhost\C$x`, `\\localhost\1$`) are no longer read as a drive.
- **usvfs log, a thread that waited 30 s for a stuck one:** the line saying it
  goes in anyway could wait for good for room in the log when Mod Organizer
  wasn't reading it, so the program hung there. It now waits 200 ms at most,
  and is written once a minute at most.
- **usvfs, 32-bit programs:** when `usvfs_proxy_x86.exe`, which hooks a 32-bit
  program started from the 64-bit MO2, failed, the program ran without the
  virtual file system (no mods) and the log said nothing; the proxy even ended
  as if it had worked after an error of its own. The usvfs log now has an error
  with the proxy's exit code and the program it left without mods. The program
  still starts as before.

### Mods, plugins and profiles

- **A Creation Club list or an INI that can't be read:** while another program held
  `Skyrim.ccc`, `Fallout4.ccc` or the INI with the `sTestFile` lines, a refresh took
  them as empty and saved the plugin lists without them (the Creation Club plugins
  lost their place). The lists aren't saved until those files can be read, and a
  file read before keeps its plugins meanwhile.
- **`archives.txt` held by another program:** when it couldn't even be opened, MO2
  wrote the default archives over it. It is left as it is now.
- **Categories that can't be read:** every change to them opened the same error
  again. It is said once.
- **Starfield's official plugins:** `SFBGS00D.esm`, `SFBGS047.esm` and
  `SFBGS050.esm` are now the game's own (they could be turned off or moved), the
  blueprint plugins (`BlueprintShips-*.esm`) are left out of `plugins.txt`, which
  the game doesn't want them in, and the plugin lists of saves with Shattered
  Space are read as the game writes them.
- **The temporary folder after an install:** an installer that put a file right
  in the temporary folder could make MO2 remove that folder (`%TEMP%`) when it was
  left empty, mostly under Wine, and what was saved there afterwards failed. It is
  never removed now.
- **Restoring a plugin order backup during a refresh:** when the mod list was
  still being refreshed, the plugin list saved before the restore waited for the
  refresh and was then written over the restored files, so the backup seemed not
  to be restored. The restore now waits for the refresh first.
- **Plugin authors and descriptions:** accents written in UTF-8, other alphabets
  and the quotes and dashes of Windows' Western code page were garbled in the
  plugin list's tooltip. They are read correctly now.
- **A locked plugin that is turned off:** a plugin with a locked load order that
  was then disabled moved one row up or down at every refresh, and the plugin
  lists were written again each time. It now stays where it is; its lock holds
  again once it is enabled.
- **A mod list that can't be read:** when `modlist.txt` opened but reading it
  failed (part of it locked by another program, a drive or a cloud folder that
  stops answering), MO2 hung for ever. It now says the list can't be read and
  leaves it as it is. The same hang could happen while undoing a merge that was
  cut short; its files are now kept for another try.
- **Other files that can't be read:** the same hang could happen with the
  categories, the locked plugin order, the archive list, the record of a Nolvus
  transfer, ReShade's settings when a game starts as administrator, the plugin
  load check, Steam's list of libraries, Starfield's list of Creations and the
  basic diagnosis' font check. None of them hangs now, and none is saved over
  with the part that could be read: the categories and the locked plugin order
  say so and stay as they are, and a Nolvus transfer whose record can't be read
  puts nothing back and keeps it for another try.
- **Saving with a full temporary drive:** when the drive of the temporary folder
  (usually C:) was full, saving a file of an instance on another drive (the
  plugin list, the locked plugin order, the archive list, the mod list, the
  categories and others) replaced it with an empty or cut file. The save now
  fails, says so and keeps the previous version.
- **Copying a mod folder** (a backup of a mod, a folder dropped on the mod
  list): a folder inside it that Windows didn't let MO2 read was left empty in
  the copy, and the copy was reported as made. It now fails and says which
  folder.
- **Mod information:** a folder inside a mod that another program held, or that
  was deleted while MO2 was reading the mod, hid every file after it from the
  Text files, INI files, Images and Plugins pages.
- **Profiles:** if a profile made in the Profiles window sorted before the one
  in use and was chosen there, MO2 could switch to it without asking to pause a
  collection being installed (or while a mod was being installed); answering
  "Keep installing" could also leave the profile box showing a profile that
  wasn't the one in use.
- **Plugin order backups:** a backup that failed half way (one of its files
  couldn't be copied) deleted the plugin list of the oldest complete backup, which
  then could no longer be restored. Older backups now go only once a new one is
  complete, and always with all three of their files. The files a failed backup
  had already made go with it, so they no longer push a complete one out of the
  ten kept.
- **Mod list filters:** when a mod's category had a parent category that no
  longer exists (a `categories.dat` can still name it), no category was listed
  among the filters. It now shows as a top category, as in the Categories window.
- **Categories of instances made before Mod Organizer 2.5** (with
  `categories.dat` but no `nexuscatmap.dat`) got the default list added on top of
  them, with the same numbers: wrong names, a broken parent tree, and the next
  save kept the mix. They now load as they are.
- **Sorting descending** did nothing in the Data tab and in the mod information
  window's conflict lists: the header arrow turned, and the rows stayed in
  ascending order (in the Data tab only the folders and files changed places).
- **Mod information, Conflicts tab:** right after hiding or un-hiding files, the
  Advanced list could show a mod of lower priority under "Overwritten by" until
  the window was opened again.
- **Sync to mods:** a file's old copy left behind as "name.mo2old" (when it
  couldn't be removed) no longer stops that file from being synced again; the
  leftover is kept and the next old copy gets a free name.
- **Data tab:** "Un-hide" did nothing on a file whose hidden extension is in
  capitals ("name.MOHIDDEN"); it now un-hides it like any other.
- **Mod information:** the INI Files tab no longer leaves out INI files whose
  name ends in "meta.ini" (such as "Skymeta.ini") or a meta.ini inside a
  subfolder, and no longer offers MO2's own meta.ini for editing when its name
  has capitals.
- **Mod information:** a file removed by a program while the Filetree tab's
  delete question was open stopped the deletion with "couldn't be removed"; the
  other selected files are now moved to the Recycle Bin without a message.
- **Mod information, Filetree tab:** deleting, hiding or un-hiding a folder
  failed once the tree had shown folders inside it ("some files couldn't be
  removed" or access denied).
- Deleting from Overwrite: closing the window while the delete runs can no
  longer crash MO2.
- While "Preparing the mods for the program" is shown, the window no longer
  lets you change the mod list, profile or settings.
- **Sync to mods:** moving a file from Overwrite into a mod that only had it
  inside its archive (BSA) no longer fails with "failed to move". DLC and other
  content MO2 doesn't manage is no longer offered (or preselected) as a
  destination.
- **Primary category:** choosing it from the mod list's right-click menu now
  updates the list, its sorting and its filters at once.
- **Installs:** MO2 no longer freezes when an installer quietly extracts a file
  from an archive whose files need a password; the password question now
  appears.
- **Plugins:** after a failed refresh of the mod files, plugins you switch on
  or off by hand stay as you left them once a refresh works again.
- **Merging a mod:** finishing a merge that was interrupted now updates the
  mod's archive and version, as a merge that ends at once does.
- **Unfinished merges at start-up:** a merge record naming the mod `.` or `..`
  (or a name ending in a dot or a space) is no longer offered to finish or undo,
  so it can't move or remove files in the mods folder itself or the folder above
  it. Its files stay where they are.
- **Plugins, moving several at once** (dragging them, or Send to > Top, Bottom
  or Priority): they could end up in reverse or mixed order among themselves,
  depending on the order they were selected in or on the column the list was
  sorted by, and that order was saved. They now keep their order, also when
  the masters stand between them and the top or some come from above the drop
  and some from below (a regression of beta 19).
- **Plugin list that couldn't be saved** (plugins.txt held by another program):
  switching to another profile, or reloading the profile after the profiles
  window, didn't try to write it again, so the change was lost unless something
  else changed. It is now written again first.
- **Hiding and un-hiding files, "Replace":** when the file couldn't be renamed
  after all (in use by another program, or gone meanwhile), the file it was
  going to replace had already been deleted. It is now deleted only once the
  rename has worked, and stays where it was otherwise.
- **Categories:** the "None" category and the Nexus categories without a name
  kept from before Mod Organizer 2.5 ("Unknown") are shown in the interface's
  language; the files keep them as they were.
- **Plugins tab:** a column saved too narrow for its title in the current
  language (such as "Indicadores" in Spanish) is widened when the list opens.

### Nexus, downloads, Collections, Wabbajack and Nolvus

- **Wabbajack lists, the question about missing manual-step files before a game
  starts:** "Start anyway" and "Copy now" couldn't be reached with an access key, so
  the question (which also stops a start from the command line) needed the mouse.
  They have Alt+S and Alt+C now; the focus still starts on Cancel, the safe answer,
  and Esc cancels. The same for "Start anyway" when the copy fails.
- **A mod's Nexus tab after changing its source game or ID:** a late answer about the
  game or ID before could fill in its description and endorsement.
- **Signing in to Nexus with an SSL error:** on some computers the connection to
  Nexus failed with an SSL error since Nexus' certificate comes from Let's
  Encrypt's newer roots. MO2 now uses Windows' own TLS, which knows them, and an
  update removes the OpenSSL plugin of Qt that took precedence.
- **Downloads through a redirection:** a link without a file name that the server
  redirects to the file itself (as Thunderstore's) was saved as `unknown`. It now
  takes the name of the file it was redirected to.
- **Files archived on Nexus:** a mod whose file its author archived on Nexus
  wasn't marked as having an update, unlike an old or removed one. It is now.
- **Wabbajack patches:** a patch whose rest couldn't be read (held by another
  program, a drive that stops answering) was taken as finished, and the cut
  file was only caught later as having the wrong size. It now says the patch
  can't be read.
- **Collections browser in offline mode:** it said it was waiting for the Nexus
  sign-in, which offline mode never checks. It now says that offline mode is on
  and Nexus isn't asked, and sends nothing.
- **Downloads folder on a missing drive:** if the drive of the downloads folder
  wasn't there (unplugged, a letter no longer mapped, or a network share that
  can't be reached), MO2 showed two errors
  and didn't start. It now starts with a warning that lets you choose another
  folder or go on without it. The folder set stays as it is unless you choose
  another, so it works again when the drive is back; nothing is created
  elsewhere and no download's information is touched.
- **Installing a Wabbajack list:** the folder first proposed could be inside the
  instance open at the time (beside its downloads), often too deep for the
  list's longest file, so Install stayed off. MO2 now proposes a short folder
  such as `C:\Lists\<name>` in that case. A folder inside another instance is
  no longer accepted: deleting that instance would have taken the list along.
- **Update check:** MO2 froze if a mod's page on Nexus listed file updates that
  led back to an earlier file (one file replacing another that replaces it).
- **Endorse button:** after Nexus failed to answer whether you uploaded the MO2
  Revamped page, signing in with another account often didn't ask again, so the
  button could show for the page's author until MO2 was restarted.
- **Endorse button:** if MO2 restarted (a change of instance, of language) while
  an endorsement was still on its way, the Endorse button and menu stayed
  unusable until MO2 was closed.
- **Update notice:** if the notice was still waiting for another window to close
  and the update check was switched off in the meantime, it showed anyway; after
  changing to a channel with nothing newer, the browser opened the MO2 Revamped
  page by itself.
- **Importing categories from Nexus:** an answer with no categories in it
  deleted the instance's categories and their Nexus links, leaving only "None".
  They are now kept, and MO2 says that Nexus returned none.
- **Update check and removed mods:** every mod that had been removed or hidden
  on Nexus showed an "Error 404" or "Error 403: Request to Nexus failed"
  message, again at each check. It is now only noted in the log.
- **Update check, GTA trilogy:** with San Andreas or Vice City (Definitive
  Edition), "Check for updates" found nothing: the three games share one Nexus
  page, and its answers were taken to be about GTA III's mods.
- **Tracked mods:** "Check for updates" could remove the "tracked" mark from
  mods you track on Nexus: all of them for Oblivion, Morrowind and Nehrim, and
  those of two of the three games of the GTA trilogy.
- **Endorsements from Nexus:** "Check for updates" never marked the mods you had
  endorsed (or chosen not to endorse) for Skyrim Special Edition, Fallout: New
  Vegas, Oblivion, Morrowind, Nehrim and other games whose Nexus address differs
  from the name MO2 gives them.
- **Nexus categories on Skyrim VR, Tale of Two Wastelands and Fallout 4 VR:**
  "Import categories from Nexus" asked Nexus for a page these games don't have
  and imported nothing, as did "Load from Nexus" in the Categories window on
  Fallout 4 VR. They now use the categories of the game each one takes its mods
  from.
- **Nexus button on Fallout 4 VR:** the command bar's Nexus button (Ctrl+N)
  didn't open Nexus Mods. It now opens the Fallout 4 page.
- **Endorse button:** after Nexus failed to answer whether you uploaded the MO2
  Revamped page, signing in with another account recorded the answer for the
  previous account, so the button could show or hide for the wrong one.
- **Mod information, Nexus tab:** while Nexus was being asked about a mod (after
  moving to another mod or changing the Mod ID), the version kept the color and
  tooltip of the one shown before, and the Track button and the browser button's
  tooltip could still show the previous page's.
- **Mod information, Nexus tab:** changing the source game before Nexus had
  answered didn't ask about the new game, and the old game's answer then counted
  for a day.
- **Mod information, Nexus tab:** clicking Track flipped the button before Nexus
  had answered, and it stayed that way without a sign-in.
- **Mod information, Nexus tab:** after ticking "Use Custom URL", the browser
  button beside it didn't show the address in its tooltip.
- **Offline mode without a Nexus account:** a download link said "Download
  started" and asked Nexus about the file anyway; it now says that offline mode
  is on, as it does with an account.
- **Wabbajack lists:** the list window's Close button and the Esc key did
  nothing (only the title bar's X closed it), and a window closed during an
  install stayed open after the install had stopped.
- **Downloads:** Delete (and Enter or Space) no longer act on a download you took
  out of the selection with Ctrl+click.
- **Downloads:** pressing Delete on an archive of a read-only source (such as
  Nolvus' archives) no longer asks to delete it and then does nothing.
- **Wabbajack lists:** with two lists open on the same downloads folder, a file
  taken from the browser's folder could delete or mix with the other window's
  copy, and a mixed file was kept as checked.
- **Collections:** going on with a collection after deleting one of its
  installed mods installs that mod again; it was counted as done. A mod that
  was only renamed is found under its new name and not installed twice.
- **Remap category (from Nexus):** the category it sets now shows in the list
  and in the category filters at once, not only after MO2 was restarted.
- **Downloads:** a server that doesn't say a file's size no longer shows a
  negative or over-100 % progress, and resuming such a download can no longer
  close MO2.
- **Nexus links:** the question to handle nxm links now has "No" as the default
  button, so pressing Enter by accident no longer registers MO2.
- **Offline mode, Settings > Nexus:** with a saved account the log said
  "Connected." while the account fields showed N/A; it now says that offline mode
  is on and the account isn't checked.
- **Wabbajack lists, zEdit merges:** a merge whose sources add up to more than
  4 GB (one big file listed thousands of times, say) is refused as a damaged
  patch before anything is written, instead of filling the install's drive with
  a temporary file. Real merges join plugins and stay far below.
- **Wabbajack lists, manual steps:** a junction (a folder that is a link) inside
  a folder of files for the game is no longer followed, so files from outside
  the install can't be listed or copied into the game's folder through it.
- **Download list:** dragging a download out of the list (towards the mod list)
  from a spot over no group left the keyboard captured by the download list:
  typing in the search box, shortcuts and other windows got no keys until
  another drag inside the list ended. The list now lets the keyboard go.
- **Wabbajack lists, "Copy now" before a start:** with two folders of files for
  the game, a failure in the second put back only that folder's files; the
  first folder's stayed in the game's folder although the message said the
  files already copied were put back. They are now put back too.
- **Wabbajack lists, "Copy now" before a start:** when two folders of files for
  the game brought different versions of a file the game already had, the copy
  always failed and put everything back. It now goes through; the game's own
  file stays in the backup.
- **Collection window:** if MO2 asked it to close while one of its own
  questions or the file picker was open, the window was removed under that
  question, which could crash MO2. It now closes once the question is answered.
- **Wabbajack lists gallery:** when a downloaded list file couldn't take the
  place of the one already there (a virus scanner reading the new one), the old
  file stayed moved into the "replaced" folder. It is now put back.
- **Wabbajack lists gallery, Esc during a download:** it closed the window and
  left the partial file in the downloads folder. It now does the same as
  "Stop": the download ends, the partial file is removed and the window stays.
- **Wabbajack list window, quitting during an install:** after "Stop it and
  quit", cancelling a later question (downloads in progress) left MO2 open with
  the window stuck on "Stopping the install…" and Install switched off. It now
  says the install stopped and can start again.
- **Wabbajack lists gallery:** a refresh that ended after you had chosen a list
  moved the selection back to the first one, so "Open the list" could open
  another. The list you chose now stays selected; if it is gone, none is.
- **Wabbajack lists gallery:** closing MO2 while a list's file was downloading
  left the half-written file (.mo2r-part) in the downloads folder. It is now
  removed.
- **Wabbajack lists gallery:** a complete list file kept as .mo2r-part (because
  the old one couldn't be replaced) was emptied or deleted by the next try. It
  now stays: when that name is taken, the next download writes to another one
  ("name.wabbajack.2.mo2r-part").
- **Settings > Nexus:** while an API key was being checked, the button still
  said "Enter API key manually", and clicking it cancelled the check. It now
  says "Cancel".
- **Settings > Nexus, clearing the cache:** with a drive's root set as the
  cache folder, MO2 offered to move everything on it to the Recycle Bin even
  when the instance's mods were there. It now only clears the data in memory.
- **A collection's window in offline mode:** it said it was waiting for the
  Nexus sign-in, which offline mode never checks, and stayed loading. It now
  says that offline mode is on and Nexus isn't asked, and sends nothing.
- **Wabbajack lists gallery:** if the end of a list's file couldn't be written
  to disk, the incomplete file was taken as downloaded and opened. The download
  now fails and says that the file can't be written.
- **Wabbajack lists gallery:** unfinished downloads of list files
  (".mo2r-part", left by a crash or by Windows or MO2 closing hard) piled up in
  the "Wabbajack lists" folder. Those more than a week old are now removed when
  a list's download begins; one still being downloaded is never touched. A
  complete list file kept because the old one couldn't be replaced is now named
  ".mo2r-kept" and is never removed by this.
- **Quitting during a Wabbajack install:** after you agreed to stop it, the
  install stopped even if you then cancelled quitting (the downloads question,
  a mod being installed, a program still running) and MO2 stayed open. It now
  goes on until MO2 is really quitting; if it finishes meanwhile, its window
  says so, and its usual box (the offer to restart in the new instance, or the
  failure) shows once you cancel quitting.

### Programs, windows and settings

- **Nolvus checks and repeated runs:** with MO2 open on a Nolvus instance, each
  further program started from a shortcut or the command line opened another
  "Nolvus checks" window on top of the one still waiting for an answer. Now
  there is one window, which comes to the front; those further runs don't start
  (the log says so) and can be started again once it is answered.
- **Running programs from shortcuts:** MO2 could crash (heap corruption) when a
  second program was started from a shortcut or the command line while a first
  one, started the same way without MO2's main window, was still running: the
  lock's window took the new "Preparing the mods" window for one to cover and
  deleted it along with itself. Windows opened over the lock now stay as they
  are, also when the lock goes.
- **Long paths:** `ModOrganizer.exe` now declares that it handles paths longer
  than 260 characters, which Windows allows when long paths are turned on.
- **Message boxes:** a question lost the focus of its default button while it was
  restyled. Depending on when its window became active, Enter could then answer
  with the first button (such as "Yes" where "No" was the default). The default
  button now keeps the focus.
- **New instance window:** its pages weren't discarded when it closed. A Nexus
  API key check or sign-in started on its Nexus step went on without the
  window, and its answer could crash MO2. It now ends with the window.
- **Icons in menus and buttons** drawn in the theme's colour (plugins' icons,
  among others) looked the same when disabled. They are now faded.
- **Page list of Settings, the guide and other windows:** after scrolling it,
  the mark of the selected page was drawn beside another one. It now stays on
  its row.
- **Conflicts tab, Go to:** a mod with "&" in its name was listed without it,
  with the next character underlined.
- **Mod information, Images:** the warning thumbnail of a picture that can't be
  read showed once at most; after that, its place in the list stayed empty.
- **Steam login in Settings:** in an instance without a Steam user, typing one
  and leaving the password empty deleted the Steam password saved for all
  instances. The saved password now stays.
- **Archives tab, Extract:** MO2 could crash if the list of archives was
  refreshed while its right-click menu was open and Extract was then chosen.
- **Archives tab, Extract:** an extraction that couldn't write its files (a full
  disk, a folder that can't be written to) said nothing, as if it had worked; it
  now says which archive and folder.
- **Main window, right-click menu:** right-clicking an empty part of the window
  didn't open the menu with the status bar, the log panel and the command bar's
  icon size and labels.
- **Running programs:** MO2 could crash if the window under the "locked while a
  program runs" card was closed for good just as the program's name changed or
  another program started.
- **Borderless window:** turning it off after changing to a smaller screen put
  back a size the screen can't show, and the game could fail to start that
  first time.
- **Manage Instances menu:** an "&" in an instance group's name disappeared from
  the menu.
- **Settings, highlight colors:** the sample conflict icons in the table of mod
  and plugin highlight colors were squeezed into a column too narrow to show
  them.
- **Update notice:** clicking a heading in the list of versions scrolled the
  release notes back to the top.
- **Update notice:** a web address in bold in the release notes made a broken
  link, with the asterisks in it.
- **Notices:** a notice went away while you were reading it with the mouse over
  it if the same message was shown again.
- **About, Licenses:** clicking a link in the third-party notices blanked them.
  Web links now open in the browser, and the links to the license files open
  them.
- **Log panel:** once the log was full (1000 lines), it did not keep your place
  while you read further up: the text moved up a line with every new message.
- **Programs:** "Restore the game's programs" renames your own entry with the
  same name to "Name (1)"; its mod for new files and forced libraries now go with
  it instead of staying with the restored game program.
- **Profiles:** duplicating a profile under the name of a folder that was
  already in the profiles folder but not listed (one without a mod list, such as
  an old backup) showed it as the new copy without copying anything; MO2 now
  says the name is in use.
- **Overwrite window:** MO2 could close if a program (such as the running game)
  removed a selected file while the right-click menu or the delete question was
  open.
- **Programs started from the command line** (`ModOrganizer.exe run`): when the
  program's file was missing, MO2 showed two error windows in a row for the same
  failure ("Cannot start" and then "Failed to run"); only the first is shown now.
- **Programs:** when the mod a program saves new files to no longer exists, the
  window now shows "Save new files to a mod" switched off after saying so; it
  stayed on, and the next change was refused.
- **Instances:** duplicating an instance whose profiles are kept in another
  folder, with an old `profiles` folder still inside it, gave a copy that used
  and changed the original's profiles. The copy now gets its own (the old folder
  is kept as `profiles-old`).
- **Game plugins loaded on demand:** a game plugin that fails to load no longer
  sends its error to MO2 at every call (the instance window, detection); it
  behaves as a plain game and the error is logged once.
- **Instance selector:** opening MO2 through the instance selector no longer
  makes the next start load every game plugin's DLL.
- **Preview:** an animated picture that gives no time between its frames (some
  animated WebP files) no longer keeps a processor core busy.
- **Tester mode report:** a secret in a program's arguments written with a space
  (`-password value`, `--token "two words"`, `--api-key value`) is now removed
  from the report's copy of `ModOrganizer.ini`, like `password=value` already
  was.
- **Text editor** (the Text Files and INI Files tabs): saving a file wrote its
  no-break spaces back as ordinary spaces, and "Save" stayed on for the next
  file after changes were thrown away.
- **Settings, Paths:** with a mods, downloads, cache, profiles or overwrite
  folder on a drive that wasn't connected (or deleted meanwhile), pressing OK
  could forget it and go back to the default folder in the instance, without
  a word.
- **Data tab, "Save tree as text":** when the file couldn't be written (a
  read-only file, a folder with no permission), it was only noted in the log.
  MO2 now says which file couldn't be saved and why.
- **Settings > Plugins:** turning off a plugin others need and turning it on
  again before OK still turned those others off. They now stay as they were.
- **Settings, Steam login:** in an instance without a Steam user, typing only a
  password and pressing OK deleted the Steam password that every instance
  shares. It is now left alone, and the password field is off until there is a
  user name. Clearing a saved user name still removes both.
- **Settings > General:** when the instance's language had no translation
  installed, the first OK replaced it with English and asked for a restart. It
  now changes only when you choose another.
- **Settings > Paths:** a drive's root such as "D:\" lost its backslash when
  you left the field, and was then refused as not being a full path.
- **Paths:** "%base_dir%" in small letters was accepted by Settings and saved
  as a folder with that name, relative to MO2's working folder. It now means
  the base folder, like "%BASE_DIR%".
- **MO2 Revamped guide, First steps:** it told you to press "Connect to Nexus",
  a button this version doesn't show. It now names "Enter API key manually".
- **Data tab:** when "Save tree as text" can't write the file, the reason is
  Windows' own message, in the language of Windows; it was always in English.
- **Mod information:** the card no longer breaks "Priority 0" or the version
  across two lines; a line breaks after one of the separating dots.
- **Import categories window:** the headings of its two groups ("MO2 category
  list" and "Nexus mappings") were missing.

### Games and saves

- **Fallout 4 VR and Morrowind saves:** deleting, copying or moving a save left its
  script extender co-save (`.f4se`, `.mwse`) behind, as in MO2. It goes with the
  save now, as in the other games.
- **A save that can't be read:** its card said both that the plugin list can't be
  read and that every plugin it uses is active (Morrowind's only the latter). It
  now only says it can't be read.
- **Starfield saves:** "Restore required plugins" left out the missing medium
  plugins.
- **Save names:** a character or place name with `%2` or the like was replaced by
  the save's number or level in the Saves tab.
- **A damaged save's screenshot:** a save with a wrong picture size could make MO2
  take gigabytes of memory to show it. Such a picture is left out.
- **Deleting or copying a save:** a folder named like the save's script extender
  co-save was taken for it, and went to the Recycle Bin or was copied with the
  save. Only a file goes with the save now.
- **Bethesda games, a plugin list that can't be read:** when `plugins.txt` or
  `loadorder.txt` was there but couldn't be read (held by another program, a
  drive or a cloud folder that stops answering), it was taken as missing, and
  the next save wrote over the list with every plugin MO2 hadn't read turned
  off or out of place. The lists now stay as they are and MO2 says so; they are
  saved again once they can be read. Morrowind's `loadorder.txt` and
  `Morrowind.ini` too: with the INI held, every plugin showed as turned off and
  was saved that way.
- **Bethesda games, a profile's copy of the game's settings:** when an INI (or
  the plugin list) of the game was there but couldn't be copied into the profile
  (held by another program, a drive or a cloud folder that stops answering), the
  profile got an empty file that was never copied again, and the game started
  with empty settings. No file is left now, and it is copied once it can be.
- **Morrowind, a read-only `Morrowind.ini`:** after letting MO2 write it, old
  entries stayed after the new ones: plugins turned off in MO2 kept loading, and
  archives were listed twice. The lists are now replaced whole.
- **Morrowind, plugin names the game can't read:** a plugin with characters
  outside Windows' code page was written to `Morrowind.ini` as `??.esp` with no
  warning. MO2 now says so and leaves it out of the list, without a gap that
  would turn off the plugins after it.
- **Creation Club plugins and `sTestFile` lines:** when `Skyrim.ccc`,
  `Fallout4.ccc` or the INI with the `sTestFile` lines (Fallout 4, Starfield)
  was held by another program for a moment, MO2 kept it as empty until the file
  changed. It is read again as soon as it can be.
- **Starfield, mods installed by hand into the game:** one whose name starts like
  a Creation's (`Foo.esp` next to `FooBar.esm`) took that Creation's name and
  files, and one with `[ ]` in its name was shown without its plugin file.
- **Starfield with a full drive:** the profile's `Starfield.ccc`, which the game
  loads its masters from, could be left cut short. It now keeps the whole one.
- **Skyrim and Enderal (2011), archive lists:** turning archive invalidation on
  or off could list the voice archives twice in the game's INI, once more each
  time, and an archive taken out of the second list came back. The second list
  is now emptied when everything fits in the first.
- **Archive invalidation with a full drive:** a cut `Invalidation.bsa` stayed in
  the game's Data folder and was taken as the whole one from then on. None of it
  is left now, and it is written at the next start.
- **Saves in the profile:** if the game's own save settings couldn't be put
  aside or written back (a folder or an INI that can't be written, an INI held
  by another program), the user's `sLocalSavePath` was lost. The game's INI now
  keeps it, and the copy in the profile stays until it is back.
- **Saves:** when the saves folder of a newly chosen profile can't be read, the
  previous profile's saves are no longer left in the list, where they could be
  deleted as if they were the new profile's.
- **Black & White 2:** one damaged save no longer empties the whole save list.
- **Black & White 2:** a game folder MO2 can't write in (Program Files) no
  longer leaves the game without any executables.
- **The Witcher 2:** deleting or transferring a save in the Saves tab now acts
  on the save itself; MO2 looked for it in its own folder.
- **Form 43 check (Skyrim SE):** an empty or damaged plugin file is no longer
  reported as an old "form 0" plugin, and a plugin in use by another program
  no longer breaks the check.
- **Script extender plugin check:** a log with paths in other alphabets
  (Cyrillic, for example) is read again; the check ignored the whole log and
  missed the plugins that failed to load.
- **Dark Messiah of Might & Magic:** save pictures are no longer skewed, and a
  damaged picture file no longer makes MO2 read past its end.
- **The Witcher 3 mod check:** script conflicts and menu warnings are checked
  again after a refresh (F5, files hidden or deleted in a mod); they stayed
  until MO2 was restarted.
- **Origin games:** one unreadable or non-Latin game manifest no longer hides
  every Origin game from detection.
- **BAIN wizard INI tweaks:** a tweak spelled with different capitals now
  replaces the setting instead of adding a second line, and an INI saved as
  UTF-8 no longer stops the install and keeps its encoding.
- **Reforged UI images (Keep original layout):** if Gideon fails or is
  canceled, the images Reforged had are put back instead of being lost, and
  the check for other mods bringing their own UI images sees Reforged's. If
  MO2 was closed during a run, the next one keeps those images too.
- **Elden Ring and Nightreign, several MO2 installs:** one folder of another
  install that can't be read no longer hides the others' sessions, so MO2
  still stops a launch while another install has the Steam saves set aside.
- **Elden Ring saves, Reforged online:** the online saves are no longer also
  listed as ordinary saves of the route, so "Export all" copies them once and
  a transfer no longer offers them as the route's own.
- **Elden Ring new instance with a starting save:** when a game save profile
  of the chosen name already exists, MO2 now says that the save was not
  copied; it only wrote it to the log.
- **Elden Ring Native DLL profile:** a DLL with brackets in its name
  (`tool [x64].dll`) moved to a subfolder of DLLs is found again instead of
  being dropped from the profile.
- **Baldur's Gate 3 YAML files (without PyYAML):** a `---` line or a line
  starting with `#` inside a `|` or `>` text is read as that text; the file
  was refused as two documents or the line lost its `#`.
- **Elden Ring tools launched by swapping files:** arguments ending in a
  backslash inside quotes (`"C:\Games\\"`) are split as Windows does; the rest
  of the line was glued to them.

### Translations

- **German, French, Italian and Brazilian Portuguese:** about 85 texts that
  were already in Spanish showed in English, among them the question before
  Reforged's Gideon runs, the question about mods deleted from a collection,
  the programs and DLLs a Wabbajack list copies into the game's folder and
  the conflict lists of Mod information. They are now translated.
- **Translations:** the questions about restarting MO2 as administrator and
  some error messages showed `<byte value="xd"/>` between their lines in every
  language but English (an old fault of the 2.5.2 translations).
- **Translations:** texts that showed in English are now in Spanish, German,
  French, Italian and Brazilian Portuguese: the Saves tab, several download,
  install and Wabbajack messages, the BSA preview, the Elden Ring and Seamless
  Co-op warnings and some older Italian and French texts.
- **Spanish, offline mode:** the notice shown instead of a download says "modo
  sin conexión" and "Ajustes", as the rest of the program does.
- **Spanish, Plugins tab:** the "Flags" column is now "Indicadores", as in the
  mod list.
- **Translations, Settings > Plugins:** "Basic diagnosis plugin" is shown in the
  interface's language.
- **Translations, Bethesda games:** the content filters and the content column's
  tooltip ("Optional Plugins", "Interface", "Meshes"...) were in English; they
  are now shown in the interface's language where MO2 has the translation.
- **Dashboard:** one update reads "1 disponible" instead of "1 disponibles" (and
  the same in French, Italian and Portuguese).
- **Spanish, Overwrite notification:** words stuck to "Sobrescribir"
  ("enSobrescribir") are separated again.
- **Spanish:** many old texts corrected: opening question and exclamation marks,
  "Guardar" instead of "Salvar", "Bloquear el orden de carga", "Activar" and
  "Desactivar" everywhere, "archivo" instead of "fichero", informal address,
  sentence case, doubled spaces and a few broken placeholders. Fallout TTW's
  LOOT sorting setting showed a message about "sTestFile" as its description.

### Notes

- **A smaller installer:** the isolated Elden Ring and Nightreign edition, which
  only updates copies made by earlier releases, no longer carries a second copy of
  the program: it is a list of the complete package's files plus its own
  uninstaller. The setup is about 180 MB smaller; what it installs is the same.
- **Baldur's Gate 3:** an "Application Error" of `bg3.exe` in `ntdll.dll` in the
  Event Viewer when the game starts with the Script Extender from MO2 is
  harmless: the game goes on, with the Script Extender loaded (see the guide's
  Games page).

## Every change made for beta 19 (included here)

### New

- **Tester mode** (Help > "Help test MO2 Revamped…"). Off until you turn it on.
  While on, MO2 notes the features you use and how they go, shows a checklist
  per game and can create a ZIP report ("Create test report…"). You see its
  files before saving, user names and keys are replaced, and **nothing is
  uploaded**.
- **Downloads:** drag one or several into another group. The target group is
  highlighted and Escape cancels.
- **Plugin list:** "Send to > Priority…" now asks for the final priority, as
  the mod list does.
- **Manual steps of Wabbajack lists:** MO2 can copy the files that go into the
  game folder when the install ends (it never replaces anything without
  asking), opens the steps window if something is pending, warns before
  starting the game while files are missing and keeps a notification until they
  are in place. The window has a button that opens the game folder.

### Performance

- Games and tools read mod folders much faster. In a Skyrim SE test (110 mods,
  SKSE), the main menu appeared after 14.9 s instead of 16.8 s.
- MO2 prepares the mods faster when starting a program. With a test list of
  3,000 small mods, the last step of this work took it from 0.60 s to 0.23 s.
  Lists with a few very large mods gain less.
- Opening mod files and querying them costs less.

### Stability inside games

- MO2 no longer freezes when starting a program after a game has closed.
- Fixed an internal lock that let several threads in at once, a possible cause
  of crashes in games started from MO2.
- A program that reads a folder again now also sees the real game files; very
  long names and some search wildcards are handled correctly.
- Creating a "new" file that a mod already has no longer leaves an empty file
  in the game folder.
- Moving files between drives from a program started by MO2 no longer fails.
- Fixed possible crashes while writing to the log.
- A program asking to create a folder inside a file now gets the error Windows
  would give, instead of creating odd folders in Overwrite.
- Folder listings made through asynchronous handles (uncommon; `FindFirstFile`,
  .NET and Python don't use them) now show only the real files. Beta 18 did not
  handle those requests safely.

### Mods, plugins and profiles

- Leaving the **Version** cell unchanged no longer damages date-style versions.
- **Overwrite:** deleting or emptying folders with subfolders works; moving
  content to an existing mod no longer offers a backup that did nothing.
- "Restore hidden files" updates the icon and conflicts right away.
- The question to configure a mod's INI tweaks appears again on install (not
  during queues or collections).
- Cleared plugin settings and a mod's repository are saved; a Nexus category
  added by a plugin is the right one; old mods marked as endorsed are read
  correctly.
- While a game INI doesn't exist in Documents yet, other missing INIs no longer
  end up in the profile folder.
- Plugin order: a repeated plugin leaves no gap; a damaged line in the locked
  order no longer pins a plugin first; masters are sorted right away.
- Data tab: fixed a crash in the context menu with files from several mods, and
  the size shown for a loose file that overrides an archived one.
- Installers: fixed several problems when rearranging a mod's folders before
  installing it.
- Extracting a truncated or damaged BSA or BA2 now reports an error instead of
  writing bad data.
- Versions such as "dev.3" and "dev.10" are ordered correctly.
- A mod enabled while MO2 couldn't re-read the files now gets its plugins
  enabled at the next read that works; ones you switch off by hand meanwhile
  stay off.
- With the list in descending priority order, a separator can now be dropped at
  the end, and a drop among the backups no longer goes to the highest priority.
- The inverted "has a Nexus ID" filter no longer shows backups, unmanaged mods
  or Overwrite.
- Sorting a mod's conflict list keeps the selection.
- In new instances the "Tattoos" category no longer shares its number with
  "Voice".
- When a mod can't be removed, the list stays as it was (same selection and
  position).
- "Restore hidden files" is offered for disabled mods too.
- Installing over a mod is cancelled, before anything changes, when its backup
  can't be copied in full.
- Saving the mod order, plugin list or categories no longer loses the old file
  when the save fails; MO2 says which file and why.
- A file dragged from outside onto a mod is no longer mistaken for one of
  Overwrite's.
- A file named only like an extension (such as ".zip") no longer gives a
  technical error when opened.

### Nexus, downloads, Wabbajack and Nolvus

- A small download from a link without a file name can no longer fail with
  nothing saved.
- In offline mode, a Nexus download link says so instead of waiting.
- When Nexus redirects a request elsewhere, the error now says what happened.
- A Nexus file's upload date no longer shows as January 1970.
- When Nexus asks to wait after too many requests, MO2 waits until the time
  given.
- When searching Downloads, each group shows the size of what is left in view.
- Nexus descriptions display correctly with capital-letter tags and numbered
  lists.
- **Wabbajack:** an unreadable BSA, or one missing a file, no longer closes
  MO2; fixed converting some textures; a wrong file taken out of a BSA is no
  longer left installed.
- **Nolvus:** undoing a finished transfer works again, and a failed or
  cancelled one no longer leaves empty folders.

### Programs, plugins and windows

- Cancelling a question before a start (script extender, game version, Steam,
  Nolvus, blacklist) no longer shows an error.
- The main window opens on the monitor MO2 was last closed on, keeping its size
  and maximized state.
- A second program can no longer be started while the mods are still being
  prepared for the first.
- Answering "No" to restarting as administrator no longer shows a second error.
- A failure to save the settings stops being reported once saving works again.
- Two programs that no longer exist are no longer taken for the same one.
- Fixed: a crash with a shortcut to a deleted program; a hang when a plugin
  waited for a program that didn't start; a crash when unloading or reloading a
  plugin.
- Start errors say when the working folder is missing.
- `--logs` now works without another command.
- LOOT no longer loses its last messages or shows empty warnings.
- Files blocked by Windows are also detected in MO2's subfolders.
- When extracting with WinRAR, nothing is taken through links pointing outside
  the folder.
- **Themes:** changing theme no longer flashes; the editor no longer hangs with
  names like the built-in ones.
- "Allow the write once" in the text viewer makes the file read-only again.
- When creating an instance, the default profile is preselected.
- Fixed Spanish texts and the description under a switch in Settings > Plugins.
- Leaving a fullscreen game that lowered the screen's resolution no longer
  leaves MO2's window drawn at the game's size.

### Games and tools

- **Elden Ring:** installing no longer fails when two INI files share a name;
  an archive with repeated folder names no longer loses its files.
- **BAIN wizard and configuration tool:** INI tweaks are written and merged
  correctly; UTF-8 INI files keep accents and special characters.
- **DDS preview:** fixed several formats that looked wrong or didn't open.
- Fixes for EA Desktop games (paths with accents), Blade & Sorcery, The
  Witcher, Darkest Dungeon, STALKER Anomaly, Subnautica, Kerbal Space Program,
  Master Duel, Microsoft Flight Simulator, Dark Messiah, Black & White 2, GTA
  Definitive Edition and Kingdom Come.

The same list is in the [changelog](https://github.com/ArialSenki/MO2-Revamped/blob/v1.1.0-beta.20/CHANGELOG.md).

MO2 Revamped is an independent community edition of Mod Organizer 2. It is not
affiliated with the Mod Organizer 2 team, Wabbajack, Nexus Mods, Nolvus, CD PROJEKT RED,
Larian Studios, FromSoftware or Bandai Namco Entertainment.
