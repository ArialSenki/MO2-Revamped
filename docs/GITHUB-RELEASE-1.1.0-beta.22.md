MO2 Revamped 1.1.0 beta 22 is the **newest version**, still a beta. It comes
after beta 21 and brings one change:

- **Baldur's Gate 3:** a switch to choose between mods put in the game's folders
  for real and the virtual file system.

## Download

- `MO2-Revamped-Setup-1.1.0-beta.22.exe`: run it and choose **Update MO2
  Revamped** to keep an existing installation and its data, or **Install MO2
  Revamped** for a new one.
- `SHA256SUMS.txt`: checksum of the installer.

The installer is not digitally signed, so Windows SmartScreen may warn about it.

## Baldur's Gate 3: the switch

Beta 21 started putting the mods in the game's folders for real, and going back
to the virtual file system meant writing `deployment=classic` in the instance's
`ModOrganizer.ini` by hand. Now it is in Settings > Workarounds: **Put the mods
in the game's folders for real**.

- On by default, as in beta 21. Off, the game starts on the virtual file system.
- It applies from the next start.
- An instance that already has `deployment=classic` shows it off and keeps it.
- With Root Builder on, the virtual file system is always used.

## What was tried

On one Windows 11 PC:

- The C++ and Python tests.
- The switch in MO2 itself, with a stand-in for Baldur's Gate 3: on, the mods
  are put in the game's folders and taken back; off, the game starts on the
  virtual file system and nothing is put there; on again, as before.

Not tried: the switch with the real Baldur's Gate 3.

The full list is in `CHANGELOG.md`.
