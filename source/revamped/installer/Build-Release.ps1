param(
    # Extracted Mod.Organizer-2.5.2.7z, or its subset in third-party-runtime.sha256
    [Parameter(Mandatory = $true)]
    [string]$RuntimeDirectory,
    [Parameter(Mandatory = $true)]
    [string]$OrganizerExecutable,
    # nxmhandler.exe built from source/nxmhandler (the Fluent handler window)
    [Parameter(Mandatory = $true)]
    [string]$NxmHandlerExecutable,
    # the stage Build-UpstreamPlugins.ps1 makes from source\upstream: uibase, the
    # plugins, plugin_python, archive, lootcli and helper replace the copies the
    # runtime carries from Mod Organizer 2.5.2
    [Parameter(Mandatory = $true)]
    [string]$UpstreamStageDirectory,
    [Parameter(Mandatory = $true)]
    [string]$ZigPath,
    [Parameter(Mandatory = $true)]
    [string]$OpenSslRuntimeDirectory,
    [Parameter(Mandatory = $true)]
    [string]$PythonRuntimeDirectory,
    [Parameter(Mandatory = $true)]
    [string]$OutputDirectory,
    [Parameter(Mandatory = $true)]
    [string]$QtSdkDirectory,
    # the official Qt 6.12.0 msvc2022_64 with Qt WebEngine 6.140.0: MO2's Qt
    # runtime comes from it (Copy-QtRuntime.ps1), not from the runtime folder
    [Parameter(Mandatory = $true)]
    [string]$QtRuntimeDirectory,
    [string]$CscPath = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe",
    # a CPython 3.12 that compiles the Python plugins to the bundled
    # interpreter's bytecode (its magic number is checked against pythoncore.zip)
    [string]$PythonExecutable = (Join-Path $env:ProgramFiles 'Python312\python.exe')
)

# cov-exclude-begin: top level of the script: the release build itself (compiles the Qt installer, the bridge and the me3 DLL, stages and packs the payloads, compiles the installers); never run by the tests
$ErrorActionPreference = 'Stop'
$version = '2.0.2'
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..'))
$runtimeRoot = [System.IO.Path]::GetFullPath($RuntimeDirectory).TrimEnd('\')
$organizerPath = [System.IO.Path]::GetFullPath($OrganizerExecutable)
$nxmHandlerPath = [System.IO.Path]::GetFullPath($NxmHandlerExecutable)
$upstreamStageRoot = [System.IO.Path]::GetFullPath($UpstreamStageDirectory).TrimEnd('\')
$openSslRuntimeRoot = [System.IO.Path]::GetFullPath($OpenSslRuntimeDirectory).TrimEnd('\')
$pythonRuntimeRoot = [System.IO.Path]::GetFullPath($PythonRuntimeDirectory).TrimEnd('\')
$outputRoot = [System.IO.Path]::GetFullPath($OutputDirectory).TrimEnd('\')
$qtSdkRoot = [System.IO.Path]::GetFullPath($QtSdkDirectory).TrimEnd('\')
$qtRuntimeRoot = [System.IO.Path]::GetFullPath($QtRuntimeDirectory).TrimEnd('\')
# cov-exclude-end

function Test-QtVersionLiteral {
    param([byte[]]$Bytes, [string]$ProductVersion)
    # Both Qt executables store a separate UTF-16 literal. A substring check
    # would let a cached 2.0.0-rc.7 executable pass a 2.0.0 release build.
    $text = [Text.Encoding]::Unicode.GetString($Bytes)
    return $text.Contains("$([char]0)$ProductVersion$([char]0)")
}

# cov-exclude-begin: top-level release inputs
# the update notice compares GitHub releases with the version built into
# ModOrganizer.exe; a release whose header or executable still names the last
# one would tell its users to update to themselves
$versionHeader = Join-Path $repoRoot 'source\modorganizer\src\revampedversion.h'
if ((Get-Content -LiteralPath $versionHeader -Raw) -notmatch ('(?m)^\s*#define\s+MO2R_VERSION_STRING\s+"' + [regex]::Escape($version) + '"')) {
    throw "source\modorganizer\src\revampedversion.h does not name $version; update MO2R_VERSION_STRING and rebuild ModOrganizer.exe."
}
if (Test-Path -LiteralPath $organizerPath -PathType Leaf) {
    if (-not (Test-QtVersionLiteral -Bytes ([IO.File]::ReadAllBytes($organizerPath)) -ProductVersion $version)) {
        throw "$organizerPath was not built with MO2R_VERSION_STRING $version; rebuild it from this source."
    }
}

foreach ($path in @($runtimeRoot, $organizerPath, $nxmHandlerPath, $ZigPath, $openSslRuntimeRoot, $pythonRuntimeRoot, $qtRuntimeRoot, $CscPath, $PythonExecutable)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf) -and
        -not (Test-Path -LiteralPath $path -PathType Container)) {
        throw "Required build input was not found: $path"
    }
}
if (-not (Test-Path -LiteralPath $runtimeRoot -PathType Container)) {
    throw "The third-party runtime directory was not found: $runtimeRoot"
}
if (-not (Test-Path -LiteralPath $organizerPath -PathType Leaf)) {
    throw "The rebuilt ModOrganizer.exe was not found: $organizerPath"
}
if (-not (Test-Path -LiteralPath $nxmHandlerPath -PathType Leaf) -or
    [IO.Path]::GetFileName($nxmHandlerPath) -ine 'nxmhandler.exe') {
    throw "The rebuilt nxmhandler.exe was not found: $nxmHandlerPath"
}
# the upstream nxmhandler from the runtime would bring back the old window
if ((Get-Item -LiteralPath $nxmHandlerPath).VersionInfo.ProductName -notlike '*MO2 Revamped*') {
    throw "nxmhandler.exe is not the MO2 Revamped build from source\nxmhandler: $nxmHandlerPath"
}
# the upstream stage: every file its manifest lists, unchanged since it was
# built, from the source\upstream this checkout has
$upstreamManifestPath = Join-Path $upstreamStageRoot 'upstream-manifest.json'
if (-not (Test-Path -LiteralPath $upstreamManifestPath -PathType Leaf)) {
    throw "The upstream stage has no upstream-manifest.json; build it with Build-UpstreamPlugins.ps1: $upstreamStageRoot"
}
$upstreamManifest = Get-Content -LiteralPath $upstreamManifestPath -Raw | ConvertFrom-Json
if ($upstreamManifest.sourceChanged) {
    throw 'The upstream stage was built from uncommitted changes in source\upstream or source\usvfs; commit them and build it again.'
}
# cov-exclude-end

function Get-GitOutput {
    # git's own errors would stop the script with a bare "fatal:" line
    param([string[]]$Arguments)
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        $output = & git -C $repoRoot @Arguments 2>$null
        if ($LASTEXITCODE -ne 0) { return $null }
        return $output
    } finally {
        $ErrorActionPreference = $previous
    }
}

# cov-exclude-begin: top level of the script: the release build itself (compiles the Qt installer, the bridge and the me3 DLL, stages and packs the payloads, compiles the installers); never run by the tests
foreach ($sourceFolder in @('source/upstream', 'source/usvfs')) {
    $builtTree = Get-GitOutput @('rev-parse', "$($upstreamManifest.sourceCommit):$sourceFolder")
    $currentTree = Get-GitOutput @('rev-parse', "HEAD:$sourceFolder")
    if (-not $currentTree) {
        throw "This checkout is not a git repository with $sourceFolder committed; the upstream stage cannot be matched to it."
    }
    if (-not $builtTree -or $builtTree -ne $currentTree -or (Get-GitOutput @('status', '--porcelain', '--', $sourceFolder))) {
        throw "The upstream stage was built from another $sourceFolder than this checkout has; build it again."
    }
}
# Require every file in source\upstream\shipped-files.txt from the rebuilt stage.
$upstreamFiles = @(Get-Content -LiteralPath (Join-Path $repoRoot 'source\upstream\shipped-files.txt') |
    Where-Object { $_ -notmatch '^\s*(#|$)' } |
    ForEach-Object { ($_.Trim() -split '\s+', 2)[1].Replace('/', '\') })
$stagedFiles = @($upstreamManifest.files.PSObject.Properties | ForEach-Object { $_.Name.Replace('/', '\') })
if ($upstreamFiles.Count -eq 0 -or (Compare-Object $upstreamFiles $stagedFiles)) {
    throw 'The upstream stage does not have exactly the files source\upstream\shipped-files.txt lists; build it again.'
}
# the Python plugins are copied as they are on disk: only committed sources
if (Get-GitOutput @('status', '--porcelain', '--', 'source/mo2-python-plugins')) {
    throw 'source\mo2-python-plugins has uncommitted changes; commit them before building a release.'
}
foreach ($property in $upstreamManifest.files.PSObject.Properties) {
    $file = Join-Path $upstreamStageRoot $property.Name.Replace('/', '\')
    if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $property.Value) {
        throw "The upstream stage file $($property.Name) is missing or changed since it was built."
    }
}

if (-not (Test-Path -LiteralPath $openSslRuntimeRoot -PathType Container)) {
    throw "The OpenSSL runtime directory was not found: $openSslRuntimeRoot"
}
if (-not (Test-Path -LiteralPath $pythonRuntimeRoot -PathType Container)) {
    throw "The Python runtime overlay directory was not found: $pythonRuntimeRoot"
}
if (-not (Test-Path -LiteralPath $CscPath -PathType Leaf)) {
    throw ".NET Framework C# compiler was not found: $CscPath"
}
if (Test-Path -LiteralPath $outputRoot) {
    $existing = @(Get-ChildItem -LiteralPath $outputRoot -Force)
    if ($existing.Count -ne 0) {
        throw "Output directory must be new or empty; no files were changed: $outputRoot"
    }
} else {
    New-Item -ItemType Directory -Path $outputRoot | Out-Null
}

$running = Get-CimInstance Win32_Process -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -ieq 'ModOrganizer.exe' -and $_.ExecutablePath -and
        $_.ExecutablePath.StartsWith($runtimeRoot + '\', [System.StringComparison]::OrdinalIgnoreCase) }
if ($running) {
    throw "Close the MO2 instance running from the runtime directory before packaging: $runtimeRoot"
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$workRoot = Join-Path $outputRoot 'work'
$stageRoot = Join-Path $workRoot 'staging'
$releaseRoot = Join-Path $outputRoot 'release'
$buildRoot = Join-Path $workRoot 'build'
foreach ($directory in @($workRoot, $stageRoot, $releaseRoot, $buildRoot)) {
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
}

$sourceDir = Join-Path $repoRoot 'source\revamped\installer'
$sourceFiles = @(
    (Join-Path $sourceDir 'AssemblyInfo.cs'),
    (Join-Path $sourceDir 'Mo2RevampedSetup.cs'),
    (Join-Path $sourceDir 'InstallerText.cs'),
    (Join-Path $sourceDir 'InstallerBackend.cs'),
    (Join-Path $sourceDir 'VcRuntime.cs'),
    (Join-Path $sourceDir 'SafeFiles.cs')
)
$iconPath = Join-Path $repoRoot 'source\revamped\branding\MO2-Revamped.ico'
$manifestPath = Join-Path $sourceDir 'app.manifest'
foreach ($path in @($manifestPath) + $sourceFiles) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Installer source file was not found: $path"
    }
}
# the setup reads its own version from AssemblyInformationalVersion (the
# log, the downgrade warning, the version an update compares with)
$assemblyInfoText = Get-Content -LiteralPath (Join-Path $sourceDir 'AssemblyInfo.cs') -Raw
if ($assemblyInfoText -notmatch ('AssemblyInformationalVersion\("' + [regex]::Escape($version) + '"\)')) {
    throw "source\revamped\installer\AssemblyInfo.cs does not name $version in AssemblyInformationalVersion; update it."
}
$numericVersion = ($version -split '-')[0] + '.0'
if ((Get-Content -LiteralPath $manifestPath -Raw) -notmatch ('assemblyIdentity\s+version="' + [regex]::Escape($numericVersion) + '"')) {
    throw "source\revamped\installer\app.manifest does not name $numericVersion; update its assemblyIdentity version."
}
# cov-exclude-end

function Invoke-Compiler {
    param([string[]]$Arguments)
    $quoted = foreach ($argument in $Arguments) {
        '"' + $argument.Replace('"', '\"') + '"'
    }
    $start = New-Object System.Diagnostics.ProcessStartInfo
    $start.FileName = $CscPath
    $start.Arguments = [string]::Join(' ', [string[]]$quoted)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $process = [System.Diagnostics.Process]::Start($start)
    $stdout = $process.StandardOutput.ReadToEnd()
    $stderr = $process.StandardError.ReadToEnd()
    $process.WaitForExit()
    if ($stdout) { Write-Host $stdout.TrimEnd() }
    if ($stderr) { Write-Host $stderr.TrimEnd() }
    if ($process.ExitCode -ne 0) {
        throw "C# compiler failed with exit code $($process.ExitCode)."
    }
}

function Invoke-SetupCompile {
    param(
        [string]$OutputPath,
        [string[]]$Defines,
        [string[]]$Resources
    )
    $arguments = @(
        '/nologo', '/target:winexe', '/platform:anycpu', '/optimize+', '/debug-',
        '/langversion:5', '/reference:System.Windows.Forms.dll',
        '/reference:System.Drawing.dll', '/reference:System.Web.Extensions.dll',
        '/reference:System.IO.Compression.dll', '/reference:System.IO.Compression.FileSystem.dll',
        "/out:$OutputPath", "/win32manifest:$manifestPath"
    )
    if (Test-Path -LiteralPath $iconPath -PathType Leaf) {
        $arguments += "/win32icon:$iconPath"
        # every size of the icon for the Qt window and taskbar button, which
        # an icon read back from the executable would reduce to 32 px
        $arguments += "/resource:$iconPath,Mo2RevampedSetup.icon.ico"
    }
    if ($Defines.Count -gt 0) {
        $arguments += '/define:' + [string]::Join(';', $Defines)
    }
    $arguments += $Resources
    # the languages whose texts aren't in InstallerText.cs
    foreach ($texts in Get-ChildItem -LiteralPath (Join-Path $sourceDir 'texts') -Filter '*.json' -File) {
        $arguments += "/resource:$($texts.FullName),Mo2RevampedSetup.texts.$($texts.Name)"
    }
    if (-not (Test-Path -LiteralPath $script:qtRuntimeZip -PathType Leaf)) {
        throw "The Qt installer runtime archive was not built: $script:qtRuntimeZip"
    }
    if ($Defines -notcontains 'SETUP_WORKER') {
        $arguments += "/resource:$script:qtRuntimeZip,Mo2RevampedSetup.qt-runtime.zip"
    }
    $arguments += $sourceFiles
    Invoke-Compiler -Arguments $arguments
    if (-not (Test-Path -LiteralPath $OutputPath -PathType Leaf)) {
        throw "The compiler did not create the expected executable: $OutputPath"
    }
}

# The Qt window only starts this embedded worker. It never needs the path
# the user launched, even when running from Downloads. Embed the manifests
# in both programs but keep the large ZIPs in the outer package only.
function New-SetupBundle {
    param([string]$OutputPath, [string[]]$Defines, [string[]]$Resources)
    $worker = Join-Path $workRoot (([IO.Path]::GetFileNameWithoutExtension($OutputPath)) + '-worker.exe')
    $workerResources = @()
    foreach ($item in $Resources) {
        if ($item -cmatch '^/resource:(.+),(Mo2RevampedSetup\.(?:eldenring-)?payload\.zip)$') {
            $file = $Matches[1]
            $name = $Matches[2]
            $check = "$worker.$name.sha256"
            [IO.File]::WriteAllText($check, (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash, [Text.Encoding]::ASCII)
            $workerResources += "/resource:$check,$name.sha256"
        } else {
            $workerResources += $item
        }
    }
    Invoke-SetupCompile -OutputPath $worker -Defines (@($Defines) + 'SETUP_WORKER') -Resources $workerResources
    $workerHash = "$worker.sha256"
    [IO.File]::WriteAllText($workerHash, (Get-FileHash -LiteralPath $worker -Algorithm SHA256).Hash, [Text.Encoding]::ASCII)
    $outer = @($Resources) + @("/resource:$worker,Mo2RevampedSetup.worker.exe", "/resource:$workerHash,Mo2RevampedSetup.worker.sha256")
    Invoke-SetupCompile -OutputPath $OutputPath -Defines $Defines -Resources $outer
}

# cov-exclude-begin: builds the Qt installer interface with CMake, Ninja and MinGW's g++, deploys it with windeployqt and zips it; needs the Qt 6.10.3 MinGW kit and compiles
function Build-QtInstallerRuntime {
    $qtPrefix = Join-Path $qtSdkRoot '6.10.3\mingw_64'
    $qtBin = Join-Path $qtPrefix 'bin'
    $mingwBin = Join-Path $qtSdkRoot 'Tools\mingw1310_64\bin'
    $cmake = Join-Path $qtSdkRoot 'Tools\CMake_64\bin\cmake.exe'
    $ninja = Join-Path $qtSdkRoot 'Tools\Ninja\ninja.exe'
    $compiler = Join-Path $mingwBin 'g++.exe'
    $windeployqt = Join-Path $qtBin 'windeployqt.exe'
    foreach ($tool in @($qtPrefix, $cmake, $ninja, $compiler, $windeployqt)) {
        if (-not (Test-Path -LiteralPath $tool)) { throw "The Qt 6.10.3 MinGW kit is incomplete: $tool" }
    }

    $buildPath = Join-Path $buildRoot 'qt-installer'
    $deployPath = Join-Path $buildRoot 'qt-installer-runtime'
    $qtSource = Join-Path $sourceDir 'qtui'
    $oldPath = $env:PATH
    try {
        $env:PATH = "$mingwBin;$qtBin;$env:PATH"
        & $cmake -S $qtSource -B $buildPath -G Ninja `
            "-DCMAKE_PREFIX_PATH=$qtPrefix" `
            "-DCMAKE_MAKE_PROGRAM=$ninja" `
            "-DCMAKE_CXX_COMPILER=$compiler" `
            '-DCMAKE_BUILD_TYPE=Release' `
            "-DMO2R_VERSION=$version"
        if ($LASTEXITCODE -ne 0) { throw 'CMake configuration for the Qt installer failed.' }
        & $cmake --build $buildPath --config Release
        if ($LASTEXITCODE -ne 0) { throw 'Building the Qt installer interface failed.' }

        $qtExecutable = Join-Path $buildPath 'MO2RevampedSetupQt.exe'
        if (-not (Test-Path -LiteralPath $qtExecutable -PathType Leaf)) { throw "The Qt installer executable was not created: $qtExecutable" }
        New-Item -ItemType Directory -Force -Path $deployPath | Out-Null
        # its warnings go to stderr (no dxcompiler.dll on this machine, say):
        # with output redirected, PowerShell would stop on them; the exit
        # code and the file check below decide
        $previousPreference = $ErrorActionPreference
        $ErrorActionPreference = 'Continue'
        try {
            & $windeployqt --release --no-translations --compiler-runtime --dir $deployPath $qtExecutable 2>&1 | ForEach-Object { "$_" }
        } finally {
            $ErrorActionPreference = $previousPreference
        }
        if ($LASTEXITCODE -ne 0) { throw 'Deploying the Qt installer runtime failed.' }
        Copy-Item -LiteralPath $qtExecutable -Destination (Join-Path $deployPath 'MO2RevampedSetupQt.exe') -Force

        foreach ($required in @('MO2RevampedSetupQt.exe', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll', 'platforms\qwindows.dll', 'libstdc++-6.dll', 'libgcc_s_seh-1.dll', 'libwinpthread-1.dll')) {
            $candidate = Join-Path $deployPath $required
            if (-not (Test-Path -LiteralPath $candidate -PathType Leaf)) { throw "The deployed Qt installer is missing a runtime file: $candidate" }
        }
        $script:qtRuntimeZip = Join-Path $workRoot 'qt-installer-runtime.zip'
        if (Test-Path -LiteralPath $script:qtRuntimeZip) { Remove-Item -LiteralPath $script:qtRuntimeZip -Force }
        $stream = [IO.File]::Create($script:qtRuntimeZip)
        $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
        try {
            foreach ($file in Get-ChildItem -LiteralPath $deployPath -File -Recurse -Force | Sort-Object FullName) {
                $relative = $file.FullName.Substring($deployPath.Length).TrimStart('\')
                $entry = $archive.CreateEntry($relative.Replace('\', '/'), [IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime = [DateTimeOffset]::new(1980, 1, 1, 0, 0, 0, [TimeSpan]::Zero)
                $input = [IO.File]::OpenRead($file.FullName)
                $output = $entry.Open()
                try { $input.CopyTo($output) } finally { $output.Dispose(); $input.Dispose() }
            }
        } finally { $archive.Dispose() }
        Write-Host "Qt installer UI and runtime bundled: $script:qtRuntimeZip"
    } finally {
        $env:PATH = $oldPath
    }
}
# cov-exclude-end

function Test-ExcludedRuntimeFile {
    param([string]$RelativePath)
    $normalized = $RelativePath.Replace('/', '\')
    $parts = $normalized -split '\\'
    $excludedDirectories = @(
        'profiles', 'mods', 'downloads', 'overwrite', 'logs', 'crashdumps',
        'webcache', 'portableinstances', 'globalinstances', 'isolatedinstances', '_revampedupdatebackups', 'crashes',
        'diagnostics', '__pycache__', 'work', 'build'
    )
    # user data a portable runtime keeps at its top level: the cache, and the
    # Elden Ring / Nightreign shared saves and save backups
    $excludedTopDirectories = @(
        'cache', 'elden ring shared saves', 'elden ring global save backups',
        'nightreign shared saves', 'nightreign global save backups'
    )
    foreach ($part in $parts[0..([Math]::Max(0, $parts.Length - 2))]) {
        if ($excludedDirectories -contains $part.ToLowerInvariant()) { return $true }
    }
    if ($parts.Length -gt 1 -and $excludedTopDirectories -contains $parts[0].ToLowerInvariant()) { return $true }
    $leaf = $parts[$parts.Length - 1]
    if ($parts.Length -eq 1 -and $leaf -match '^(ModOrganizer\.ini|nxmhandler\.ini|MO2-Revamped\.ini|MO2-Revamped\.install|MO2-Revamped-Global\.ini|EldenRingOnly\.ini|categories\.dat|nexuscatmap\.dat|portable\.txt|eldenring-only\.portable|unins000\.exe|MO2ForkUninstaller\.exe)$') {
        return $true
    }
    if ($normalized -match '^stylesheets\\\+(dark|light)\.qss$') {
        return $true
    }
    # Dark Black and the classic themes are retired (a stored choice becomes Light
    # or Dark); the 1.0.1 runtime still carries them and their icon folders
    if ($normalized -match '^stylesheets\\(dark-black\.qss$|classic-refined-[^\\]+\.qss$|mo2-classic-refined-[^\\]+\\)') {
        return $true
    }
    if ($normalized -match '^plugins\\plugin_python\\data\\settings\.json$') {
        return $true
    }
    if ($normalized -match '(^|\\)psutil\\tests(\\|$)') {
        return $true
    }
    return [System.IO.Path]::GetExtension($leaf).ToLowerInvariant() -in @(
        '.log', '.dmp', '.mdmp', '.tmp', '.bak', '.old', '.pyc', '.pyo', '.lock'
    )
}

# the runtime's Qt (2.5.2's): MO2's Qt comes from -QtRuntimeDirectory. Only for
# the copy from the runtime: the isolated stage is copied from the complete one,
# whose Qt is the new one
function Test-RuntimeQtFile {
    param([string]$RelativePath)
    $normalized = $RelativePath.Replace('/', '\')
    return $normalized -match '^dlls\\(Qt6[^\\]+\.dll|QtWebEngineProcess\.exe|qt\.conf|d3dcompiler_47\.dll|opengl32sw\.dll|imageformats\\|tls\\)' -or
        $normalized -match '^(platforms|styles|qml)\\' -or
        $normalized -match '^QtWebEngineProcess\.exe$' -or
        $normalized -match '^resources\\(qtwebengine_[^\\]+\.pak|icudtl\.dat|v8_context_snapshot[^\\]*\.bin)$' -or
        $normalized -match '^translations\\(qt_[^\\]+\.qm|qtbase_[^\\]+\.qm|qtmultimedia_[^\\]+\.qm|qtwebengine_locales\\)'
}

# These eight modules were removed in 490fd83. Older Complete runtimes still
# contain them. Filter only those copies, before Python creates new bytecode.
function Test-RetiredRuntimePlugin {
    param([string]$RelativePath)
    return $RelativePath.Replace('/', '\') -in @(
        'plugins\basic_games\games\quarantine\game_masseffectlegendary.py',
        'plugins\data\pyCfgDialog.py',
        'plugins\installer_wizard\ui\__init__.py',
        'plugins\installer_wizard\ui\wizardinstallercomplete.py',
        'plugins\installer_wizard\ui\wizardinstallerdialog.py',
        'plugins\installer_wizard\ui\wizardinstallererror.py',
        'plugins\installer_wizard\ui\wizardinstallerpage.py',
        'plugins\installer_wizard\ui\wizardinstallerrequires.py'
    )
}

function Copy-ThirdPartyRuntime {
    param([string]$SourceRoot, [string]$DestinationRoot, [string]$Manifest, [int]$ExpectedCount = 169)
    # Read only the pinned paths. A Complete installation can also contain
    # user plugins, exports and obsolete files. Never enumerate it for inputs.
    $files = [ordered]@{}
    $hash = [Security.Cryptography.SHA256]::Create()
    try {
        foreach ($line in [IO.File]::ReadAllLines($Manifest)) {
            if ($line -cnotmatch '^([0-9a-f]{64})  ((?:dlls|explorer\+\+|plugins/(?:basic_games|installer_wizard)/lib)(?:/[a-zA-Z0-9_+][a-zA-Z0-9_+ .-]*)+)$') {
                throw "Invalid third-party runtime manifest entry: $line"
            }
            $expected = $Matches[1]
            $relative = $Matches[2]
            if ($relative -match '[. ](/|$)' -or $files.Contains($relative)) {
                throw "Ambiguous third-party runtime path: $relative"
            }
            $source = $SourceRoot
            foreach ($part in $relative.Split('/')) {
                $source = [IO.Path]::Combine($source, $part)
                if ([IO.File]::GetAttributes($source) -band [IO.FileAttributes]::ReparsePoint) {
                    throw "Linked third-party runtime path: $relative"
                }
            }
            $bytes = [IO.File]::ReadAllBytes($source)
            if ([BitConverter]::ToString($hash.ComputeHash($bytes)).Replace('-', '') -ne $expected) {
                throw "Third-party runtime SHA-256 mismatch: $relative"
            }
            $files[$relative] = $bytes
        }
    } finally { $hash.Dispose() }
    if ($files.Count -ne $ExpectedCount) {
        throw "Expected $ExpectedCount third-party runtime files, found $($files.Count)."
    }
    # Stage exactly the bytes just verified, only after the whole set passes.
    foreach ($entry in $files.GetEnumerator()) {
        $target = [IO.Path]::Combine($DestinationRoot, $entry.Key.Replace('/', '\'))
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
        [IO.File]::WriteAllBytes($target, $entry.Value)
    }
}

function Copy-RuntimeTree {
    param([string]$SourceRoot, [string]$DestinationRoot, [switch]$SkipPlugins, [switch]$SkipRuntimeQt, [string[]]$Exclude = @(), [string[]]$ExcludePrefix = @())
    $sourceLength = $SourceRoot.Length
    $files = Get-ChildItem -LiteralPath $SourceRoot -File -Recurse -Force |
        Sort-Object FullName
    foreach ($file in $files) {
        if (($file.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0) { continue }
        $relative = $file.FullName.Substring($sourceLength).TrimStart('\')
        if ($relative -ieq 'ModOrganizer.exe' -or $relative -ieq 'unins000.exe') { continue }
        if ($SkipPlugins -and $relative.StartsWith('plugins\', [StringComparison]::OrdinalIgnoreCase)) { continue }
        if ($Exclude -contains $relative) { continue }
        if (@($ExcludePrefix | Where-Object { $relative.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }).Count) { continue }
        if (Test-ExcludedRuntimeFile -RelativePath $relative) { continue }
        if (Test-RetiredRuntimePlugin -RelativePath $relative) { continue }
        if ($SkipRuntimeQt -and (Test-RuntimeQtFile -RelativePath $relative)) { continue }
        $destination = Join-Path $DestinationRoot $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    }
}

# PyQt6's type stubs: only editors read them, never Python (~2.3 MB)
function Test-PyQtStub {
    param([string]$RelativePath)
    return $RelativePath -match '^plugins\\plugin_python\\libs\\PyQt6\\[^\\]+\.pyi$'
}

function Copy-UpstreamBinaries {
    # uibase, the plugins, plugin_python, archive, lootcli and helper, built
    # from source\upstream; the runtime's copies of them are never staged
    param([string]$DestinationRoot)
    foreach ($relative in $upstreamFiles) {
        if (Test-PyQtStub -RelativePath $relative) { continue }
        $destination = Join-Path $DestinationRoot $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $upstreamStageRoot $relative) -Destination $destination -Force
    }
}

# the organizer's own files beside ModOrganizer.exe, from source\modorganizer
# and the Revamped branding; the runtime still has the 1.0.1 splash and icons
# cov-exclude-begin: top level of the script: the release build itself (compiles the Qt installer, the bridge and the me3 DLL, stages and packs the payloads, compiles the installers); never run by the tests
$organizerFiles = [ordered]@{
    'MO2-Revamped.ico'        = 'source\revamped\branding\MO2-Revamped.ico'
    'splash.png'              = 'source\modorganizer\src\splash.png'
    'resources\mo_icon.png'   = 'source\modorganizer\src\resources\mo_icon.png'
    'resources\markdown.html' = 'source\modorganizer\src\resources\markdown.html'
    'dlls\dlls.manifest'      = 'source\modorganizer\src\dlls.manifest.qt6'
}
# cov-exclude-end

function Copy-OrganizerFiles {
    param([string]$DestinationRoot)
    foreach ($entry in $organizerFiles.GetEnumerator()) {
        $destination = Join-Path $DestinationRoot $entry.Key
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath (Join-Path $repoRoot $entry.Value) -Destination $destination -Force
    }
}

# the MO2 translations, compiled from source\upstream\translations (the 2.5.2
# .qm files as .ts, which lrelease turns back into the same bytes); only Qt's
# own qt_, qtbase_ and qtmultimedia_ files come from the Qt SDK
# cov-exclude-begin: top level of the script: the release build itself (compiles the Qt installer, the bridge and the me3 DLL, stages and packs the payloads, compiles the installers); never run by the tests
$mo2TranslationSource = Join-Path $repoRoot 'source\upstream\translations'
$mo2Translations = @(Get-ChildItem -LiteralPath $mo2TranslationSource -Filter '*.ts' -File | Sort-Object Name)
if ($mo2Translations.Count -eq 0) { throw "No MO2 translation sources were found in $mo2TranslationSource" }
$lrelease = Join-Path $qtSdkRoot '6.10.3\mingw_64\bin\lrelease.exe'
$translationRuntime = Join-Path $qtSdkRoot 'Tools\mingw1310_64\bin'
if (-not (Test-Path -LiteralPath $lrelease -PathType Leaf)) {
    throw "Qt lrelease was not found: $lrelease"
}
# cov-exclude-end

function Invoke-TranslationCompiler {
    param([string]$Source, [string]$OutputPath, [string]$Project)
    # lrelease depends on the MinGW runtime. The Qt installer build has
    # already restored PATH. Give just this child the kit's DLL directory.
    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = $lrelease
    $start.Arguments = '-silent "' + $Source + '" -qm "' + $OutputPath + '"'
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    if ($translationRuntime) { $start.EnvironmentVariables['PATH'] = "$translationRuntime;$env:PATH" }
    $process = [Diagnostics.Process]::Start($start)
    try {
        $process.WaitForExit()
        if ($process.ExitCode -ne 0 -or -not (Test-Path -LiteralPath $OutputPath -PathType Leaf)) {
            throw "Compiling the $Project translation failed: $([IO.Path]::GetFileName($Source)) (exit $($process.ExitCode))"
        }
    } finally { $process.Dispose() }
}

function Copy-Mo2Translations {
    param([string]$DestinationRoot)
    $destination = Join-Path $DestinationRoot 'translations'
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    foreach ($file in $mo2Translations) {
        $qm = Join-Path $destination ($file.BaseName + '.qm')
        Invoke-TranslationCompiler -Source $file.FullName -OutputPath $qm -Project 'MO2'
    }
}

function Copy-PythonPluginOverlay {
    # the Python plugins come from source\mo2-python-plugins, not from the
    # runtime: the runtime only adds the third-party libraries they bundle
    param([string]$DestinationRoot)
    $source = Join-Path $repoRoot 'source\mo2-python-plugins'
    $files = @(Get-ChildItem -LiteralPath $source -File -Recurse -Force | Where-Object {
        $relative = $_.FullName.Substring($source.Length).TrimStart('\')
        -not (Test-ExcludedRuntimeFile -RelativePath ('plugins\' + $relative))
    })
    foreach ($file in $files) {
        $relative = $file.FullName.Substring($source.Length).TrimStart('\')
        $destination = Join-Path (Join-Path $DestinationRoot 'plugins') $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    }
    # the BAIN wizard interpreter as its wheel installed it: every staged file
    # matches its RECORD hash, and nothing else is in wizard\
    $lib = Join-Path $DestinationRoot 'plugins\installer_wizard\lib'
    $listed = New-Object System.Collections.Generic.HashSet[string] ([StringComparer]::OrdinalIgnoreCase)
    $sha256 = [Security.Cryptography.SHA256]::Create()
    foreach ($line in [IO.File]::ReadAllLines((Join-Path $lib 'bain_wizard_interpreter-1.0.4.dist-info\RECORD'))) {
        $path, $hash, $null = $line -split ','
        if (-not $hash) { continue }
        $staged = Join-Path $lib $path.Replace('/', '\')
        [void]$listed.Add($staged)
        $actual = if (Test-Path -LiteralPath $staged -PathType Leaf) {
            'sha256=' + [Convert]::ToBase64String($sha256.ComputeHash([IO.File]::ReadAllBytes($staged))).TrimEnd('=').Replace('+', '-').Replace('/', '_')
        }
        if ($actual -cne $hash) { throw "The staged BAIN wizard interpreter file $path does not match its RECORD." }
    }
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $lib 'wizard') -File -Recurse -Force) {
        if (-not $listed.Contains($file.FullName)) { throw "The staged BAIN wizard interpreter has a file its RECORD does not list: $($file.FullName)" }
    }
}

function Copy-RevampedSources {
    param([string]$DestinationRoot, [string]$BridgePath, [string]$Me3CompatPath)
    $pluginSource = Join-Path $repoRoot 'source\revamped\plugins'
    $pluginDestination = Join-Path $DestinationRoot 'plugins'
    foreach ($file in Get-ChildItem -LiteralPath $pluginSource -File -Recurse -Force) {
        if ($file.Extension -notin @('.py', '.dll')) { continue }
        # both native DLLs are built for the release; me3_compat\ holds only their source and build output
        if ($file.Name -ieq 'eldenring_mo2_bridge.dll' -or $file.FullName -match '\\(__pycache__|vendor|me3_compat)\\') { continue }
        $relative = $file.FullName.Substring($pluginSource.Length).TrimStart('\')
        if (Test-ExcludedRuntimeFile -RelativePath $relative) { continue }
        $destination = Join-Path $pluginDestination $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    }
    # the save isolation plugin file and the code it loads in Elden Ring
    # and Nightreign instances (eldenring_mo2_tools)
    foreach ($saveIsolationFile in @('eldenring_mo2_save_isolation.py', 'eldenring_mo2_tools\save_isolation.py')) {
        $saveIsolationSource = Join-Path $pluginSource $saveIsolationFile
        $saveIsolationStage = Join-Path $pluginDestination $saveIsolationFile
        $saveIsolationSourceHash = (Get-FileHash -LiteralPath $saveIsolationSource -Algorithm SHA256).Hash
        $saveIsolationStageHash = (Get-FileHash -LiteralPath $saveIsolationStage -Algorithm SHA256).Hash
        if ($saveIsolationSourceHash -ine $saveIsolationStageHash) {
            # cov-exclude: the copy above just made the stage's file the source's, so the files cannot differ; a check of the copy
            throw 'The Complete stage does not contain the maintained Save Isolation source.'
        }
    }
    # these replace the runtime's baseline copies
    foreach ($overlaid in @('Form43Checker.py', 'installer_wizard\dialog.py')) {
        $overlaySource = Join-Path $pluginSource $overlaid
        $overlayStage = Join-Path $pluginDestination $overlaid
        if ((Get-FileHash -LiteralPath $overlaySource -Algorithm SHA256).Hash -ine
            (Get-FileHash -LiteralPath $overlayStage -Algorithm SHA256).Hash) {
            # cov-exclude: the copy above just made the stage's file the source's; a check of the copy
            throw "The Complete stage does not contain the maintained $overlaid."
        }
    }
    $bridgeDestination = Join-Path $pluginDestination 'basic_games\games\eldenring_mo2_bridge.dll'
    New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($bridgeDestination)) | Out-Null
    Copy-Item -LiteralPath $BridgePath -Destination $bridgeDestination -Force
    Copy-Item -LiteralPath $Me3CompatPath -Destination (Join-Path $pluginDestination 'basic_games\games\eldenring_mo2_me3_compat.dll') -Force

    $themeSource = Join-Path $repoRoot 'source\revamped\themes\stylesheets'
    $themeDestination = Join-Path $DestinationRoot 'stylesheets'
    foreach ($file in Get-ChildItem -LiteralPath $themeSource -File -Recurse -Force) {
        if ($file.Extension -notin @('.qss', '.svg', '.png')) { continue }
        if (Test-ExcludedRuntimeFile -RelativePath $file.Name) { continue }
        $relative = $file.FullName.Substring($themeSource.Length).TrimStart('\')
        if ($file.Extension -ieq '.qss') {
            switch -CaseSensitive ($file.Name) {
                # MO offers Light.qss and dark.qss; the Fluent
                # themes are the default under those names
                'MO2 Fluent v4 - Light.qss' { $relative = 'Light.qss' }
                'MO2 Fluent v4 - Dark.qss' { $relative = 'dark.qss' }
                default { throw "Unexpected Revamped theme stylesheet: $($file.Name)" }
            }
        }
        $destination = Join-Path $themeDestination $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    }

    foreach ($theme in @(
        @{ Source = 'MO2 Fluent v4 - Light.qss'; Destination = 'Light.qss' },
        @{ Source = 'MO2 Fluent v4 - Dark.qss'; Destination = 'dark.qss' }
    )) {
        $source = Join-Path $themeSource $theme.Source
        $destination = Join-Path $themeDestination $theme.Destination
        $sourceHash = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash
        $stagedHash = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash
        if ($sourceHash -ine $stagedHash) {
            # cov-exclude: the copy above just made the staged theme the source's; a check of the copy
            throw "The staged $($theme.Destination) theme does not match its reviewed source."
        }
    }

    # MO2 Revamped has no tutorials; an older runtime snapshot may still hold them.
    $tutorialDestination = Join-Path $DestinationRoot 'tutorials'
    if (Test-Path -LiteralPath $tutorialDestination) {
        Remove-Item -LiteralPath $tutorialDestination -Recurse -Force
    }

    # MO2's own translation files do not cover the Revamped additions or the
    # Revamped plugins; MO2 installs translations/revamped_<language>.qm next
    # to organizer_<language>.qm.
    $translationSource = Join-Path $repoRoot 'source\revamped\translations'
    $translationDestination = Join-Path $DestinationRoot 'translations'
    New-Item -ItemType Directory -Force -Path $translationDestination | Out-Null
    $translationFiles = @(Get-ChildItem -LiteralPath $translationSource -Filter 'revamped_*.ts' -File)
    if ($translationFiles.Count -eq 0) {
        throw "No Revamped translation sources were found in $translationSource"
    }
    foreach ($file in $translationFiles) {
        $qm = Join-Path $translationDestination ($file.BaseName + '.qm')
        Invoke-TranslationCompiler -Source $file.FullName -OutputPath $qm -Project 'Revamped'
    }

    Copy-Item -LiteralPath $organizerPath -Destination (Join-Path $DestinationRoot 'ModOrganizer.exe') -Force
    # the Fluent nxm handler replaces the runtime's upstream nxmhandler.exe
    Copy-Item -LiteralPath $nxmHandlerPath -Destination (Join-Path $DestinationRoot 'nxmhandler.exe') -Force
    [IO.File]::WriteAllText((Join-Path $DestinationRoot 'MO2-Revamped.ini'), "[Settings]`r`nlanguage=en_US`r`n", [Text.UTF8Encoding]::new($false))
    [IO.File]::WriteAllText((Join-Path $DestinationRoot 'MO2-Revamped.install'), "MO2-REVAMPED-INSTALLATION-MARKER`r`n", [Text.UTF8Encoding]::new($false))
}

function Move-WebEngineProcessToDlls {
    # QtWebEngineProcess.exe imports the Qt dlls in dlls\. From the root it only
    # found them through MO's PATH, which Chromium's sandbox doesn't give the
    # render process, so web pages never rendered. MO points Qt at dlls\ when
    # the helper is there; dlls\qt.conf leads it back to the root's resources.
    param([string]$DestinationRoot)
    $dlls = Join-Path $DestinationRoot 'dlls'
    $rootHelper = Join-Path $DestinationRoot 'QtWebEngineProcess.exe'
    $helper = Join-Path $dlls 'QtWebEngineProcess.exe'
    if (Test-Path -LiteralPath $rootHelper -PathType Leaf) {
        Move-Item -LiteralPath $rootHelper -Destination $helper -Force
    }
    if (-not (Test-Path -LiteralPath $helper -PathType Leaf)) {
        throw "The runtime does not contain QtWebEngineProcess.exe: $helper"
    }
    Copy-Item -LiteralPath (Join-Path $repoRoot 'source\modorganizer\src\dlls.qt.conf') -Destination (Join-Path $dlls 'qt.conf') -Force
}

function Copy-OpenSslRuntime {
    param([string]$RuntimeSource, [string]$DestinationRoot)
    $sourceFiles = @(
        (Join-Path $RuntimeSource 'bin\libcrypto-3-x64.dll'),
        (Join-Path $RuntimeSource 'bin\libssl-3-x64.dll')
    )
    foreach ($source in $sourceFiles) {
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
            throw "The requested OpenSSL runtime is incomplete: $source"
        }
        $version = (Get-Item -LiteralPath $source).VersionInfo.FileVersion
        if ($version -notin '3.5.9', '3.5.9.0') {
            throw "OpenSSL 3.5.9 is required for this release; found '$version' in $source"
        }
    }
    foreach ($relative in @('libcrypto-3-x64.dll', 'libssl-3-x64.dll', 'dlls\libcrypto-3-x64.dll', 'dlls\libssl-3-x64.dll')) {
        $name = [IO.Path]::GetFileName($relative)
        $source = if ($name -ieq 'libcrypto-3-x64.dll') { $sourceFiles[0] } else { $sourceFiles[1] }
        $destination = Join-Path $DestinationRoot $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $source -Destination $destination -Force
        $version = (Get-Item -LiteralPath $destination).VersionInfo.FileVersion
        if ($version -notin '3.5.9', '3.5.9.0') {
            # cov-exclude: the copy of a file whose version was just checked; a check of the copy
            throw "OpenSSL staging verification failed for $destination; found '$version'."
        }
    }

}

function Copy-PythonRuntime {
    param([string]$RuntimeSource, [string]$DestinationRoot)

    $manifestPath = Join-Path $RuntimeSource 'runtime-manifest.json'
    if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
        throw "The Python runtime overlay has no manifest: $manifestPath"
    }
    $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
    if ($manifest.format -ne 1 -or $manifest.python_version -ne '3.12.15' -or $manifest.openssl_version -ne '3.5.9') {
        throw 'The Python runtime overlay must identify Python 3.12.15 and OpenSSL 3.5.9.'
    }

    $pluginRoot = Join-Path $DestinationRoot 'plugins\plugin_python'
    if (-not (Test-Path -LiteralPath $pluginRoot -PathType Container)) {
        throw "The MO2 Python plugin directory was not found: $pluginRoot"
    }
    $requiredOverlayFiles = @(
        'dlls/python312.dll', 'libs/pythoncore.zip', 'libs/_ssl.pyd', 'libs/_hashlib.pyd', 'libs/_sqlite3.pyd', 'libs/sqlite3.dll'
    )
    $manifestNames = @($manifest.files.PSObject.Properties.Name)
    foreach ($name in $requiredOverlayFiles) {
        if ($manifestNames -notcontains $name) {
            throw "The Python runtime overlay is missing a required file: $name"
        }
    }
    $moBaseModule = Join-Path $pluginRoot 'libs\mobase.cp312-win_amd64.pyd'
    if (-not (Test-Path -LiteralPath $moBaseModule -PathType Leaf)) {
        throw "The MO2 Python plugin module was not found in the base runtime: $moBaseModule"
    }

    foreach ($property in $manifest.files.PSObject.Properties) {
        $relative = $property.Name.Replace('/', '\')
        if ($relative -notmatch '^(dlls\\python312\.dll|dlls\\libffi-8\.dll|libs\\pythoncore\.zip|libs\\sqlite3\.dll|libs\\[A-Za-z0-9_]+(?:\.[A-Za-z0-9_-]+)*\.pyd)$') {
            throw "Unexpected file in the Python runtime overlay manifest: $relative"
        }
        $source = Join-Path $RuntimeSource $relative
        if (-not (Test-Path -LiteralPath $source -PathType Leaf)) {
            throw "The Python runtime overlay file is missing: $source"
        }
        $actualHash = (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualHash -ne ([string]$property.Value).ToLowerInvariant()) {
            throw "The Python runtime overlay hash does not match its manifest: $relative"
        }
        $destination = Join-Path $pluginRoot $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $source -Destination $destination -Force
    }

    $pythonVersion = (Get-Item -LiteralPath (Join-Path $pluginRoot 'dlls\python312.dll')).VersionInfo.FileVersion
    if ($pythonVersion -notin '3.12.15', '3.12.15.0') {
        throw "Python runtime staging failed; expected 3.12.15, found $pythonVersion."
    }
}

function Test-FileContainsPathNeedle {
    param(
        [string]$Path,
        [string[]]$Needles,
        [int]$ChunkSize = 1048576,
        [string]$CheckoutName
    )

    $lowerNeedles = @()
    $maxNeedleLength = 0
    foreach ($needle in $Needles) {
        if (-not $needle) { continue }
        $lowerNeedles += $needle.ToLowerInvariant()
        $maxNeedleLength = [Math]::Max($maxNeedleLength, $needle.Length)
    }
    if ($CheckoutName) {
        # A name alone is evidence only as a separate token, not inside "reported".
        # Keep a character on each side so a read boundary cannot become a word boundary.
        $leaf = $CheckoutName.ToLowerInvariant()
        $pattern = [regex]::new('(?<!\w)' + [regex]::Escape($leaf) + '(?!\w)')
        $maxNeedleLength = [Math]::Max($maxNeedleLength, $leaf.Length + 2)
    } elseif ($lowerNeedles.Count -eq 0) { return $false }

    $overlapLength = [Math]::Max(0, $maxNeedleLength - 1)
    $buffer = [Array]::CreateInstance([char], $ChunkSize)
    # A UTF-16LE string in a binary may start at either byte alignment.
    foreach ($pass in 0, 1, 2) {
        $encoding = if ($pass -eq 0) { [Text.Encoding]::ASCII } else { [Text.Encoding]::Unicode }
        $stream = [IO.File]::OpenRead($Path)
        try {
            if ($pass -eq 2) { $stream.Position = 1 }
            $reader = [IO.StreamReader]::new($stream, $encoding, $false, $ChunkSize, $true)
            try {
                $carry = ''
                $atStart = $true
                while (($read = $reader.Read($buffer, 0, $buffer.Length)) -gt 0) {
                    $segment = $carry + [string]::new($buffer, 0, $read)
                    $folded = $segment.ToLowerInvariant()
                    foreach ($needle in $lowerNeedles) {
                        if ($folded.IndexOf($needle, [StringComparison]::Ordinal) -ge 0) {
                            return $true
                        }
                    }
                    if ($CheckoutName -and $folded.Contains($leaf)) {
                        # Ignore matches touching an artificial edge until both neighbours are known.
                        if (-not $atStart) { $folded = 'x' + $folded }
                        if (-not $reader.EndOfStream) { $folded += 'x' }
                        if ($pattern.IsMatch($folded)) { return $true }
                    }
                    $carryStart = [Math]::Max(0, $segment.Length - $overlapLength)
                    if ($carryStart -gt 0) { $atStart = $false }
                    $carry = $segment.Substring($carryStart)
                }
            } finally {
                $reader.Dispose()
            }
        } finally {
            $stream.Dispose()
        }
    }
    return $false
}

function Test-NoLocalBuildPaths {
    param([string[]]$StagePaths)
    $needles = @($env:USERPROFILE, $repoRoot) |
        Where-Object { $_ -and $_.Trim() } |
        ForEach-Object {
            $normalized = [IO.Path]::GetFullPath($_).TrimEnd('\', '/')
            $normalized
            $normalized.Replace('\', '/')
        } |
        Select-Object -Unique
    $repoLeaf = [IO.Path]::GetFileName($repoRoot.TrimEnd('\', '/'))
    # a checkout named after the product ("MO2-Revamped") would match the
    # product's own files (MO2-Revamped.ini, the install marker, the
    # uninstaller's strings); the full checkout paths above still catch it
    $productNames = @('MO2-Revamped-Installation-Marker', 'ModOrganizer', 'Mod Organizer')
    if ($repoLeaf -and ($productNames | Where-Object { $_.IndexOf($repoLeaf, [StringComparison]::OrdinalIgnoreCase) -ge 0 })) {
        $repoLeaf = $null
    }
    if ($repoLeaf) {
        # Keep partial paths even when binary data abuts the first character.
        $needles += "$repoLeaf\", "$repoLeaf/"
        $needles = @($needles | Select-Object -Unique)
    }
    if ($needles.Count -eq 0) { return }

    foreach ($stagePath in $StagePaths) {
        foreach ($file in Get-ChildItem -LiteralPath $stagePath -File -Recurse -Force) {
            # Use the same matcher for both small and streamed files.
            $size = [int][Math]::Max(128L, [Math]::Min(1048576L, $file.Length))
            if (Test-FileContainsPathNeedle -Path $file.FullName -Needles $needles -ChunkSize $size -CheckoutName $repoLeaf) {
                $relative = $file.FullName.Substring($stagePath.Length).TrimStart('\')
                throw "A release payload contains a local build path in '$relative'. Rebuild the affected binary with source-path mapping."
            }
        }
    }
}

function Copy-EldenRingPlugins {
    param([string]$SourceRoot, [string]$DestinationRoot)
    $sourcePlugins = Join-Path $SourceRoot 'plugins'
    $targetPlugins = Join-Path $DestinationRoot 'plugins'
    # installer_fomod_csharp\: the C# FOMOD installer its stand-in loads (installer_dotnet_shim)
    # mo2_revamped_tester\: Tester mode (Help > Help test MO2 Revamped)
    $allowedDirectories = @('basic_games', 'data', 'eldenring_mo2_archive_installer', 'installer_fomod_csharp', 'eldenring_mo2_tools', 'installer_wizard', 'mo2_revamped_tester', 'plugin_python')
    $allowedRootFiles = @(
        'DDSPreview.py', 'diagnose_basic.dll', 'eldenring_mo2_native_profile_tool.py',
        'eldenring_mo2_reforged_ui.py', 'eldenring_mo2_save_isolation.py',
        'eldenring_mo2_startup_tool.py', 'inibakery.dll', 'inieditor.dll', 'installer_bundle.dll',
        'installer_fomod_csharp.dll', 'installer_fomod.dll', 'installer_manual.dll',
        'installer_quick.dll', 'mo2_revamped_info.py', 'preview_base.dll'
    )
    $allowedGameFiles = @('__init__.py', 'eldenring_mo2_bridge.dll', 'eldenring_mo2_me3_compat.dll', 'game_eldenring_mo2.py')
    New-Item -ItemType Directory -Force -Path $targetPlugins | Out-Null
    foreach ($file in Get-ChildItem -LiteralPath $sourcePlugins -File -Recurse -Force) {
        $relative = $file.FullName.Substring($sourcePlugins.Length).TrimStart('\')
        if (Test-ExcludedRuntimeFile -RelativePath $relative) { continue }
        if (Test-RetiredRuntimePlugin -RelativePath ('plugins\' + $relative)) { continue }
        $parts = $relative -split '\\'
        $include = $false
        if ($parts.Length -eq 1) {
            $include = $allowedRootFiles -icontains $parts[0]
        } elseif ($allowedDirectories -icontains $parts[0]) {
            $include = $true
            if ($parts[0] -ieq 'basic_games' -and $parts.Length -ge 3 -and $parts[1] -ieq 'games') {
                # the Elden Ring plugin's own modules are in games\eldenring
                $include = ($parts.Length -eq 3 -and $allowedGameFiles -icontains $parts[2]) -or
                    ($parts.Length -eq 4 -and $parts[2] -ieq 'eldenring' -and $parts[3] -like '*.py')
            } elseif ($parts[0] -ieq 'data') {
                # the DDS support files, and the Fluent helpers the BAIN wizard
                # imports
                $include = $parts.Length -ge 2 -and ($parts[1] -ieq 'DDS' -or
                    ($parts.Length -eq 2 -and $parts[1] -ieq 'revamped_fluent.py'))
            }
        }
        if (-not $include) { continue }
        $destination = Join-Path $targetPlugins $relative
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
    }
    foreach ($saveIsolationFile in @('eldenring_mo2_save_isolation.py', 'eldenring_mo2_tools\save_isolation.py')) {
        $saveIsolationSource = Join-Path $sourcePlugins $saveIsolationFile
        $saveIsolationTarget = Join-Path $targetPlugins $saveIsolationFile
        $saveIsolationSourceHash = (Get-FileHash -LiteralPath $saveIsolationSource -Algorithm SHA256).Hash
        $saveIsolationTargetHash = (Get-FileHash -LiteralPath $saveIsolationTarget -Algorithm SHA256).Hash
        if ($saveIsolationSourceHash -ine $saveIsolationTargetHash) {
            # cov-exclude: the copy above just made the isolated file the complete one's; a check of the copy
            throw 'The Isolated stage does not match Complete for Save Isolation.'
        }
    }
    foreach ($required in @(
        'eldenring_mo2_native_profile_tool.py', 'eldenring_mo2_save_isolation.py',
        'eldenring_mo2_startup_tool.py', 'eldenring_mo2_archive_installer\installer.py',
        'eldenring_mo2_tools\save_isolation.py', 'eldenring_mo2_tools\native_profile_tool.py',
        'eldenring_mo2_tools\startup_tool.py', 'eldenring_mo2_tools\stub.py',
        'eldenring_mo2_reforged_ui.py', 'eldenring_mo2_tools\reforged_ui_tool.py',
        'basic_games\games\eldenring\reforged_ui.py',
        'basic_games\games\game_eldenring_mo2.py', 'basic_games\games\eldenring\common.py',
        'basic_games\games\eldenring\recovery_probe.py',
        'data\revamped_fluent.py', 'installer_wizard\dialog.py',
        'mo2_revamped_tester\__init__.py',
        'basic_games\games\eldenring_mo2_bridge.dll', 'basic_games\games\eldenring_mo2_me3_compat.dll',
        'plugin_python\plugin_python.dll', 'installer_fomod_csharp.dll', 'installer_fomod_csharp\dotnet\installer_fomod_csharp.dll',
        'plugin_python\dlls\python312.dll', 'plugin_python\libs\pythoncore.zip',
        'plugin_python\libs\_ssl.pyd', 'plugin_python\libs\_hashlib.pyd',
        'plugin_python\libs\_sqlite3.pyd', 'plugin_python\libs\sqlite3.dll'
    )) {
        if (-not (Test-Path -LiteralPath (Join-Path $targetPlugins $required) -PathType Leaf)) {
            throw "The isolated Elden Ring payload is missing a required plugin file: $required"
        }
    }
    foreach ($unwanted in @(
        'pyCfg.py', 'data\settings.json', 'data\pyCfgDialog.py',
        'installer_omod\installer_omod.dll', 'basic_games\lib\psutil\tests'
    )) {
        if (Test-Path -LiteralPath (Join-Path $targetPlugins $unwanted)) {
            # cov-exclude: the filters above never let these files in; a defensive check of what the copy kept out
            throw "The Elden Ring-only payload includes an unrelated or user-specific plugin file: $unwanted"
        }
    }
    $gameDirectory = Join-Path $targetPlugins 'basic_games\games'
    $nestedGameFiles = @(
        Get-ChildItem -LiteralPath $gameDirectory -File -Recurse -Force |
            Where-Object {
                $_.DirectoryName -ine $gameDirectory -and
                $_.DirectoryName -ine (Join-Path $gameDirectory 'eldenring')
            }
    )
    # cov-exclude-begin: the filters above keep every file of another game out of games; a defensive check of the copy
    if ($nestedGameFiles.Count -gt 0) {
        $names = $nestedGameFiles | ForEach-Object { $_.FullName.Substring($gameDirectory.Length).TrimStart('\') }
        throw "The Elden Ring-only payload includes nested files for another game: $([string]::Join(', ', $names))"
    }
    # cov-exclude-end
}

function Test-IsolatedCoreParity {
    param([string]$CompleteStage, [string]$IsolatedStage)
    $excludedRelativePaths = @('unins000.exe')
    $completeCore = @{}
    $isolatedCore = @{}
    foreach ($file in Get-ChildItem -LiteralPath $CompleteStage -File -Recurse -Force) {
        $relative = $file.FullName.Substring($CompleteStage.Length).TrimStart('\')
        if ($relative.StartsWith('plugins\', [StringComparison]::OrdinalIgnoreCase) -or
            $excludedRelativePaths -icontains $relative) { continue }
        $completeCore[$relative] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    }
    foreach ($file in Get-ChildItem -LiteralPath $IsolatedStage -File -Recurse -Force) {
        $relative = $file.FullName.Substring($IsolatedStage.Length).TrimStart('\')
        if ($relative.StartsWith('plugins\', [StringComparison]::OrdinalIgnoreCase) -or
            $excludedRelativePaths -icontains $relative) { continue }
        $isolatedCore[$relative] = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
    }
    $completePaths = @($completeCore.Keys | Sort-Object)
    $isolatedPaths = @($isolatedCore.Keys | Sort-Object)
    if ([string]::Join("`n", $completePaths) -cne [string]::Join("`n", $isolatedPaths)) {
        throw 'The Complete and Isolated stages do not contain the same non-plugin core files.'
    }
    foreach ($relative in $completePaths) {
        if ($completeCore[$relative] -ine $isolatedCore[$relative]) {
            throw "Complete and Isolated core payloads differ at '$relative'."
        }
    }

    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $IsolatedStage 'plugins') -File -Recurse -Force) {
        $relative = $file.FullName.Substring($IsolatedStage.Length).TrimStart('\')
        $completeFile = Join-Path $CompleteStage $relative
        if (-not (Test-Path -LiteralPath $completeFile -PathType Leaf)) {
            throw "Isolated includes a plugin file absent from Complete: $relative"
        }
        $completeHash = (Get-FileHash -LiteralPath $completeFile -Algorithm SHA256).Hash
        $isolatedHash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
        if ($completeHash -ine $isolatedHash) {
            throw "Complete and Isolated plugin versions differ at '$relative'."
        }
    }
}

# The Python plugins as the bytecode plugin_python loads (optimization level 2,
# checked-hash .pyc in __pycache__), so the first start after installing or
# updating doesn't compile them, nor every start in a folder Python can't
# write to. Only the Complete stage is compiled; Copy-CompiledPythonPlugins
# gives Isolated the same files for the plugins it has.
function Compile-PythonPlugins {
    param([string]$StageRoot)
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $core = [IO.Compression.ZipFile]::OpenRead((Join-Path $StageRoot 'plugins\plugin_python\libs\pythoncore.zip'))
    try {
        $entry = @($core.Entries | Where-Object { $_.FullName -like '*.pyc' })[0]
        if (-not $entry) { throw 'pythoncore.zip has no .pyc to read the bundled bytecode version from.' }
        $header = New-Object byte[] 4
        $stream = $entry.Open()
        try { if ($stream.Read($header, 0, 4) -ne 4) { throw 'pythoncore.zip has a damaged .pyc.' } } finally { $stream.Dispose() }
    } finally { $core.Dispose() }
    $magic = ([BitConverter]::ToString($header)).Replace('-', '').ToLowerInvariant()
    & $PythonExecutable -I (Join-Path $PSScriptRoot 'compile_python_plugins.py') $StageRoot $magic
    if ($LASTEXITCODE -ne 0) { throw "Compiling the Python plugins in $StageRoot failed." }
}

# basic_games' manifest (make_basic_games_manifest.py): with it, MO2 imports
# only the instance's game module and makes the other games from the manifest
function Write-BasicGamesManifest {
    param([string]$StageRoot)
    & $PythonExecutable -I (Join-Path $PSScriptRoot 'make_basic_games_manifest.py') $StageRoot
    if ($LASTEXITCODE -ne 0) { throw "Writing the basic_games manifest in $StageRoot failed." }
    if (-not (Test-Path -LiteralPath (Join-Path $StageRoot 'plugins\basic_games\games\manifest.json') -PathType Leaf)) {
        throw 'The basic_games manifest was not written.'
    }
}

function Copy-CompiledPythonPlugins {
    param([string]$SourceRoot, [string]$DestinationRoot)
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $DestinationRoot 'plugins') -File -Recurse -Filter '*.py') {
        $relative = $file.FullName.Substring($DestinationRoot.Length).TrimStart('\')
        # the single-file plugins have none (see compile_python_plugins.py)
        if ($file.DirectoryName -ieq (Join-Path $DestinationRoot 'plugins')) { continue }
        $cache = Join-Path (Split-Path $relative) ('__pycache__\' + $file.BaseName + '.cpython-312.opt-2.pyc')
        $compiled = Join-Path $SourceRoot $cache
        if (-not (Test-Path -LiteralPath $compiled -PathType Leaf)) { throw "The Complete stage has no compiled $relative." }
        $destination = Join-Path $DestinationRoot $cache
        New-Item -ItemType Directory -Force -Path ([IO.Path]::GetDirectoryName($destination)) | Out-Null
        Copy-Item -LiteralPath $compiled -Destination $destination -Force
    }
}

# The installed licenses\ folder: the runtime input brings MO2's own licence
# files, and the repository's licenses\ adds and updates what MO2 Revamped
# ships (the bridge's and the me3 compatibility DLL's components among them).
# The notices themselves are THIRD-PARTY-NOTICES.md as it is in this source.
function Copy-RevampedLicenses {
    param([string]$DestinationRoot)
    $destination = Join-Path $DestinationRoot 'licenses'
    New-Item -ItemType Directory -Force -Path $destination | Out-Null
    Copy-Item -Path (Join-Path $repoRoot 'licenses\*') -Destination $destination -Recurse -Force
    # the older plain-text copy of the notices; the current ones replace it
    Remove-Item -LiteralPath (Join-Path $destination 'MO2-Revamped-THIRD-PARTY-NOTICES.txt') -Force -ErrorAction SilentlyContinue
    Copy-Item -LiteralPath (Join-Path $repoRoot 'THIRD-PARTY-NOTICES.md') -Destination (Join-Path $destination 'MO2-Revamped-THIRD-PARTY-NOTICES.md') -Force
}

# Every licences\ file the notices name must be in the installed folder
function Test-RevampedLicenses {
    param([string]$StageRoot)
    $notices = Get-Content -LiteralPath (Join-Path $repoRoot 'THIRD-PARTY-NOTICES.md') -Raw
    $named = [regex]::Matches($notices, '\(licenses/([^)\s]+\.txt)\)') | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
    if (@($named).Count -eq 0) { throw 'THIRD-PARTY-NOTICES.md names no licence file; the check would prove nothing.' }
    $missing = @($named | Where-Object { -not (Test-Path -LiteralPath (Join-Path $StageRoot ('licenses\' + ($_ -replace '/', '\'))) -PathType Leaf) })
    if (-not (Test-Path -LiteralPath (Join-Path $StageRoot 'licenses\MO2-Revamped-THIRD-PARTY-NOTICES.md') -PathType Leaf)) {
        $missing += 'MO2-Revamped-THIRD-PARTY-NOTICES.md'
    }
    if ($missing.Count -gt 0) {
        throw "Licence files missing from ${StageRoot}\licenses: $($missing -join ', ')"
    }
}

# ReferenceManifestPath: the manifest of a package the setup also carries (the
# complete one). Every file of the stage is listed, but one the reference has
# with the same path and contents is not packed again: the setup takes it from
# that package (the isolated Elden Ring edition is the complete package's
# files plus its own uninstaller).
function New-PayloadArchive {
    param([string]$StagePath, [string]$ZipPath, [string]$ManifestPath, [string]$ReferenceManifestPath)
    $files = @(Get-ChildItem -LiteralPath $StagePath -File -Recurse -Force | Sort-Object FullName)
    if ($files.Count -eq 0) { throw "Refusing to create an empty payload: $StagePath" }
    $shared = @{}
    if ($ReferenceManifestPath) {
        foreach ($record in (Get-Content -LiteralPath $ReferenceManifestPath -Raw | ConvertFrom-Json).Files) {
            $shared[[string]$record.Path] = [string]$record.Sha256 + ':' + [string]$record.Length
        }
    }
    $rootLength = $StagePath.Length
    $fileRecords = [System.Collections.Generic.List[object]]::new()
    $totalBytes = [long]0
    $stream = [IO.File]::Create($ZipPath)
    $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        foreach ($file in $files) {
            $relative = $file.FullName.Substring($rootLength).TrimStart('\')
            $hashStream = [IO.File]::OpenRead($file.FullName)
            try { $hash = ([BitConverter]::ToString($sha.ComputeHash($hashStream))).Replace('-', '') }
            finally { $hashStream.Dispose() }
            if ($shared[$relative] -ine ($hash + ':' + [long]$file.Length)) {
                $entryName = $relative.Replace('\', '/')
                $entry = $archive.CreateEntry($entryName, [IO.Compression.CompressionLevel]::Optimal)
                $entry.LastWriteTime = [DateTimeOffset]::new(1980, 1, 1, 0, 0, 0, [TimeSpan]::Zero)
                $input = [IO.File]::OpenRead($file.FullName)
                $output = $entry.Open()
                try { $input.CopyTo($output) }
                finally { $output.Dispose(); $input.Dispose() }
            }
            $fileRecords.Add([ordered]@{ Path = $relative; Length = [long]$file.Length; Sha256 = $hash })
            $totalBytes += [long]$file.Length
        }
    } finally {
        $sha.Dispose()
        $archive.Dispose()
    }
    $manifest = [ordered]@{ Version = $version; TotalBytes = $totalBytes; Files = @($fileRecords.ToArray()) }
    $json = ConvertTo-Json -InputObject $manifest -Depth 8
    [IO.File]::WriteAllText($ManifestPath, $json + "`n", [Text.UTF8Encoding]::new($false))
    return $files.Count
}

# ReferenceZipPath: the package the files New-PayloadArchive did not pack
# again come from (see its ReferenceManifestPath)
function Test-PayloadArchive {
    param([string]$ZipPath, [string]$ManifestPath, [string]$ReferenceZipPath)
    $manifest = Get-Content -LiteralPath $ManifestPath -Raw | ConvertFrom-Json
    $archive = [IO.Compression.ZipFile]::OpenRead($ZipPath)
    $reference = if ($ReferenceZipPath) { [IO.Compression.ZipFile]::OpenRead($ReferenceZipPath) } else { $null }
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        if (-not $reference -and $archive.Entries.Count -ne $manifest.Files.Count) {
            throw "ZIP/manifest entry count differs: $ZipPath"
        }
        $entries = @{}
        foreach ($entry in $archive.Entries) {
            $key = $entry.FullName.Replace('/', '\')
            if ($entries.ContainsKey($key)) { throw "Duplicate ZIP entry: $key" }
            $entries[$key] = $entry
        }
        $referenceEntries = @{}
        if ($reference) {
            foreach ($entry in $reference.Entries) { $referenceEntries[$entry.FullName.Replace('/', '\')] = $entry }
        }
        foreach ($record in $manifest.Files) {
            $entry = $entries[$record.Path]
            if ($null -eq $entry) { $entry = $referenceEntries[$record.Path] }
            if ($null -eq $entry -or $entry.Length -ne [long]$record.Length) {
                throw "Payload file is missing or has a different size: $($record.Path)"
            }
            $content = $entry.Open()
            try { $hash = ([BitConverter]::ToString($sha.ComputeHash($content))).Replace('-', '') }
            finally { $content.Dispose() }
            if ($hash -ine [string]$record.Sha256) { throw "Payload hash mismatch: $($record.Path)" }
        }
        $listed = @{}
        foreach ($record in $manifest.Files) { $listed[[string]$record.Path] = $true }
        foreach ($key in $entries.Keys) {
            if (-not $listed.ContainsKey($key)) { throw "A packed file is not in its manifest: $key" }
        }
    } finally {
        $sha.Dispose()
        $archive.Dispose()
        if ($reference) { $reference.Dispose() }
    }
}

# Managed assembly attributes can survive a missing native RT_VERSION resource.
# The Qt window displays its own compiled version. A reused deployment could
# show a different build from the surrounding C# installer and uninstallers.
function Test-QtInstallerVersion {
    param([string]$ZipPath, [string]$ProductVersion)
    $archive = [IO.Compression.ZipFile]::OpenRead($ZipPath)
    try {
        $entries = @($archive.Entries | Where-Object { $_.FullName -ieq 'MO2RevampedSetupQt.exe' })
        if ($entries.Count -ne 1) { throw 'Expected one MO2RevampedSetupQt.exe in the Qt installer runtime.' }
        $stream = $entries[0].Open()
        $bytes = [IO.MemoryStream]::new()
        try {
            $stream.CopyTo($bytes)
            if (-not (Test-QtVersionLiteral -Bytes $bytes.ToArray() -ProductVersion $ProductVersion)) {
                throw "Qt installer version does not match '$ProductVersion'. Rebuild the Qt runtime."
            }
        } finally {
            $bytes.Dispose()
            $stream.Dispose()
        }
    } finally { $archive.Dispose() }
}

# Check what Windows reports for each finished installer and uninstaller.
function Test-SetupVersionResource {
    param([string]$Path, [string]$FileVersion, [string]$ProductVersion)
    if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) { return }
    $info = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($Path)
    if ($info.FileVersion -cne $FileVersion -or $info.ProductVersion -cne $ProductVersion) {
        throw "Missing or incorrect RT_VERSION in '$Path': expected FileVersion '$FileVersion' and ProductVersion '$ProductVersion', found '$($info.FileVersion)' and '$($info.ProductVersion)'."
    }
}

function Test-EmbeddedResources {
    param([string]$InstallerPath, [string[]]$ExpectedResources)
    $assembly = [Reflection.Assembly]::LoadFrom($InstallerPath)
    $actual = @($assembly.GetManifestResourceNames() | Sort-Object)
    $withIcon = @($ExpectedResources)
    if (Test-Path -LiteralPath $iconPath -PathType Leaf) { $withIcon += 'Mo2RevampedSetup.icon.ico' }
    # every language's texts, as Invoke-SetupCompile embeds them
    $withIcon += @(Get-ChildItem -LiteralPath (Join-Path $sourceDir 'texts') -Filter '*.json' -File |
        ForEach-Object { "Mo2RevampedSetup.texts.$($_.Name)" })
    $expected = @($withIcon | Sort-Object)
    if ([string]::Join("`n", $actual) -cne [string]::Join("`n", $expected)) {
        throw "Embedded resources do not match the requested package in $InstallerPath. Found: $([string]::Join(', ', $actual))"
    }
}

# a .cmd build script; its warnings on stderr (vcvars64's "vswhere.exe" not
# found, say) would stop PowerShell with its output redirected, so they're
# passed on as text, and the exit code ($LASTEXITCODE) decides
function Invoke-CmdScript([string]$Path) {
    $previousPreference = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & cmd.exe /c "`"$Path`"" 2>&1 | ForEach-Object { "$_" }
    } finally {
        $ErrorActionPreference = $previousPreference
    }
}

# cov-exclude-begin: top level of the script: the release build itself (compiles the Qt installer, the bridge and the me3 DLL, stages and packs the payloads, compiles the installers); never run by the tests
$bridgePath = Join-Path $buildRoot 'eldenring_mo2_bridge.dll'
Build-QtInstallerRuntime
$bridgeBuildScript = Join-Path $repoRoot 'source\revamped\plugins\basic_games\games\build_bridge.ps1'
& $bridgeBuildScript -ZigPath $ZigPath -OutputPath $bridgePath
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $bridgePath -PathType Leaf)) {
    throw 'Building the Elden Ring native bridge failed.'
}
# ELDEN RING Reforged's Arxan and regulation fixes (Rust, see me3_compat\build.cmd)
$me3CompatSource = Join-Path $repoRoot 'source\revamped\plugins\basic_games\games\me3_compat'
$me3CompatPath = Join-Path $buildRoot 'eldenring_mo2_me3_compat.dll'
# cargo builds under the output folder: in target\ of a deep checkout, link.exe
# fails on paths past 260 characters
$oldCargoTarget = $env:CARGO_TARGET_DIR
try {
    $env:CARGO_TARGET_DIR = Join-Path $buildRoot 'me3'
    Invoke-CmdScript (Join-Path $me3CompatSource 'build.cmd')
} finally {
    $env:CARGO_TARGET_DIR = $oldCargoTarget
}
$me3CompatBuilt = Join-Path $me3CompatSource 'eldenring_mo2_me3_compat.dll'
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $me3CompatBuilt -PathType Leaf)) {
    throw 'Building the Elden Ring me3 compatibility DLL failed.'
}
Copy-Item -LiteralPath $me3CompatBuilt -Destination $me3CompatPath -Force

Test-QtInstallerVersion -ZipPath $script:qtRuntimeZip -ProductVersion $version
$generalUninstallerStub = Join-Path $buildRoot 'unins000-general.exe'
$eldenRingUninstallerStub = Join-Path $buildRoot 'unins000-eldenring.exe'
New-SetupBundle -OutputPath $generalUninstallerStub -Defines @('UNINSTALLER_STUB') -Resources @()
New-SetupBundle -OutputPath $eldenRingUninstallerStub -Defines @('UNINSTALLER_STUB', 'ELDENRING_ONLY_INSTALLER') -Resources @()
Test-SetupVersionResource -Path $generalUninstallerStub -FileVersion $numericVersion -ProductVersion $version
Test-EmbeddedResources -InstallerPath $generalUninstallerStub -ExpectedResources @('Mo2RevampedSetup.qt-runtime.zip', 'Mo2RevampedSetup.worker.exe', 'Mo2RevampedSetup.worker.sha256')
Test-SetupVersionResource -Path $eldenRingUninstallerStub -FileVersion $numericVersion -ProductVersion $version
Test-EmbeddedResources -InstallerPath $eldenRingUninstallerStub -ExpectedResources @('Mo2RevampedSetup.qt-runtime.zip', 'Mo2RevampedSetup.worker.exe', 'Mo2RevampedSetup.worker.sha256')

$fullStage = Join-Path $stageRoot 'complete'
$isolatedStage = Join-Path $stageRoot 'eldenring-isolated'
New-Item -ItemType Directory -Force -Path $fullStage | Out-Null
Copy-ThirdPartyRuntime -SourceRoot $runtimeRoot -DestinationRoot $fullStage `
    -Manifest (Join-Path $PSScriptRoot 'third-party-runtime.sha256')
Copy-UpstreamBinaries -DestinationRoot $fullStage
Copy-OrganizerFiles -DestinationRoot $fullStage
Copy-Mo2Translations -DestinationRoot $fullStage
Copy-PythonPluginOverlay -DestinationRoot $fullStage
Copy-RevampedSources -DestinationRoot $fullStage -BridgePath $bridgePath -Me3CompatPath $me3CompatPath
Copy-OpenSslRuntime -RuntimeSource $openSslRuntimeRoot -DestinationRoot $fullStage
Copy-PythonRuntime -RuntimeSource $pythonRuntimeRoot -DestinationRoot $fullStage
# Qt last: the Qt libraries it copies are the ones everything above imports,
# and it writes dlls\dlls.manifest for what dlls\ then holds
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere -PathType Leaf)) { throw "vswhere.exe was not found: $vswhere" }
$vsRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsRoot) { throw 'No Visual Studio with the C++ x64 tools was found (dumpbin is needed to copy Qt).' }
$msvcVersion = (Get-Content -LiteralPath (Join-Path $vsRoot 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt') -TotalCount 1).Trim()
$dumpbin = Join-Path $vsRoot "VC\Tools\MSVC\$msvcVersion\bin\Hostx64\x64\dumpbin.exe"
if (-not (Test-Path -LiteralPath $dumpbin -PathType Leaf)) { throw "dumpbin.exe was not found: $dumpbin" }
& (Join-Path $PSScriptRoot 'Copy-QtRuntime.ps1') -QtDirectory $qtRuntimeRoot -Destination $fullStage -Dumpbin $dumpbin
Move-WebEngineProcessToDlls -DestinationRoot $fullStage
# the borderless window DLL MO2 loads into the 32-bit games (Fallout 3, New
# Vegas, Oblivion, the original Skyrim) when the Run menu's option is on; see
# source\revamped\borderless
$borderlessSource = Join-Path $repoRoot 'source\revamped\borderless\mo2r_borderless.cpp'
$borderlessBuild = Join-Path $buildRoot 'borderless'
New-Item -ItemType Directory -Force -Path $borderlessBuild | Out-Null
$borderlessDll = Join-Path $borderlessBuild 'mo2r_borderless.dll'
$borderlessCmd = Join-Path $borderlessBuild 'build.cmd'
$devCmd = Join-Path $vsRoot 'Common7\Tools\VsDevCmd.bat'
[IO.File]::WriteAllText($borderlessCmd, (
    "@echo off`r`ncall `"$devCmd`" -no_logo -arch=x86 -host_arch=amd64`r`n" +
    "cl /nologo /O2 /MT /EHsc /W4 /LD /DUNICODE /D_UNICODE `"$borderlessSource`" " +
    "/Fo`"$borderlessBuild\\`" /Fe`"$borderlessDll`" /link user32.lib dwmapi.lib gdi32.lib`r`n"),
    [Text.Encoding]::ASCII)
Invoke-CmdScript $borderlessCmd
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $borderlessDll -PathType Leaf)) {
    throw 'The borderless window DLL did not build.'
}
New-Item -ItemType Directory -Force -Path (Join-Path $fullStage 'borderless') | Out-Null
Copy-Item -LiteralPath $borderlessDll -Destination (Join-Path $fullStage 'borderless\mo2r_borderless.dll') -Force
# Microsoft's Visual C++ runtime for Wine and Proton (see VcRuntime.cs): the
# setup copies it beside ModOrganizer.exe only there, where Wine's own
# versions lack functions MO2 uses. Kept in its own folder, which Windows
# never loads DLLs from: on Windows MO2 uses the installed runtime, which may
# be newer
$redistVersion = (Get-Content -LiteralPath (Join-Path $vsRoot 'VC\Auxiliary\Build\Microsoft.VCRedistVersion.default.txt') -TotalCount 1).Trim()
$redistRoot = Join-Path $vsRoot "VC\Redist\MSVC\$redistVersion\x64"
$wineRuntime = Join-Path $fullStage 'vcruntime-wine'
New-Item -ItemType Directory -Force -Path $wineRuntime | Out-Null
foreach ($name in @('concrt140.dll', 'msvcp140.dll', 'msvcp140_1.dll', 'msvcp140_2.dll', 'msvcp140_atomic_wait.dll',
        'msvcp140_codecvt_ids.dll', 'vcruntime140.dll', 'vcruntime140_1.dll', 'vcomp140.dll')) {
    $folder = if ($name -eq 'vcomp140.dll') { 'Microsoft.VC143.OpenMP' } else { 'Microsoft.VC143.CRT' }
    $source = Join-Path $redistRoot "$folder\$name"
    if (-not (Test-Path -LiteralPath $source -PathType Leaf)) { throw "The Visual C++ runtime file was not found: $source" }
    $signature = Get-AuthenticodeSignature -LiteralPath $source
    if ($signature.Status -ne 'Valid' -or $signature.SignerCertificate.Subject -notmatch '(^|, )O=Microsoft Corporation(,|$)') {
        throw "The Visual C++ runtime file has no valid Microsoft signature: $source"
    }
    $info = (Get-Item -LiteralPath $source).VersionInfo
    # the setup's VcRuntime.Required: older than the toolset may not run MO2
    if ([version]::new($info.FileMajorPart, $info.FileMinorPart, $info.FileBuildPart) -lt [version]'14.44.0') {
        throw "The Visual C++ runtime file is older than 14.44: $source ($($info.FileVersion))"
    }
    Copy-Item -LiteralPath $source -Destination (Join-Path $wineRuntime $name) -Force
}
# our own icuuc.dll for Wine and Proton (source\revamped\wine\icuuc.cpp): Qt 6.12's
# Qt6Core imports ICU's converters from Windows' icuuc.dll, which Wine 10 does not
# have, and Wine then refuses to start MO2 at all. It goes in the same folder, so
# the setup puts it beside ModOrganizer.exe and in dlls\ only under Wine; Windows
# keeps its own
$icuSource = Join-Path $repoRoot 'source\revamped\wine\icuuc.cpp'
$icuBuild = Join-Path $buildRoot 'wine-icuuc'
New-Item -ItemType Directory -Force -Path $icuBuild | Out-Null
$icuDll = Join-Path $icuBuild 'icuuc.dll'
$icuCmd = Join-Path $icuBuild 'build.cmd'
[IO.File]::WriteAllText($icuCmd, (
    "@echo off`r`ncall `"$devCmd`" -no_logo -arch=amd64 -host_arch=amd64`r`n" +
    "cl /nologo /O2 /MT /EHsc /W4 /LD /std:c++17 `"$icuSource`" " +
    "/Fo`"$icuBuild\\`" /Fe`"$icuDll`"`r`n"),
    [Text.Encoding]::ASCII)
Invoke-CmdScript $icuCmd
if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $icuDll -PathType Leaf)) {
    throw 'The icuuc.dll for Wine did not build.'
}
Copy-Item -LiteralPath $icuDll -Destination (Join-Path $wineRuntime 'icuuc.dll') -Force
Copy-Item -LiteralPath $generalUninstallerStub -Destination (Join-Path $fullStage 'unins000.exe') -Force
Copy-RevampedLicenses -DestinationRoot $fullStage
Write-BasicGamesManifest -StageRoot $fullStage
Compile-PythonPlugins -StageRoot $fullStage

New-Item -ItemType Directory -Force -Path $isolatedStage | Out-Null
Copy-RuntimeTree -SourceRoot $fullStage -DestinationRoot $isolatedStage -SkipPlugins
Copy-EldenRingPlugins -SourceRoot $fullStage -DestinationRoot $isolatedStage
Copy-CompiledPythonPlugins -SourceRoot $fullStage -DestinationRoot $isolatedStage
foreach ($rootFile in @('ModOrganizer.exe', 'MO2-Revamped.ini', 'MO2-Revamped.install')) {
    Copy-Item -LiteralPath (Join-Path $fullStage $rootFile) -Destination (Join-Path $isolatedStage $rootFile) -Force
}
Copy-Item -LiteralPath $eldenRingUninstallerStub -Destination (Join-Path $isolatedStage 'unins000.exe') -Force

# Keep the recovery copy outside the plugin scan. Both editions must
# include it in their normal installation and rollback manifests.
foreach ($stage in @($fullStage, $isolatedStage)) {
    $sourceDll = Join-Path $stage 'plugins\installer_fomod.dll'
    $recovery = Join-Path $stage 'revamped-fomod'
    New-Item -ItemType Directory -Force -Path $recovery | Out-Null
    Copy-Item -LiteralPath $sourceDll -Destination $recovery -Force
    $digest = (Get-FileHash -LiteralPath $sourceDll -Algorithm SHA256).Hash.ToLowerInvariant()
    [IO.File]::WriteAllText((Join-Path $recovery 'sha256.txt'), $digest, [Text.Encoding]::ASCII)
}

Test-IsolatedCoreParity -CompleteStage $fullStage -IsolatedStage $isolatedStage
Test-RevampedLicenses -StageRoot $fullStage
Test-RevampedLicenses -StageRoot $isolatedStage
Test-NoLocalBuildPaths -StagePaths @($fullStage, $isolatedStage)

$fullZip = Join-Path $workRoot 'complete-payload.zip'
$fullManifest = Join-Path $workRoot 'complete-payload-manifest.json'
$erZip = Join-Path $workRoot 'eldenring-payload.zip'
$erManifest = Join-Path $workRoot 'eldenring-payload-manifest.json'
$fullCount = New-PayloadArchive -StagePath $fullStage -ZipPath $fullZip -ManifestPath $fullManifest
# the isolated edition: its own list, and in its ZIP only the files the
# complete package does not have the same (its uninstaller); the setup takes
# the rest from the complete package
$erCount = New-PayloadArchive -StagePath $isolatedStage -ZipPath $erZip -ManifestPath $erManifest -ReferenceManifestPath $fullManifest
Test-PayloadArchive -ZipPath $fullZip -ManifestPath $fullManifest
Test-PayloadArchive -ZipPath $erZip -ManifestPath $erManifest -ReferenceZipPath $fullZip

$generalInstaller = Join-Path $releaseRoot "MO2-Revamped-Setup-$version.exe"
$generalResources = @(
    "/resource:$fullZip,Mo2RevampedSetup.payload.zip",
    "/resource:$fullManifest,Mo2RevampedSetup.payload-manifest.json",
    "/resource:$erZip,Mo2RevampedSetup.eldenring-payload.zip",
    "/resource:$erManifest,Mo2RevampedSetup.eldenring-payload-manifest.json"
)
New-SetupBundle -OutputPath $generalInstaller -Defines @() -Resources $generalResources
Test-SetupVersionResource -Path $generalInstaller -FileVersion $numericVersion -ProductVersion $version
Test-EmbeddedResources -InstallerPath $generalInstaller -ExpectedResources @(
    'Mo2RevampedSetup.payload.zip', 'Mo2RevampedSetup.payload-manifest.json',
    'Mo2RevampedSetup.eldenring-payload.zip', 'Mo2RevampedSetup.eldenring-payload-manifest.json',
    'Mo2RevampedSetup.qt-runtime.zip', 'Mo2RevampedSetup.worker.exe', 'Mo2RevampedSetup.worker.sha256'
)

Copy-Item -LiteralPath (Join-Path $repoRoot 'CHANGELOG.md') -Destination $releaseRoot -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination $releaseRoot -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'THIRD-PARTY-NOTICES.md') -Destination $releaseRoot -Force
$releaseLicenseDirectory = Join-Path $releaseRoot 'licenses'
New-Item -ItemType Directory -Force -Path $releaseLicenseDirectory | Out-Null
foreach ($license in @('LGPL-v3.0.txt', 'GCC-RUNTIME-LIBRARY-EXCEPTION.txt', 'MinGW-Winpthreads-BSD.txt')) {
    Copy-Item -LiteralPath (Join-Path $repoRoot ('licenses\' + $license)) -Destination $releaseLicenseDirectory -Force
}
foreach ($document in @('HISTORICAL-CHANGELOG.md', 'RELEASE-AUDIT.md', 'UPSTREAMS.md')) {
    Copy-Item -LiteralPath (Join-Path $repoRoot ('docs\' + $document)) -Destination $releaseRoot -Force
}
$checksumLines = foreach ($file in @($generalInstaller)) {
    $hash = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([IO.Path]::GetFileName($file))"
}
[IO.File]::WriteAllLines((Join-Path $releaseRoot 'SHA256SUMS.txt'), $checksumLines, [Text.UTF8Encoding]::new($false))
Test-NoLocalBuildPaths -StagePaths @($releaseRoot)

Write-Host "Complete payload: $fullCount files; Elden Ring isolated payload: $erCount files."
Write-Host "Release installers are in: $releaseRoot"
# cov-exclude-end
