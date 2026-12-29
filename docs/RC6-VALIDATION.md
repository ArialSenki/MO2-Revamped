# 2.0.0-rc.6 · Release checklist

Base commit `4247e06862a636d56b9581b53e47492cf535cca5` (v2.0.0-rc.5). Keep the shared version at 2.0.0-rc.6 and use Linux Dev Preview 1 as the platform label. Keep the two downloads separate. Do not mark the release as latest or stable.

## Evidence from Linux

- Tested in isolated prefixes with native Steam and Proton Experimental. The installer verified 1,792 files and created test prefixes for Skyrim SE and Fallout New Vegas. Run `python3 -B source/revamped/installer/linux/test_install.py` for the installer suite.
- Checked upgrade, rollback and repeat upgrade with sample mods, downloads, profiles, configuration, overwrite and third-party files. A mod added after updating survived rollback. Keep the prefix and its version store together.
- On Openbox at 1280 × 800, three restore/maximize cycles per game passed at 110% for New Vegas and 125% for Skyrim with a 48 px panel. Three more button cycles passed on New Vegas. Aetheris and Gamescope bypass the new Wine frame.
- Gamescope 3.17.4 displayed both main windows in isolated Xwayland sessions. Steam's offline gamepad interface retained focus while waiting for credentials. No authenticated Gaming Mode run or physical Deck test.
- The unsigned test packages reuse RC.5 components. The program was rebuilt under Proton. Packaging checks do not establish native Windows compatibility.

## Next session, in order

1. **Windows RC.6** — Build from a clean checkout with the documented Windows toolchain. Verify the version header, setup metadata and payloads, then check Windows 10/11 prerequisites including x86, installation, upgrade and restore. Check native window controls, Nexus TLS and FOMOD installation with separate instance folders.
2. **Linux Dev Preview 1** — Package the same verified setup with the Linux wrapper. Retain the prior installer manifests for migration. Repeat the clean install, upgrade, interrupted update and rollback on a second desktop distribution. Check X11, Wayland/Xwayland and Aetheris. Verify the per-game Proton prefix, Nexus login, cold-start Firefox nxm routing, SKSE/xNVSE, a save and a reload on the final pair of builds.
3. **Steam Deck** — Test a Steam library launch from an authenticated session on hardware. Check dialog focus, controller navigation, the keyboard, suspend/resume and returning from a game. Keep Gaming Mode experimental until verified.
4. **Distribution** — Regenerate SHA256SUMS.txt after the final builds. Verify both downloaded files against it. Use the prerelease tag v2.0.0-rc.6 and the platform labels in [the release notes](GITHUB-RELEASE-2.0.0.md). Keep the stable channel unchanged. Review the Windows candidate independently of Linux readiness.

## Next session · 27 December 2026

RC.6 is already published on GitHub at [a6ea4e1](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.6). The build and distribution steps above apply to the next candidate. Preserve the published files, hashes and tag. Use a new version if the binaries change.

- [ ] **Distribution first** — Confirm both public Nexus files, download categories, scanner results and platform changelog. Retain the previous stable recommendation. Compare the extracted binaries with the published GitHub files. Check the in-app update notice on beta and development channels.
- [ ] **Windows gate** — Complete step 1 above, including the x86 runtime, Schannel, restore and FOMOD regression on clean native machines. Record exact OS builds and results before deciding on stable.
- [ ] **Linux desktop** — Complete step 2. Verify new and existing instances, mixed Proton versions, Firefox with MO2 open and closed, and Nexus authentication after restarting. Exercise UIO and SkyUI, script extenders, save/load, windowed, fullscreen and borderless modes. Check multi-monitor restore, translated plugin dialogs, icons and duplicate download notices.
- [ ] **Recovery** — Retest the published archive with modified local files, a full disk and abrupt termination on disposable test data. Verify profile order, INIs, mods added after updating, downloads and saves after rollback. Document version-store disk usage and recovery steps.
- [ ] **Gaming Mode** — Complete step 3. Record the device, SteamOS build, Proton version, input method, dialog focus and results at 1280 × 800. Keep experimental status while these checks remain open.
- [ ] **Next candidate** — Remove remaining RC.5 packaging dependencies, verify build provenance and signing status, update notices and checksums, and repeat the two-platform release checklist. Keep Linux maturity independent of the Windows stable decision.
