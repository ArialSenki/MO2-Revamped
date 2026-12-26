# Wine and Proton UI checks

Run `bash source/revamped/tests/qt/check-wine-ui.sh` from the repository root on Linux with Qt 6.10 or later, the Qt SVG and offscreen plugins, pkg-config, a C++20 compiler and GNU coreutils.

The test builds the real theme resolver with a temporary logging stub. It tests Qt startup options with and without simulated Wine detection, checks the wizard style and decodes each SVG referenced by the two stock stylesheets. The setup snapshots run against an empty backend. These tests do not compile ModOrganizer.exe, start a game or exercise the Windows installer engine.

## Release verification

Build ModOrganizer.exe and nxmhandler.exe from the same checkout. Use those binaries as inputs to the regular release build described in [the installer instructions](../../installer/README.md). Reusing the stock RC.5 binaries would omit the changes. No custom Python module, launcher, font package or desktop rule is required by these changes.

1. In a clean Proton prefix, install into a path containing spaces. Confirm the x86 VC runtime installs and that setup uses a temporary work folder. Start the rebuilt executable directly with no UI overrides. Check the first instance wizard at 610 × 490, then the main window at 1228 × 693 and 1808 × 1018.
2. Check the arrows on Run, Profile, Program and sorting, the conflicts switch, the context menu and an XML FOMOD. Change themes and check their colors. Check that the NXM registration prompt honors an explicit light preference. Test a prefix without Z: or Noto Sans as well.
3. Confirm that 110% is only the initial Wine scale. Save 100%, restart, and repeat with a user-supplied QT_SCALE_FACTOR. Child applications should not inherit defaults supplied by MO2.
4. On native Windows, check the normal installation and elevated path protections, 100% initial scale, Segoe UI, the existing fixed wizard size and both system themes. Confirm that the install/update/restore flow still works on a test copy.
