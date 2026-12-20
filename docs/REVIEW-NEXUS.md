# Nexus downloads and notifications

[Base branch snapshot](https://github.com/ArialSenki/MO2-Revamped/tree/07cfd27a3d422b2f412a89eecf586a49e3b615d3) · [Development source](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.0-dev.1) · [Published builds](https://github.com/ArialSenki/MO2-Revamped/blob/main/HISTORY.md)

This review brings selected changes from 2.0.0-dev.1 to the beta 22 work in progress. It keeps the existing installer, deployment code and version numbers. The downloads on the release page have not changed.

## What to check

- [#2](https://github.com/ArialSenki/MO2-Revamped/issues/2) and [#6](https://github.com/ArialSenki/MO2-Revamped/issues/6). Install two **different** files from one Nexus page, with and without **Install without asking**. The second download should offer its own entry title when the file ID and title are present. Reinstall that exact file and check that it keeps a custom local name. Backups must not count as separate matches. A genuine folder collision can still prompt for a decision.
- [#3](https://github.com/ArialSenki/MO2-Revamped/issues/3). Open a profile with no notifications, then one with a missing master. The toolbar bell shows a count when there are notifications and caps it at `99+`.
- [#4](https://github.com/ArialSenki/MO2-Revamped/issues/4). Let validation time out, then retry. The expired request is cancelled after disconnecting its own callbacks. A pending sign-in ignores late events once cancelled. A slow connection can still time out.
- [#5](https://github.com/ArialSenki/MO2-Revamped/issues/5). Compare an installed version of `1.0` against `0.0` and check again after loading cached `0.0.0.0`. Both should be unknown. A real `0.1` should still compare as older and `1.2` as newer.

## Windows checks

I ran these C++ tests on Windows with MSVC, Qt and the test fixtures in the repository. The first pass covered the reported issues. The second added different scenarios for profiles, downloads, the network and interrupted installs. The counts include setup assertions.

| Suite | Coverage | Passed | Failed |
| --- | --- | ---: | ---: |
| `organizercore_test` | All 29 groups, including suggested names, reinstalls, the queue, profiles and file handling | 788 | 0 |
| `fluentmainwindow_test` | Toolbar and rendered notification counts | 148 | 0 |
| `nexus_test` | All 25 groups against a local test server, including retries, validation and the file name dialog | 895 | 0 |
| `modinfo_test` | Metadata, cache, real and placeholder versions | 605 | 0 |
| `installationmanager_test` | 18 additional scenarios, including extraction, layout, replacement failures and interrupted merges | 217 | 0 |
| `installslots_test` | Temporary folders, backup names, replacement and merge leftovers | 60 | 0 |
| **Total** | **Six suites** | **2,713** | **0** |

The core tests check the name passed to a simulated installer. The installation manager tests use real test ZIPs with a simulated host and plugins. I used temporary profiles and local test services. These checks cover separate parts of the process.

The full app still needs a pass with two real downloads in each confirmation mode. Steam Deck with Proton Experimental and a live Nexus connection also need separate checks. I didn’t run the game or the MO2 setup program.
