# Native Windows FOMOD regression probe

The probe calls the packaged XML installer through IPluginInstallerSimple with
disposable IOrganizer, IInstallationManager and IModInterface implementations.
Its real dialogs run on a private Windows desktop. It invokes Qt button methods
inside its own process. It never sends keyboard or mouse input to the desktop.

## Build and create two fresh instances

Use an x64 MSVC developer environment, the Windows SDK, the matching Qt MSVC
SDK and Python 3.12. Use trusted extracted runtime files from the same revision
as the uibase headers. Keep the build short enough for nested archive paths.
Set the following variables to absolute paths. The build directory must be new.

~~~powershell
$probe = Join-Path $repo 'source\revamped\tests\stability\fomod_native'
& "$probe\Build-FomodProbe.ps1" -Runtime $runtime -Qt $qt -Build $build -Python $python -Run run1
~~~

This command only compiles and creates fixtures. It derives the import library
from uibase.dll using dumpbin and lib. Neither the source tree nor the runtime
needs to be writable. Any unimplemented call in a generated stub fails the run.

## Run on a private Windows desktop

~~~powershell
& $python -B -I "$probe\run.py" --build $build --runtime $runtime --run run1
if ($LASTEXITCODE) { throw 'FOMOD regression failed' }
~~~

The launcher creates or opens MO2_Pruebas without switching desktops. It
keeps the handle open while testing both instances at 125% Qt scaling. It
places temporary files in the new build folder and launches only probe.exe
on that desktop. Each process must finish within 90 seconds. The native
probe checks its desktop and the visible input desktop before creating
QApplication. Exit code 7 indicates incorrect arguments or failed isolation.
The Python verifier runs after each process. Do not start the probe by hand
on the interactive desktop if isolation cannot be guaranteed.

The first instance tests recognition, priority changes, incomplete extraction,
rejection of a relative path, two successive installs and the nested preview.
Three extra fixtures exercise the 16 MiB ModuleConfig.xml and 4 MiB info.xml
limits at the boundary and one byte over. They also check recovery when a
wrong encoding declaration shares its line with the root element. These
fixtures use the plugin's collection preset to run without a wizard.
The second cancels after choosing Blue and Gold. It reopens the wizard, goes
back, switches to Red and Silver and checks the conditional bonus. The Python
verifiers check the installed files and compare SHA-256 snapshots of the other
instance. Use a fresh build directory per run.

The plugin selects and renames files in the tree. The fixture extracts the
generated ZIPs, serves the requested files to the plugin and writes the returned
tree, meta.ini and modlist.txt. This covers the packaged installer dialog and
selection logic. Full MO2 archive extraction and profile persistence require
a separate application test. Loading the two copies directly also leaves the
organizer's automatic fallback selection untested.
