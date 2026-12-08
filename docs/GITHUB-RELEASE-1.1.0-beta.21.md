MO2 Revamped 1.1.0 beta 21 is the **newest version**, still a beta. It comes
after beta 20:

- **Baldur's Gate 3:** mods put in the game's folders for real (no virtual file
  system), mods from the game's own mod manager and mod.io with update arrows,
  load order by dependencies and pak conflicts.
- A **faster virtual file system** with long mod lists, and MO2 now starts with
  **Faster USVFS or Parallel USVFS** in place of its own.
- **Linux:** MO2 starts under **Wine and Proton** again (beta 20 closed as its
  window opened there).
- **Auto assign categories** says which mods it skipped and why; category lists
  in alphabetical order.
- Mods whose Nexus page keeps an older version than their file no longer show
  as newer than on Nexus.
- A content icon for script extender data (Dynamic String Distributor and the
  like), and **Russian** for every text MO2 Revamped added.

## Download

- `MO2-Revamped-Setup-1.1.0-beta.21.exe`: run it and choose **Update MO2
  Revamped** to keep an existing installation and its data, or **Install MO2
  Revamped** for a new one.
- `SHA256SUMS.txt`: checksum of the installer.

The installer is not digitally signed, so Windows SmartScreen may warn about it.

## Baldur's Gate 3: real deployment and mod.io

- **The mods are put in the game's folders for real** instead of through the
  virtual file system. MO2 links (or, on another drive, copies) the profile's
  files where the game looks for them and gives everything back a couple of
  seconds after the game closes. "Deployed" next to Run shows while they are in
  place and gives them back on a click. Every step is written down first, so
  after a crash MO2 gives everything back the next time it opens (or with
  `--restore-deploy`). `deployment=classic` in an instance keeps the virtual
  file system.
- **Mods the game's own mod manager installed** become mods of the profile,
  named as their `meta.lsx` says. A setting chooses whether to ask, add them,
  leave them in Overwrite or move them to the Recycle Bin.
- **mod.io:** with your read-only mod.io key (Settings > Plugins), those mods get
  their page, category and summary, and update arrows like Nexus mods.
  Removing one reminds you to unsubscribe in the game, or it comes back.
- **BG3 Mod Manager:** BG3 Tools imports its load orders and exports or imports
  a shared profile; missing mods get a search on Nexus Mods and mod.io.
- **Load order by dependencies, and pak conflicts** in the mod's Conflicts tab.
- **Script Extender errors** of a start are in MO2's log and the problem list.

## Virtual file system

- **Faster USVFS and Parallel USVFS:** MO2 stopped with "procedure entry point
  usvfsVirtualLinkDirectoriesStatic cannot be found". It now starts with them
  and links the mods one by one when those functions are missing.
- **Faster folder listings with long mod lists:** 22 to 64% faster in the
  benchmark; Nolvus (3665 mods) reached the main menu 1.7% sooner. Fixes for
  reused process ids, `subst` drives, 8.3 short names and x64 games on Windows
  on ARM.
- **A game could hang on its black start screen** with mods that hook with
  MinHook (seen in Elden Ring with NativeTweaks). Fixed.
- "DLC:" and "Creation Club:" rows no longer keep another language's words.

## Linux (Wine and Proton)

Qt 6.12 needs a colour profile function and ICU converters that Wine 10 lacks,
so beta 20 closed as soon as its window opened under Wine and Proton. Beta 21
starts there, uses a sans font when Segoe UI is missing (Proton draws it with a
serif replacement), and shows the Nexus description and the number sign icons
correctly.

## Other changes

- **Auto assign categories** names the mods it left as they were: a Nexus
  category that none of your categories is linked to (with its number), or no
  Nexus category saved yet.
- **Versions:** when a Nexus page keeps an older version than its main file
  (page 5.0.0, file 5.0.1), the installed file's version counts as the newest.
- **Category lists in alphabetical order** in the Categories menu and filters.
- **Bethesda games:** a mod with only data in the script extender's plugin
  folder (Dynamic String Distributor's JSON) has its own content icon.
- **Russian** for every text MO2 Revamped added (machine translation, checked
  by samples; corrections welcome).

The full list is in `CHANGELOG.md`.

## What was tried

On one Windows 11 PC:

- All C++ and Python test suites, on the final build.
- Baldur's Gate 3 started from MO2 to the main menu many times with builds
  made during this beta, with the Script Extender and Mod Configuration Menu;
  the real deployment also with a full run against a stand-in game folder
  (deploy, play, give back, crash recovery).
- The faster virtual file system in game: Nolvus to the main menu, Baldur's
  Gate 3 and Elden Ring (offline).
- Under Linux (WSL, Wine 10 and GE-Proton 11, no Steam): the virtual file system
  tests, and MO2 itself: main window with a Skyrim SE instance, mods read
  through the virtual file system, writes ending in Overwrite, clean exit.

Not tried: a game started from MO2 under Proton (needs Steam inside Linux), a
real Windows on ARM PC, and long play sessions.
