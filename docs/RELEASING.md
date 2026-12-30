# Releasing

What a release needs so that the update notice in MO2 Revamped tells users
about it correctly. The build itself is described in [BUILDING.md](BUILDING.md),
and what was checked for each release goes in [RELEASE-AUDIT.md](RELEASE-AUDIT.md).

## Linux packages

The Linux installer has its own version. Set `VERSION` in
`source/revamped/installer/linux/install.py` and use the same value in the
`linux-version.txt` override. The editor reads that marker under Proton.
For Linux 1.0.0 RC.1, the package version is `1.0.0-rc.1` and the prerelease
tag is `linux-v1.0.0-rc.1`. Keep the Windows compatibility version unchanged.
Check the Linux archive on a native filesystem and publish it separately from
the Windows installer. Use the [Linux recipe](../source/revamped/installer/linux/README.md).

## Windows version

The version is written in four places, and they must agree:

- `source/modorganizer/src/revampedversion.h`: `MO2R_VERSION_STRING`, built into
  `ModOrganizer.exe`. The update check compares GitHub's releases with it.
  `ModOrganizer.exe`'s file version stays the one of the Mod Organizer 2 it is
  based on (2.5.2), so it can't be used for this.
- `source/revamped/installer/Build-Release.ps1`: `$version`, which names the
  setup.
- `source/revamped/installer/AssemblyInfo.cs`: the setup's own version and
  description.
- `source/revamped/installer/app.manifest`: the setup's `assemblyIdentity`.

Change them all, then rebuild `ModOrganizer.exe`. `Build-Release.ps1` refuses to
package when the header or the executable names another version.

The same header holds the Nexus page: `MO2R_NEXUS_PAGE_URL`, which the notice
links to, and `MO2R_NEXUS_DOMAIN`/`MO2R_NEXUS_MOD_ID` (site/2612 in Modding
Tools), which the endorse button endorses. `MO2R_NEXUS_SSO_SLUG` stays empty
until Nexus registers MO2 Revamped's own sign-in.

## Check the test runtime

When testing a Windows candidate with a prebuilt uibase, pass the candidate's
payload manifest to the coverage script. A different uibase.dll can change
what happens when a profile file is locked. Use the import library from the
corresponding build. The check compares the DLL against the manifest before
preparing the output directory and again after copying it.

```powershell
./source/revamped/tests/cpp/coverage.ps1 -Only organizer -OnlyTests profile_test -PrebuiltUibase $runtimeDir -PayloadManifest $manifestPath -Out $newTestDir
```

Use a fresh output directory for each candidate. The manifest is the JSON
file containing the release's list of files and SHA-256 digests.

## Tag and channel

The GitHub tag is the version with a `v` in front, and its suffix says who hears
about the release:

| Tag | Channel | Who is told |
|---|---|---|
| `v1.2.0` | stable | everyone |
| `v1.2.0-beta.1`, `v1.2.0-rc.1` | beta | those on the beta or development channel |
| `v1.2.0-alpha.1`, `-dev.1`, `-devel.1`, `-test.1`, `-preview.1`, `-nightly.1` | development | only those on the development channel |

Mark betas and development builds as pre-releases on GitHub. A pre-release
without one of these suffixes counts as a beta. Drafts are never shown.

Until a user picks a channel in Settings, General, Updates, it follows the
version they run: a stable build hears of stable releases, a beta build of
betas too, a development build of everything. Development builds sort before
the betas and the release they lead to, so `1.2.0-dev.3` is older than
`1.2.0-beta.1`, and `beta.10` is newer than `beta.9`.

## Release notes

The notice shows the GitHub release's text as a changelog, so keep its shape:

- A short summary first, as one paragraph.
- `##` sections. `## Download` is not shown (the notice says how to update), nor
  a closing paragraph that starts with "MO2 Revamped is an independent".
- Points as `- **Title**: text` (or numbered, `1.`); a point may continue on
  indented lines. Nested points show as points of their own, not indented.
- `**bold**`, `` `code` ``, `[links](https://...)` and bare web addresses are
  shown as such. An image shows as its text, and HTML, tables and code blocks
  show as plain text, so leave them out. Only web links open.

The other sections, such as `## Highlights` and `## Known issues`, are shown
with their titles, in English, as written.

## How often MO2 asks

MO2 requests up to 100 releases in a single page. It reuses a successful
response for 24 hours. Instances coordinate requests through a shared lock
and store the response in
`update-releases.json` beside the global settings file
(`MO2-Revamped-Global.ini`, or `EldenRingOnly.ini` in the Elden Ring-only
edition). If a check fails, MO2 can use an older copy and retry at the next
check. Older releases beyond that page are not searched. For a development
build without a visible publication date, only newer development builds
are offered. To refresh the list on a test PC, delete that file. To
test without publishing anything, see `MO2_REVAMPED_UPDATE_TEST` in
[DIAGNOSTICS.md](DIAGNOSTICS.md).

## The first release with the notice

Versions up to 1.1.0-beta.3 can't tell their users about a new release: their
check compared GitHub's tags with 2.5.2. Say in the notes of the first release
that has the notice, and on Nexus, that users of earlier versions update by
hand once; after that, MO2 tells them.

## Platform notes for GitHub and Nexus

Use [the release template](RELEASE-TEMPLATE.md) for each publication. The [RC.6 notes](GITHUB-RELEASE-2.0.0.md) provide a worked example. Write in English, with impersonal headings such as **What was tested** and **Known limitations**. Keep the opening short and practical. Lead with the upgrade decision, use brief platform-specific bullets, and link longer instructions. Use a warm, professional tone. Describe observable changes directly. Omit first-person narration, authorship commentary and internal drafting details.

1. Compare both tags. Separate Windows changes from Wine and Proton behavior in the release and CHANGELOG.md. Identify the previous version and the upgrade decision for each platform. Remove unused placeholders and sections.
2. Keep the two downloads separate. A shared version does not imply equal platform maturity. Put the platform, architecture and test status in the file listing. Never promote a preview to the stable channel.
3. On Nexus, use a separate clearly labeled file per platform. Preserve the existing recommended stable download. Explain extraction, installation and rollback in the file descriptions and mirror the platform changes in the changelog. Calculate hashes per archive if the packages differ from GitHub.
4. Verify the public title, channel, links, filenames and hashes. Record tested scenarios and remaining work in the release checklist. Copy the final public notes into docs and preserve the original release tag.

## Check the download path

1. Compare the tag, installer version, `MO2R_VERSION_STRING`, filenames, release title, channel and checksum list. Check the update notice with a local fixture.
2. Open the tagged README and changelog before publishing. Watch for links to a previous installer or a draft heading.
3. For the primary download, compare the `source/` and `licenses/` tree IDs on `main` with the tag. Keep the English and Spanish guides, [history](../HISTORY.md), issue form and supported games aligned. Link development builds to their own source.
4. Open the project as a signed-out visitor. Follow the installer, checksum and source links. Verify the downloaded bytes against the checksum. Record which games, platforms and [reported cases](KNOWN-ISSUES.md) were tested and which still need a device check.
