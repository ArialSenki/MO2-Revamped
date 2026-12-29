# MO2 Revamped 2.0.0-rc.7 — Windows x64 test build

RC.7 is worth testing if you update an existing installation, use third-party plugins or manage several instances. If RC.6 works well for you, you can wait for the next stable release.

## Download and rollback

Download **MO2-Revamped-Setup-2.0.0-rc.7.exe** and compare its SHA-256 with **SHA256SUMS.txt** in the [release assets](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7). The installer is unsigned. Back up profiles, mods, downloads and saves. Close MO2 and select your existing installation to update it. The same installer supports general and isolated Elden Ring installations.

To roll back, choose **Restore previous backup** before the next update. If a file is locked, close the program using it and retry Restore before updating or uninstalling. See the [installation and recovery guide](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-rc.7/docs/user-guide/installing-and-updating.md).

## Changes since RC.6

- **Local edits.** Setup warns when a package replaces a modified file or a third-party plugin. Before another update or a keep-data uninstall discards the backup, setup saves identified edits it cannot restore in place under `%LOCALAPPDATA%\MO2 Revamped Installer\preserved-edits`. If another version already exists there, move the file named in the warning somewhere safe and retry.
- **Recovery.** Restore handles long paths and files locked during an update. Cleanup keeps unidentified backups for manual review when it cannot verify installation records, including after a move. Restore reports which Windows uninstall entry actually changed. The protected uninstaller releases its original location for reinstalls.
- **Prerequisites.** Setup checks the architecture of Visual C++ runtime files, including x86 dependencies for 32-bit games. Silent setup returns `3` if files were copied but a required runtime is missing. Install the missing redistributable and rerun setup before starting MO2.
- **Multiple instances.** Instances share the daily GitHub release check. Stale notices are dismissed and delayed replies no longer bring them back after checks are disabled. The Nexus link test is available again. The NXM handler rereads Chrome settings before saving protocol changes.
- **Plugins and translations.** Plugin exclusions and session skips survive case-only filename changes. The Windows package includes Qt Multimedia translations, repairs the Kazakh catalog index and excludes retired Python modules. The bundled runtime uses Python 3.12.15 and OpenSSL 3.5.9.
- **Packaging and tests.** The build checks Windows version resources and the Qt setup version, verifies upstream runtime files, and adds regression tests for FOMOD loading, profile navigation and recovery.

## What was tested

Pre-release validation on Windows 11 used disposable Sandbox installations and synthetic data. It covered both editions, elevated setup with and without Visual C++, blocked files, long paths, restore and keep-data uninstall. FOMOD navigation was checked in separate test instances. These checks used development builds before the RC.7 version change.

## Known limitations

Only the latest update is available for automatic rollback. Older records may lack the information needed to identify an edit. Save changes separately before choosing **Remove everything**. Windows 10, online prerequisite installation, live Nexus authentication and real game launches remain unverified for this candidate.

[Compare RC.6 and RC.7](https://github.com/ArialSenki/MO2-Revamped/compare/v2.0.0-rc.6...v2.0.0-rc.7) · [Report an issue](https://github.com/ArialSenki/MO2-Revamped/issues) with your Windows version, installation type, steps and redacted logs.
