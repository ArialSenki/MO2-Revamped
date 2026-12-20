# Nexus downloads and notifications

[Base branch snapshot](https://github.com/ArialSenki/MO2-Revamped/tree/07cfd27a3d422b2f412a89eecf586a49e3b615d3) · [Development source](https://github.com/ArialSenki/MO2-Revamped/tree/v2.0.0-dev.1) · [Published builds](https://github.com/ArialSenki/MO2-Revamped/blob/main/HISTORY.md) · [Español](#en-español)

This review brings selected changes from 2.0.0-dev.1 to the beta 22 work in progress. It keeps the existing installer, deployment code and version numbers. The downloads on the release page have not changed.

## What to check

- [#2](https://github.com/ArialSenki/MO2-Revamped/issues/2) and [#6](https://github.com/ArialSenki/MO2-Revamped/issues/6). Install two **different** files from one Nexus page, with and without **Install without asking**. The second download should offer its own entry title when the file ID and title are present. Reinstall that exact file and check that it keeps a custom local name. Backups must not count as separate matches. A genuine folder collision can still prompt for a decision.
- [#3](https://github.com/ArialSenki/MO2-Revamped/issues/3). Open a profile with no notifications, then one with a missing master. The toolbar bell shows a count when there are notifications and caps it at `99+`.
- [#4](https://github.com/ArialSenki/MO2-Revamped/issues/4). Let validation time out, then retry. The expired request is cancelled after disconnecting its own callbacks. A pending sign-in ignores late events once cancelled. A slow connection can still time out.
- [#5](https://github.com/ArialSenki/MO2-Revamped/issues/5). Compare an installed version of `1.0` against `0.0` and check again after loading cached `0.0.0.0`. Both should be unknown. A real `0.1` should still compare as older and `1.2` as newer.

## Windows checks

Focused C++ tests on 20 December 2026 using MSVC, Qt and the repository’s test fixtures. Counts are assertions, including setup and related existing cases. The installer and the games were not run.

| Suite | Coverage | Passed | Failed |
| --- | --- | ---: | ---: |
| `organizercore_test` | Installation, download naming, queue | 98 | 0 |
| `fluentmainwindow_test` | Toolbar and rendered notification counts | 148 | 0 |
| `nexus_test` | Local server, retries, validation, sign-in state, errors and queue | 168 | 0 |
| `modinfo_test` | Metadata, cache, real and placeholder versions | 605 | 0 |

The download tests use a simulated installer. They check proposed names and reinstalls. Both interactive modes still need a full UI pass with real downloads. Steam Deck with Proton Experimental and a live Nexus connection also need separate checks.

## En español

Esta rama aplica a la beta 22 en preparación las correcciones de la 2.0 relacionadas con los informes 2 a 6. Distingue archivos de una misma página de Nexus, conserva nombres personalizados al reinstalar, devuelve el contador a la campana y cancela las solicitudes de validación caducadas. Los datos de versión que solo contienen ceros se tratan como desconocidos.

Pasaron 1.019 comprobaciones en Windows. Las pruebas usan datos locales y un instalador simulado. Falta probar los dos modos de instalación desde la interfaz con descargas reales y comprobar los tiempos de espera en Steam Deck con Proton Experimental. Las versiones publicadas siguen intactas.
