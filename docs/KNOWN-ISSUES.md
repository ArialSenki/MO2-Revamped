# Reports by build

[RC.7 testing and limitations](https://github.com/ArialSenki/MO2-Revamped/releases/tag/v2.0.0-rc.7) · [Compare downloads](../README.md#which-version-should-i-use) · [Version history](../HISTORY.md)

A closed issue can still affect an older build. Here is what to look for in **1.1.0-beta.21** and what changed in **2.0.0-dev.1**. The latter is an unstable Windows test build. Keep it separate from your regular installation.

The [review branch](https://github.com/ArialSenki/MO2-Revamped/blob/review/beta22-nexus-and-notifications/docs/REVIEW-NEXUS.md) tests fixes for reports #2–#6 on the beta 22 work in progress. These changes are still under review. The published beta 21 installer is unchanged.

### Several files from one Nexus page · [#2](https://github.com/ArialSenki/MO2-Revamped/issues/2) and [#6](https://github.com/ArialSenki/MO2-Revamped/issues/6)

On beta 21, installing a second file from the same mod page can suggest the name of the first mod. This also happens with the confirmation dialog open. For example, a standalone patch can be offered under the name of the main mod.

- Turn off **Install without asking**. Check the proposed name for each file.
- If the author says the files are separate mods, give each a distinct name. Cancel an unexpected merge or replacement. Some updates are meant to overwrite the original, so check the author's instructions first.
- [Beta 21](https://github.com/ArialSenki/MO2-Revamped/blob/v1.1.0-beta.21/source/modorganizer/src/organizercore.cpp#L1421-L1430) looks for an existing mod by page. [Dev.1](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-dev.1/source/modorganizer/src/organizercore.cpp#L1455-L1494) also checks file IDs and entry titles. A missing ID or title can still lead to a fallback name. Check it before continuing.

### Notification bell · [#3](https://github.com/ArialSenki/MO2-Revamped/issues/3)

[Beta 21](https://github.com/ArialSenki/MO2-Revamped/blob/v1.1.0-beta.21/source/modorganizer/src/fluentmainwindow.cpp#L534-L565) shows a dot. Open the bell to see the list. [Dev.1](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-dev.1/source/modorganizer/src/fluentmainwindow.cpp#L534-L574) draws a count up to 99 and then `99+`.

### Nexus timeouts on Steam Deck · [#4](https://github.com/ArialSenki/MO2-Revamped/issues/4)

The report concerns Proton. A connected account can still have a request time out. [Dev.1](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-dev.1/source/modorganizer/src/nxmaccessmanager.cpp#L738-L752) cleans up an expired validation request before retrying. The original Steam Deck setup still needs a device test. See the [Wine and Proton notes](user-guide/linux-wine-proton.md). Include the Proton version and the operation that timed out in a report. Keep your API key private.

### “Older on Nexus” · [#5](https://github.com/ArialSenki/MO2-Revamped/issues/5)

Check the **file** version on Nexus as well as the version at the top of the mod page. An unknown value such as `0.0` can be misleading. [Dev.1](https://github.com/ArialSenki/MO2-Revamped/blob/v2.0.0-dev.1/source/modorganizer/src/modinforegular.cpp#L28-L31) treats an all-zero comparison value as unknown. Other differences between file and page versions can be genuine. Verify the file name and the author's notes before downgrading.

### Source behind the releases · [#1](https://github.com/ArialSenki/MO2-Revamped/issues/1)

The source directory on `main` now matches beta 21. For any other release, follow its version in the [history](../HISTORY.md). Older tags keep their original README and changelog, even where those still mention an earlier release.
