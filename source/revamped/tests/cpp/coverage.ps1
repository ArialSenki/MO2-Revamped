# MO2 Revamped: line coverage of ALL the standalone C++ test programs (uibase, bsatk, organizer, own,
# usvfs). "own" is MO2 Revamped's code outside those trees: the Bethesda game plugins
# (revamped\games, tests in tests\bethesda) and the installer's C# (compiled with the .NET
# Framework's csc into a library no part of which installs anything; tests in tests\installer).
# me3_compat (Rust, the DLL injected into Elden Ring) is measured by cargo llvm-cov over its unit
# tests (-Only rust, also part of own), and the build and publish scripts (revamped\installer\*.ps1)
# by Pester 6 (-Only powershell, also part of own); both come back as lcov, which
# coverage_report.py reads (marks: // cov-exclude in Rust, # cov-exclude in the scripts).
#
#   powershell -ExecutionPolicy Bypass -File coverage.ps1 [-Out <folder>] [-Only uibase,bsatk,organizer,own,usvfs]
#
# Makes separate coverage builds (/Od /Zi, linked /DEBUG /PROFILE) of the test exes and of a
# copy of uibase.dll compiled from source into -Out (nothing in the CMake build is touched),
# instruments them with Microsoft.CodeCoverage.Console from VS 2022 BuildTools, runs every test
# under `collect`, merges the results and exports Cobertura (-Out\coverage.cobertura.xml, or
# -Out\parts\part*.cobertura.xml for more than -MergeBatch runs: one export of all of them runs
# out of memory). -MergeOnly does just that again over -Out\runs\*.coverage. Then
# coverage_report.py prints the per-module figures, an estimate over all of the sources
# (untested files count as 0%) and the ranked list of files with uncovered lines. Lines that
# can't run are marked in the source (// cov-exclude: reason, see coverage_report.py) and
# listed with their reasons in <Out>\excluded-lines.tsv.
#
# usvfs (x64 only, which is enough for coverage): a copy of source\usvfs goes to -Out\usvfs-src
# (the tests write next to their exes, so the real tree stays clean), is configured with CMake and
# the vcpkg packages of an earlier usvfs build (-UsvfsDeps, manifest mode off, nothing downloaded),
# compiled at /Od with the reproducible-build /pathmap options switched off (the paths in the debug
# info must stay real), and every x64 test exe, usvfs_proxy_x64.exe and usvfs_x64.dll are
# instrumented. The suites run: tvfs_test, shared_test, benaphore_test, thooklib_test, tinjectlib_test,
# maptracker_test, usvfs_proxy_test, usvfs_test_runner and usvfs_global_test_runner (the x86 and ops32
# cases need a 32-bit build and are filtered out). collect also follows the child processes the
# tests start and the processes usvfs is injected into.
#
# uibase tests run on the private desktop (D:\mo2build\scripts\vis\desk.ps1) as run.ps1 does;
# the moc output comes from the uibase CMake build (-UibaseBuild), read only. quiet.cpp is
# linked into the uibase and organizer tests: what they show there makes no sound.
# Before each build and run, memguard.ps1 waits until RAM is under 70%; cl uses /MP4 at most.
param(
  [string]$Out = (Join-Path $env:TEMP 'mo2r-cppcov'),
  [string[]]$Only,
  [string[]]$OnlyTests,   # organizer test names to build and run (with -KeepRuns the other runs stay in the merge)
  [string]$Qt = 'D:\mo2build\Qt\6.12.0\msvc2022_64',
  [string]$Deps = 'D:\mo2build\mo\build',
  [string]$UibaseBuild = '',   # <build>\uibase\src, for its moc output; default: a current one under D:\mo2build (builtlib.ps1)
  [switch]$AllowStale,   # use a -UibaseBuild that isn't current for these sources anyway
  [string]$Python = 'C:\Program Files\Python312\python.exe',
  [string]$VsDevCmd = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat',
  [string]$MemGuard = 'D:\mo2build\scripts\memguard.ps1',
  [string]$Csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe",   # for the installer's C#
  [string]$Desk = 'D:\mo2build\scripts\vis\desk.ps1',
  [string]$CargoBin = "$env:USERPROFILE\.cargo\bin",   # cargo and rustup, for me3_compat (Rust)
  [string]$LlvmCovDir = 'D:\mo2build\tools\cargo-llvm-cov',   # cargo-llvm-cov.exe (and the llvm-tools component of rustup)
  [string]$UsvfsDeps = 'D:\mo2build\usvfs-beta19-out\build64\vcpkg_installed',   # vcpkg packages (x64-windows-static-md, with gtest)
  [string]$ArchiveDir = 'D:\mo2build\upstream-out-612\install',   # archive.lib (libs) and archive.dll + 7z.dll (bin\dlls), for installationmanager_test
  [string]$VcpkgRoot = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\vcpkg',
  [string]$PrebuiltUibase,   # folder with a built uibase.lib/.dll: use it (not instrumented) instead of compiling uibase, for -Only organizer,own
  [switch]$KeepRuns,   # keep the earlier -Out\runs\*.coverage and compiled.txt (to redo one suite with -Only)
  [switch]$ReuseBuilt,   # with -KeepRuns: don't build again a program newer than its sources (changed headers aren't seen: delete the exe)
  [switch]$MergeOnly,   # only merge -Out\runs\*.coverage again and report
  [ValidateRange(1, 1000)][int]$MergeBatch = 40,   # most coverage files in one export
  [string]$PayloadManifest   # optional release payload manifest to check against -PrebuiltUibase
)
$ErrorActionPreference = 'Stop'

# Reject a stale test dependency before creating or clearing the output folder.
if ($PayloadManifest) {
  $requested = @($Only | ForEach-Object { $_ -split ',' })
  if (-not $PrebuiltUibase -or -not $Only -or $MergeOnly -or
      ($requested -notcontains 'organizer' -and $requested -notcontains 'own') -or
      $requested -contains 'uibase') {
    throw 'Use -PayloadManifest with -PrebuiltUibase and -Only organizer or own for a new run.'
  }
  $payload = Get-Content -LiteralPath $PayloadManifest -Raw -Encoding UTF8 | ConvertFrom-Json
  $entry = @($payload.Files | Where-Object { $_.Path -eq 'uibase.dll' })
  if ($entry.Count -ne 1 -or $entry[0].Sha256 -notmatch '^[0-9a-f]{64}$') {
    throw "Expected one uibase.dll with a SHA-256 digest in $PayloadManifest"
  }
  function Assert-PayloadUibase([string]$folder) {
    $actual = (Get-FileHash -LiteralPath (Join-Path $folder 'uibase.dll') -Algorithm SHA256).Hash
    if ($actual -ne $entry[0].Sha256) {
      throw "uibase.dll in $folder differs from release $($payload.Version) in $PayloadManifest"
    }
  }
  Assert-PayloadUibase $PrebuiltUibase
}

$here = $PSScriptRoot
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
$source = (Resolve-Path (Join-Path $here '..\..\..')).Path
$uibaseSrc = Join-Path $source 'upstream\modorganizer_super\uibase\src'
$bsatkSrc = Join-Path $source 'upstream\modorganizer_super\bsatk\src'
$orgSrc = Join-Path $source 'modorganizer\src'
$usvfsSrc = Join-Path $source 'usvfs'
$cov = Join-Path (Split-Path (Split-Path $VsDevCmd)) 'IDE\Extensions\Microsoft\CodeCoverage.Console\Microsoft.CodeCoverage.Console.exe'
if (-not (Test-Path $cov)) { throw "Microsoft.CodeCoverage.Console not found: $cov" }
if ($Only) { $suites = @($Only | ForEach-Object { $_ -split ',' }) } else { $suites = @('uibase', 'bsatk', 'organizer', 'own', 'usvfs') }

$bin = Join-Path $Out 'bin'
$objRoot = Join-Path $Out 'obj'
$runs = Join-Path $Out 'runs'
foreach ($d in $bin, $objRoot, $runs) { New-Item -ItemType Directory -Force $d | Out-Null }
$compiledList = Join-Path $Out 'compiled.txt'
if ($MergeOnly) { $suites = @() }
elseif (-not $KeepRuns) {
  Get-ChildItem $runs -Filter *.coverage -ErrorAction SilentlyContinue | Remove-Item -Force
  Get-ChildItem $runs -Filter *.lcov -ErrorAction SilentlyContinue | Remove-Item -Force
  Remove-Item $compiledList -ErrorAction SilentlyContinue
}

function Wait-Memory {
  & powershell -ExecutionPolicy Bypass -File $MemGuard | Out-Host
  if ($LASTEXITCODE -ne 0) { throw 'memguard: RAM stayed high, not starting' }
}

# the compiler's environment, once
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  $envText = & cmd.exe /c "set `"PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%`" && `"$VsDevCmd`" -no_logo -arch=amd64 -host_arch=amd64 >nul && set"
  foreach ($line in $envText) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($matches[1])" -Value $matches[2] }
  }
}

# cl and link through response files: the paths have spaces
function Invoke-Tool([string]$tool, [string]$name, [string[]]$arguments) {
  Wait-Memory
  $rsp = Join-Path $objRoot "$name.$tool.rsp"
  ($arguments | ForEach-Object { if ($_ -match '\s' -and $_ -notmatch '^"') { "`"$($_ -replace '\\$', '\\')`"" } else { $_ } }) -join "`r`n" |
    Set-Content -Encoding utf8 $rsp
  $log = & "$tool.exe" "@$rsp" 2>&1
  $code = $LASTEXITCODE
  $log | Set-Content -Encoding utf8 (Join-Path $objRoot "$name.$tool.log")
  if ($code -ne 0) {
    $log | Where-Object { "$_" -match '\b(error|fatal)\b' } | Select-Object -First 30 | Out-Host
    throw "$name`: $tool failed ($code)"
  }
}

$covCl = @('/nologo', '/MP4', '/c', '/std:c++20', '/EHsc', '/MD', '/Od', '/Ob0', '/Zi', '/W3', '/utf-8',
  '/Zc:__cplusplus', '/DWIN32', '/D_WINDOWS', '/DNDEBUG', '/DUNICODE', '/D_UNICODE', '/DNOMINMAX')
$covLink = @('/nologo', '/DEBUG', '/PROFILE', '/OPT:NOREF', '/OPT:NOICF', '/INCREMENTAL:NO', '/MACHINE:X64')

$script:reused = $false
function Build-Binary([string]$name, [string[]]$sources, [string[]]$clFlags, [string[]]$linkFlags, [string]$output) {
  $script:reused = $false
  if ($ReuseBuilt -and (Test-Path $output)) {
    $built = (Get-Item $output).LastWriteTime
    if (-not ($sources | Where-Object { $_ -notlike "$runs*" -and (Get-Item $_).LastWriteTime -gt $built })) {
      $script:reused = $true
      return
    }
  }
  $obj = Join-Path $objRoot $name
  New-Item -ItemType Directory -Force $obj | Out-Null
  Get-ChildItem $obj -Filter *.obj -ErrorAction SilentlyContinue | Remove-Item -Force
  Invoke-Tool 'cl' $name ($covCl + $clFlags + @("/Fo$obj\", "/Fd$obj\$name.cl.pdb") + $sources)
  $objs = Get-ChildItem $obj -Filter *.obj | ForEach-Object FullName
  Invoke-Tool 'link' $name ($covLink + $linkFlags + @("/OUT:$output", "/PDB:$([IO.Path]::ChangeExtension($output, '.pdb'))") + $objs)
  # A failed compile or link must not make an untested file look compiled.
  $sources | Add-Content -Encoding utf8 $compiledList
  Write-Host "built $output"
}

function Instrument([string]$file) {
  if ($script:reused) { return }   # it already is
  & $cov instrument --nologo $file | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "instrument failed: $file" }
}

$qtInc = @('include', 'include\QtCore', 'include\QtGui', 'include\QtWidgets', 'include\QtNetwork', 'include\QtQml',
  'include\QtQmlIntegration', 'include\QtQuick', 'include\QtQuickWidgets', 'include\QtOpenGL', 'mkspecs\win32-msvc') |
  ForEach-Object { "/I$Qt\$_" }
$qtLib = @('Qt6Core', 'Qt6Gui', 'Qt6Widgets', 'Qt6Network', 'Qt6Qml', 'Qt6Quick', 'Qt6QuickWidgets', 'Qt6OpenGL') |
  ForEach-Object { "$Qt\lib\$_.lib" }
# Qt's private headers, for the tests that stand in for a running drag (drag_seam.h)
$qtPrivate = @('QtCore', 'QtGui') | ForEach-Object { "/I$Qt\include\$_\6.12.0"; "/I$Qt\include\$_\6.12.0\$_" }
$boost = Join-Path $Deps 'boost_1_85_0'
$needUibase = (($suites -contains 'uibase') -or ($suites -contains 'organizer') -or ($suites -contains 'own')) -and -not ($PrebuiltUibase -and $suites -notcontains 'uibase')

# ---- uibase.dll, coverage copy (sources + moc from the CMake build, flags of uibase.vcxproj)
if ($needUibase) {
  . (Join-Path $here 'builtlib.ps1')
  if ($UibaseBuild) {
    Assert-CurrentLibrary ($UibaseBuild | Split-Path | Split-Path) 'uibase' $source -AllowStale:$AllowStale
  } else {
    $UibaseBuild = (Find-CurrentLibraryBuild 'uibase' $source) + '\uibase\src'
  }
  $autogen = Join-Path $UibaseBuild 'uibase_autogen'
  $mocs = Join-Path $autogen 'mocs_compilation_RelWithDebInfo.cpp'
  if (-not (Test-Path $mocs)) { throw "no moc output in ${autogen}: configure/build uibase with CMake first" }
  $uiSources = @(Get-ChildItem $uibaseSrc -Filter *.cpp | Where-Object Name -ne 'pch.cpp' | ForEach-Object FullName) + $mocs
  $uiFlags = @('/permissive-', '/wd4996', '/FIpch.h',
    "/I$autogen\include_RelWithDebInfo", "/I$(Join-Path $source 'upstream\deps\sip')", "/I$uibaseSrc",
    "/I$uibaseSrc\game_features", "/I$(Join-Path $source 'upstream\modorganizer_super\revamped_fluent')", "/I$boost",
    "/I$(Join-Path $Deps 'spdlog-v1.14.1\include')",
    '/D_CRT_SECURE_NO_WARNINGS', '/DBOOST_CONFIG_SUPPRESS_OUTDATED_MESSAGE', '/D_SILENCE_CXX17_CODECVT_HEADER_DEPRECATION_WARNING',
    '/DQT_MESSAGELOGCONTEXT', '/DGITID=\"coverage\"', '/DUIBASE_EXPORT', '/Duibase_EXPORTS', '/DQT_NO_DEBUG',
    '/D_ENABLE_EXTENDED_ALIGNED_STORAGE', '/DWIN64', '/D_WIN64', '/DSPDLOG_USE_STD_FORMAT',
    '/DQT_CORE_LIB', '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', '/DQT_NETWORK_LIB', '/DQT_QML_LIB', '/DQT_QUICK_LIB',
    '/DQT_QUICKWIDGETS_LIB', '/DQT_OPENGL_LIB', '/DQT_QMLINTEGRATION_LIB') + $qtInc
  $blib = "$boost\lib64-msvc-14.3\lib"
  $uiLink = @('/DLL', "/IMPLIB:$bin\uibase.lib", "/LIBPATH:$blib") + $qtLib + @(
    'version.lib', 'dbghelp.lib', 'user32.lib', 'ws2_32.lib', 'shell32.lib', 'mpr.lib', 'userenv.lib', 'd3d11.lib',
    'dxgi.lib', 'dxguid.lib', 'd3d12.lib', 'gdi32.lib', 'ole32.lib', 'oleaut32.lib', 'uuid.lib', 'comdlg32.lib', 'advapi32.lib')
  Build-Binary 'uibase' $uiSources $uiFlags $uiLink "$bin\uibase.dll"
  Instrument "$bin\uibase.dll"
}
if ($PrebuiltUibase -and -not $needUibase) { Copy-Item "$PrebuiltUibase\uibase.dll", "$PrebuiltUibase\uibase.lib" $bin -Force }
if ($PayloadManifest) { Assert-PayloadUibase $bin }
$uibaseLib = "$bin\uibase.lib"

# the object that keeps the Qt tests silent, linked into each of them
$quiet = @()
if (($suites -contains 'uibase') -or ($suites -contains 'organizer') -or ($suites -contains 'own')) {
  $quiet = @(Join-Path $objRoot 'quiet.obj')
  Invoke-Tool 'cl' 'quiet' ($covCl + @('/permissive-', '/DQT_NO_DEBUG', "/Fo$($quiet[0])", "/Fd$objRoot\quiet.cl.pdb") +
    $qtInc + @(Join-Path $here 'quiet.cpp'))
}

# test name, exe, arguments, on the private desktop?
$tests = @()

# ---- uibase tests (test_lines without AddressSanitizer here: it doesn't mix with the instrumentation)
if ($suites -contains 'uibase') {
  $dir = Join-Path $here 'uibase'
  foreach ($t in 'versioninfo', 'utility', 'fileversion', 'log', 'misc', 'ifiletree', 'shell', 'json', 'logic', 'files', 'gui', 'widgets_small', 'report', 'textviewer', 'tutorial', 'filterwidget', 'lines') {
    $exe = "$bin\test_$t.exe"
    Build-Binary "test_$t" @("$dir\test_$t.cpp") (@('/permissive-', '/wd4996', '/DQT_NO_DEBUG', "/I$dir", "/I$uibaseSrc", "/I$uibaseSrc\game_features") + $qtInc + @(if ($t -eq 'widgets_small') { $qtPrivate })) `
      (@($uibaseLib) + $(if ($t -eq 'tutorial') { $qtLib[0..2] + $qtLib[4..6] } else { $qtLib[0..2] }) + @('version.lib', 'shell32.lib', 'ole32.lib', 'user32.lib') + $quiet) $exe
    Instrument $exe
    $tests += @{ Name = "test_$t"; Exe = $exe; Args = @('--out', "$runs\test_$t.log"); Desk = $true }
  }
}

# ---- bsatk: its sources compiled in
if ($suites -contains 'bsatk') {
  $zlib = Join-Path $Deps 'zlib-v1.3.1'
  $lz4 = Join-Path $Deps 'lz4-v1.9.4'
  $exe = "$bin\bsatk_reader_test.exe"
  $srcs = @(Join-Path $here 'bsatk\bsatk_reader_test.cpp') + (Get-ChildItem $bsatkSrc -Filter *.cpp | ForEach-Object FullName)
  Build-Binary 'bsatk_reader_test' $srcs @('/permissive', '/D_CRT_SECURE_NO_WARNINGS', '/DBOOST_CONFIG_SUPPRESS_OUTDATED_MESSAGE',
    "/I$bsatkSrc", "/I$boost", "/I$Deps\DirectXTex\Include", "/I$zlib\include", "/I$lz4\lib") `
    @("/LIBPATH:$boost\lib64-msvc-14.3\lib", "$zlib\lib\zlibstatic.lib", "$lz4\bin\liblz4.lib") $exe
  Copy-Item "$lz4\bin\liblz4.dll" $bin -Force
  Instrument $exe
  $work = Join-Path $runs 'work-bsatk'
  New-Item -ItemType Directory -Force $work | Out-Null
  $tests += @{ Name = 'bsatk_reader_test'; Exe = $exe; Args = @($work); Desk = $false }
}

# ---- organizer: only the sources each test needs, as organizer\run.ps1 does
if ($suites -contains 'organizer') {
  $dir = Join-Path $here 'organizer'
  $fixtures = Join-Path $runs 'fixtures'
  New-Item -ItemType Directory -Force $fixtures | Out-Null
  Wait-Memory
  Push-Location $fixtures
  try {
    & cl.exe /nologo /LD /MD "$dir\fixtures\fake_proxy.cpp" /Fe:d3d11.dll | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_proxy didn''t build' }
    & cl.exe /nologo /MD "$dir\fixtures\fake_game.cpp" /Fe:game.exe d3d11.lib | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_game didn''t build' }
    # the mod's copy of the proxy (returns 42), for importpatch_test
    New-Item -ItemType Directory -Force alt | Out-Null
    Push-Location alt
    try {
      & cl.exe /nologo /LD /MD /DPROXY_RESULT=42 "$dir\fixtures\fake_proxy.cpp" /Fe:d3d11.dll | Out-Null
      if ($LASTEXITCODE -ne 0) { throw 'alt fake_proxy didn''t build' }
    } finally { Pop-Location }
    # a second proxy, a game that imports both, and a DLL without exports (rootlaunch_test)
    & cl.exe /nologo /LD /MD /DPROXY_FN=ProxyExport2 "$dir\fixtures\fake_proxy.cpp" /Fe:dxgi.dll | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'dxgi fake_proxy didn''t build' }
    & cl.exe /nologo /MD "$dir\fixtures\fake_game2.cpp" /Fe:game2.exe d3d11.lib dxgi.lib | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_game2 didn''t build' }
    & cl.exe /nologo /LD /MD "$dir\fixtures\fake_noexport.cpp" /Fe:noexport.dll | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_noexport didn''t build' }
    # the harmless program of the tests that start processes (spawn_test, processrunner_test)
    & cl.exe /nologo /MD "$dir\fixtures\fake_tool.cpp" /Fe:tool.exe | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_tool didn''t build' }
    # stand-ins for SkyrimSE.exe with a version resource (nolvus_test)
    & rc.exe /nologo /fo skyrim.res "$dir\fixtures\fake_skyrim.rc" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_skyrim.rc didn''t build' }
    & rc.exe /nologo /DFILEONLY /fo skyrim_fileonly.res "$dir\fixtures\fake_skyrim.rc" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_skyrim.rc (file version only) didn''t build' }
    & cl.exe /nologo /MD "$dir\fixtures\fake_tool.cpp" skyrim.res /Fe:skyrim.exe | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'skyrim.exe didn''t build' }
    & cl.exe /nologo /MD "$dir\fixtures\fake_tool.cpp" skyrim_fileonly.res /Fe:skyrim_fileonly.exe | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'skyrim_fileonly.exe didn''t build' }
    # stand-ins for WinRAR.exe (winrarfallback_test): version 7.13, 7.01 and no version resource
    foreach ($wr in @(@('new', ''), @('old', '/DOLD'), @('none', $null))) {
      New-Item -ItemType Directory -Force "winrar-$($wr[0])" | Out-Null
      $resFile = @()
      if ($null -ne $wr[1]) {
        $rcArgs = @('/nologo') + $(if ($wr[1]) { @($wr[1]) } else { @() }) + @('/fo', "winrar-$($wr[0]).res", "$dir\fixtures\fake_winrar.rc")
        & rc.exe @rcArgs | Out-Null
        if ($LASTEXITCODE -ne 0) { throw 'fake_winrar.rc didn''t build' }
        $resFile = @("winrar-$($wr[0]).res")
      }
      & cl.exe /nologo /MD "$dir\fixtures\fake_winrar.cpp" @resFile "/Fewinrar-$($wr[0])\WinRAR.exe" | Out-Null
      if ($LASTEXITCODE -ne 0) { throw "fake_winrar ($($wr[0])) didn't build" }
    }
    & cl.exe /nologo /MD "$dir\fixtures\fake_admin.cpp" /Fe:admin.exe /link /MANIFEST:EMBED /MANIFESTUAC:NO "/MANIFESTINPUT:$dir\fixtures\admin.manifest" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'fake_admin didn''t build' }
    # real Qt plugin DLLs (plugincontainer_test, gamestub_test), when one of those is built
    if (-not $OnlyTests -or ($OnlyTests -split ',' | Where-Object { $_ -in 'plugincontainer_test', 'gamestub_test' })) {
      $qtPluginDir = Join-Path $fixtures 'qtplugins'
      New-Item -ItemType Directory -Force $qtPluginDir | Out-Null
      $pluginInc = @("-I$dir", "-I$orgSrc", "-I$uibaseSrc", "-I$uibaseSrc\game_features", "-I$Qt\include", "-I$Qt\include\QtCore",
        "-I$Qt\include\QtGui", "-I$Qt\include\QtWidgets")
      & "$Qt\bin\moc.exe" "$dir\plugincontainer_plugins.h" -o "$qtPluginDir\moc_plugins.cpp" @pluginInc | Out-Null
      if ($LASTEXITCODE -ne 0) { throw 'moc of plugincontainer_plugins.h failed' }
      foreach ($qp in @(@('tool_plugin', @()), @('game_plugin', @('-DPLUGIN_GAME')),
                        @('fomod_plugin', @('-DPLUGIN_FOMOD')))) {
        $obj = Join-Path $qtPluginDir $qp[0]
        New-Item -ItemType Directory -Force $obj | Out-Null
        & "$Qt\bin\moc.exe" "$dir\fixtures\fake_qtplugin.cpp" -o "$obj\fake_qtplugin.moc" @pluginInc @($qp[1]) | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "moc of fake_qtplugin.cpp ($($qp[0])) failed" }
        & cl.exe /nologo /LD /MD /std:c++20 /EHsc /permissive- /Zc:__cplusplus /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DQT_NO_DEBUG `
          @($pluginInc -replace '^-', '/') "/I$obj" @($qp[1] -replace '^-', '/') "$dir\fixtures\fake_qtplugin.cpp" "$qtPluginDir\moc_plugins.cpp" `
          "/Fo$obj\\" "/Fe$qtPluginDir\$($qp[0]).dll" /link "$Qt\lib\Qt6Core.lib" "$Qt\lib\Qt6Gui.lib" "$Qt\lib\Qt6Widgets.lib" $uibaseLib | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "$($qp[0]).dll didn't build" }
      }
    }
    # the 32-bit stand-ins of importpatch_test (the x86 toolchain, in a shell of its own)
    & cmd.exe /c "`"$dir\fixtures\build_x86.cmd`" `"$dir\fixtures`" `"$fixtures`"" | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'the 32-bit fixtures didn''t build' }
  } finally { Pop-Location }
  $orgFlags = @('/permissive-', '/DWIN32_LEAN_AND_MEAN', "/I$Qt\include", "/I$Qt\include\QtCore", "/I$Qt\include\QtGui", "/I$orgSrc", "/I$uibaseSrc")
  # the logic tests compile organizer sources that expect the precompiled header's includes (test_prelude.h
  # stands in for it), the boost, bsatk and Qt headers, and no WIN32_LEAN_AND_MEAN
  $logicFlags = @('/permissive-', '/DQT_NO_DEBUG', '/DBOOST_CONFIG_SUPPRESS_OUTDATED_MESSAGE', '/D_CRT_SECURE_NO_WARNINGS', "/FI$dir\test_prelude.h",
    "/I$dir", "/I$here\uibase", "/I$orgSrc", "/I$uibaseSrc", "/I$uibaseSrc\game_features", "/I$bsatkSrc", "/I$boost", "/I$Deps\spdlog-v1.14.1\include",
    "/I$Deps\DirectXTex\Include", "/I$Deps\zlib-v1.3.1\include", "/I$Deps\lz4-v1.9.4\lib", "/I$source\upstream\modorganizer_super\lootcli\include",
    "/I$source\upstream\modorganizer_super\archive\src", "/I$source\upstream\modorganizer_super\esptk\src",
    "/I$source\usvfs\include\usvfs", "/I$source\upstream\modorganizer_super\githubpp\src",
    "/I$Qt\include", "/I$Qt\include\QtCore", "/I$Qt\include\QtGui", "/I$Qt\include\QtWidgets", "/I$Qt\include\QtNetwork", "/I$Qt\include\QtTest")
  $logicLibs = @("/LIBPATH:$boost\lib64-msvc-14.3\lib", "$Qt\lib\Qt6Core.lib", "$Qt\lib\Qt6Gui.lib", "$Qt\lib\Qt6Widgets.lib", "$Qt\lib\Qt6Network.lib", $uibaseLib,
    'advapi32.lib', 'user32.lib', 'shell32.lib', 'ole32.lib', 'oleaut32.lib', 'version.lib', 'dbghelp.lib', 'shlwapi.lib', 'gdi32.lib')
  $bsatkAll = @(Get-ChildItem $bsatkSrc -Filter *.cpp | ForEach-Object FullName)
  $bsatkLibs = @("$Deps\zlib-v1.3.1\lib\zlibstatic.lib", "$Deps\lz4-v1.9.4\bin\liblz4.lib")
  $espAll = @(Get-ChildItem (Join-Path $source 'upstream\modorganizer_super\esptk\src') -Filter *.cpp | ForEach-Object FullName)
  Copy-Item "$Deps\lz4-v1.9.4\bin\liblz4.dll" $bin -Force
  Copy-Item "$Deps\libbsarch-0.0.12-release-x64\libbsarch.dll" $bin -Force
  # archive.dll loads "dlls/7z.dll" (relative to the working folder, which the test sets to its exe's)
  if (Test-Path "$ArchiveDir\bin\dlls\archive.dll") {
    New-Item -ItemType Directory -Force "$bin\dlls" | Out-Null
    Copy-Item "$ArchiveDir\bin\dlls\archive.dll" $bin -Force
    Copy-Item "$ArchiveDir\bin\dlls\7z.dll" "$bin\dlls" -Force
  }
  $org = @(
    @{ Name = 'collection_names_test'; Src = @('collectionnames.cpp', 'collectionfiles.cpp', 'collectionmanifest.cpp');
       Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @((Join-Path $runs 'work-names')) },
    @{ Name = 'download_url_test'; Src = @('downloadurl.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @() },
    @{ Name = 'rootlaunch_test'; Src = @('rootlaunch.cpp', 'rootcopy.cpp', 'importpatch.cpp');
       Libs = @("$Qt\lib\Qt6Core.lib", 'advapi32.lib', 'user32.lib'); Args = @($fixtures, (Join-Path $runs 'work-rootlaunch')) },
    @{ Name = 'nexus_oauth_test'; Src = @('nexusoauthcore.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'wabbajack_merge_test'; Src = @('wabbajackfiles.cpp', 'wabbajackhash.cpp', 'collectionfiles.cpp');
       Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @((Join-Path $runs 'work-wabbajack-merge')) },
    @{ Name = 'merge_staging_test'; Src = @('mergestaging.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @((Join-Path $runs 'work-merge')) },
    @{ Name = 'download_drop_test'; Src = @('downloaddrop.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'testerevents_test'; Src = @('testerevents.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @((Join-Path $runs 'work-tester')) },
    @{ Name = 'collection_files_test'; Src = @('collectionfiles.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'collection_manifest_test'; Src = @('collectionmanifest.cpp', 'collectionfiles.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'rootcopy_test'; Src = @('rootcopy.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", 'advapi32.lib', 'user32.lib');
       Args = @((Join-Path $runs 'work-rootcopy')) },
    @{ Name = 'deployengine_test'; Src = @('deployengine.cpp', 'rootcopy.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", 'advapi32.lib', 'user32.lib');
       Args = @((Join-Path $runs 'work-deploy')) },
    @{ Name = 'deploymentapi_test'; Src = @('deploymentapi.cpp', 'deployengine.cpp', 'rootcopy.cpp'); Moc = @("$dir\deploymentapi_plugin.h");
       Libs = @("$Qt\lib\Qt6Core.lib", 'advapi32.lib', 'user32.lib'); Args = @((Join-Path $runs 'work-deploymentapi')) },
    @{ Name = 'gamearchives_test'; Src = @('gamearchives.cpp'); Moc = @("$dir\gamearchives_plugin.h");
       Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'importpatch_test'; Src = @('importpatch.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", 'user32.lib');
       Args = @($fixtures, (Join-Path $runs 'work-importpatch')) },
    @{ Name = 'csv_server_test'; Src = @('csvbuilder.cpp', 'serverinfo.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @() },
    @{ Name = 'bbcode_test'; Src = @('bbcode.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @() },
    @{ Name = 'downloadgroups_test'; Src = @('downloadgroups.cpp'); Moc = @('downloadgroups.h');
       Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @((Join-Path $runs 'work-downloadgroups')) },
    @{ Name = 'downloadrules_test'; Src = @('downloadrules.cpp'); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'installslots_test'; Src = @('installslots.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib);
       Args = @((Join-Path $runs 'work-installslots')) },
    @{ Name = 'modrules_test'; Src = @('modrules.cpp'); Libs = @("$Qt\lib\Qt6Core.lib", $uibaseLib); Args = @() },
    @{ Name = 'pluginorder_test'; Src = @(); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @() },
    @{ Name = 'translations_test'; Src = @(); Libs = @("$Qt\lib\Qt6Core.lib"); Args = @($source) },
    @{ Name = 'tlsbackend_test'; Src = @(); Libs = @("$Qt\lib\Qt6Core.lib", "$Qt\lib\Qt6Network.lib");
       Args = @($source, "$Qt\plugins", "$Deps\openssl-3.3.0") },
    @{ Name = 'shared_test'; Logic = $true; Src = @('shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp',
         'shared/directoryentry.cpp', 'shared/filesorigin.cpp', 'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs; Args = @('--out', (Join-Path $runs 'shared_test.log')); Desk = $true },
    @{ Name = 'categories_test'; Logic = $true; Src = @('categories.cpp'); Moc = @('categories.h'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'categories_test.log')); Desk = $true },
    @{ Name = 'moshortcut_test'; Logic = $true; Src = @('moshortcut.cpp'); Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'moshortcut_test.log')); Desk = $true },
    @{ Name = 'filerenamer_test'; Logic = $true; Src = @('filerenamer.cpp'); Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'filerenamer_test.log')); Desk = $true },
    @{ Name = 'executableslist_test'; Logic = $true; Src = @('executableslist.cpp'); Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'executableslist_test.log')); Desk = $true },
    @{ Name = 'multiprocess_test'; Logic = $true; Src = @('multiprocess.cpp', 'envwindows.cpp'); Moc = @('multiprocess.h'); Flags = @('/DMO2R_TEST_SUFFIX=unittest');
       Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'multiprocess_test.log')); Desk = $true },
    @{ Name = 'env_test'; Logic = $true; Src = @('env.cpp', 'envfs.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp'); Libs = $logicLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'env_test.log')); Desk = $true },
    @{ Name = 'settingsutilities_test'; Logic = $true; Src = @('settingsutilities.cpp'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'settingsutilities_test.log')); Desk = $true },
    @{ Name = 'installdecisions_test'; Logic = $true; Src = @('installationdecisions.cpp'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'installdecisions_test.log')); Desk = $true },
    @{ Name = 'downloadlogic_test'; Logic = $true; Src = @('downloadlogic.cpp', 'bbcode.cpp', 'serverinfo.cpp'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'downloadlogic_test.log')); Desk = $true },
    @{ Name = 'downloadmanager_test'; Logic = $true; Moc = @('downloadmanager.h');
       Src = @('downloadmanager.cpp', 'downloadlogic.cpp', 'downloadrules.cpp', 'downloadurl.cpp', 'bbcode.cpp', 'serverinfo.cpp',
         'testerevents.cpp', 'collectionmanifest.cpp', 'collectionfiles.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib'); Args = @('--out', (Join-Path $runs 'downloadmanager_test.log')); Desk = $true },
    @{ Name = 'installationmanager_test'; Logic = $true; Moc = @('installationmanager.h');
       Src = @('installationmanager.cpp', 'installationdecisions.cpp', 'installslots.cpp', 'mergestaging.cpp', 'archivefiletree.cpp',
         'winrarfallback.cpp', 'testerevents.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib"); Args = @('--out', (Join-Path $runs 'installationmanager_test.log')); Desk = $true },
    @{ Name = 'pluginlist_test'; Logic = $true; Moc = @('pluginlist.h');
       Src = @('pluginlist.cpp', 'lootreport.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp',
         'shared/directoryentry.cpp', 'shared/filesorigin.cpp', 'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp') + $bsatkAll + $espAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'pluginlist_test.log')); Desk = $true },
    @{ Name = 'modlist_test'; Logic = $true; Moc = @('modlist.h', 'modinfo.h', 'categories.h', 'usertheme.h');
       Src = @('modlist.cpp', 'modrules.cpp', 'modlistdropinfo.cpp', 'categories.cpp', 'fluenticons.cpp', 'usertheme.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'modlist_test.log')); Desk = $true },
    @{ Name = 'settings_test'; Logic = $true; Moc = @('settings.h');
       Src = @('settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'settings_test.log')); Desk = $true },
    @{ Name = 'profile_test'; Logic = $true; Moc = @('settings.h', 'profile.h', 'modinfo.h', 'game_features.h');
       Src = @('profile.cpp', 'modrules.cpp', 'testerevents.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
         'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'profile_test.log')); Desk = $true },
    @{ Name = 'collectionsession_test'; Logic = $true; Moc = @('collectionsession.h');
       Src = @('collectionsession.cpp', 'collectionmanifest.cpp', 'collectionfiles.cpp', 'collectionnames.cpp', 'testerevents.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'collectionsession_test.log')); Desk = $false },
    # a collection's window over the real session and the fake host of collectionsession_test; Nexus,
    # the core, the settings and the network are stand-ins (collectionui_fakes.h); offscreen (its own
    # clipboard)
    @{ Name = 'collectiondialog_test'; Logic = $true; Flags = @("/FI$dir\collectionui_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
       Moc = @('collectionsession.h', 'collectiondialog.h', 'collectionbrowser.h', 'screenfitter.h', 'fluentswitch.h', 'usertheme.h',
         "$dir\collectionui_fakes.h");
       Src = @('collectionsession.cpp', 'collectionmanifest.cpp', 'collectionfiles.cpp', 'collectionnames.cpp', 'testerevents.cpp',
         'collectionbrowser.cpp', 'screenfitter.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp',
         'usertheme.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
         'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", "$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'collectiondialog_test.log'), '-platform', 'offscreen'); Desk = $true },
    # the collections' gallery, with the same stand-ins; offscreen (its own clipboard)
    @{ Name = 'collectionbrowser_test'; Logic = $true; Flags = @("/FI$dir\collectionui_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
       Moc = @('collectionbrowser.h', 'screenfitter.h', 'usertheme.h', "$dir\collectionui_fakes.h");
       Src = @('collectionbrowser.cpp', 'screenfitter.cpp', 'fluenticons.cpp', 'usertheme.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", "$Qt\lib\Qt6Test.lib");
       Args = @('--out', (Join-Path $runs 'collectionbrowser_test.log'), '-platform', 'offscreen'); Desk = $true },
    @{ Name = 'wabbajackinstaller_test'; Logic = $true;
       Src = @('wabbajackinstaller.cpp', 'wabbajackfiles.cpp', 'wabbajackhash.cpp', 'wabbajacklist.cpp', 'collectionfiles.cpp');
       Flags = @("/I$Deps\libbsarch-0.0.12-release-x64");
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", "$Deps\libbsarch-0.0.12-release-x64\libbsarch.lib",
         "$Deps\DirectXTex\Lib\Release\DirectXTex.lib", 'd3d11.lib', 'dxgi.lib', 'dxguid.lib', 'windowscodecs.lib');
       Args = @('--out', (Join-Path $runs 'wabbajackinstaller_test.log')); Desk = $false },
    # the window of a Wabbajack list over stand-ins for the core and the instances (private desktop)
    @{ Name = 'wabbajackdialog_test'; Logic = $true;
       Moc = @('wabbajackdialog.h', 'wabbajackdownloads.h', 'settings.h', 'screenfitter.h', 'usertheme.h');
       Src = @('wabbajackdialog.cpp', 'wabbajackdownloads.cpp', 'wabbajackinstaller.cpp', 'wabbajackfiles.cpp', 'wabbajackhash.cpp',
         'wabbajacklist.cpp', 'collectionfiles.cpp', 'testerevents.cpp', 'screenfitter.cpp', 'fluenticons.cpp', 'usertheme.cpp',
         'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Flags = @("/I$Qt\include\QtConcurrent", "/I$Deps\libbsarch-0.0.12-release-x64", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
       Libs = $logicLibs + $bsatkLibs + @("$ArchiveDir\libs\archive.lib", "$Deps\libbsarch-0.0.12-release-x64\libbsarch.lib",
         "$Deps\DirectXTex\Lib\Release\DirectXTex.lib", 'd3d11.lib', 'dxgi.lib', 'dxguid.lib', 'windowscodecs.lib',
         "$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'wabbajackdialog_test.log')); Desk = $true },
    # the gallery of Wabbajack's lists, over stand-ins for the network and the settings (collectionui_fakes.h);
    # wabbajackbrowser.cpp is part of the test's own source; offscreen (its own clipboard)
    @{ Name = 'wabbajackbrowser_test'; Logic = $true; Moc = @('wabbajackbrowser.h', 'wabbajackdownloads.h', 'collectionbrowser.h',
         'screenfitter.h', 'usertheme.h', "$dir\collectionui_fakes.h");
       Src = @('collectionbrowser.cpp', 'wabbajackdownloads.cpp', 'wabbajackhash.cpp', 'wabbajacklist.cpp', 'screenfitter.cpp',
         'fluenticons.cpp', 'usertheme.cpp');
       Flags = @("/FI$dir\collectionui_fakes.h", "/I$Qt\include\QtConcurrent", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", "$Deps\zlib-v1.3.1\lib\zlibstatic.lib", "$Qt\lib\Qt6Test.lib");
       Args = @('--out', (Join-Path $runs 'wabbajackbrowser_test.log'), '-platform', 'offscreen'); Desk = $true },
    # a list installed from its window over real files, the installer and the download queue; the core,
    # the settings and the instances are stand-ins (wabbajackui_fakes.h) and wabbajackdialog.cpp is part
    # of the test's own source; offscreen
    @{ Name = 'wabbajackinstall_test'; Logic = $true;
       Moc = @('wabbajackdialog.h', 'wabbajackdownloads.h', 'screenfitter.h', 'usertheme.h');
       Src = @('wabbajackdownloads.cpp', 'wabbajackinstaller.cpp', 'wabbajackfiles.cpp', 'wabbajackhash.cpp', 'wabbajacklist.cpp',
         'collectionfiles.cpp', 'testerevents.cpp', 'screenfitter.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp');
       Flags = @("/FI$dir\wabbajackui_fakes.h", "/I$Qt\include\QtConcurrent", "/I$Deps\libbsarch-0.0.12-release-x64", '/DQT_GUI_LIB',
         '/DQT_WIDGETS_LIB');
       Libs = $logicLibs + $bsatkLibs + @("$ArchiveDir\libs\archive.lib", "$Deps\libbsarch-0.0.12-release-x64\libbsarch.lib",
         "$Deps\DirectXTex\Lib\Release\DirectXTex.lib", 'd3d11.lib', 'dxgi.lib', 'dxguid.lib', 'windowscodecs.lib',
         "$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'wabbajackinstall_test.log'), '-platform', 'offscreen'); Desk = $true },
    @{ Name = 'wabbajacklist_test'; Logic = $true; Src = @('wabbajacklist.cpp', 'wabbajackhash.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib"); Args = @('--out', (Join-Path $runs 'wabbajacklist_test.log')); Desk = $false },
    @{ Name = 'wabbajackdownloads_test'; Logic = $true; Moc = @('wabbajackdownloads.h');
       Src = @('wabbajackdownloads.cpp', 'wabbajackhash.cpp', 'wabbajacklist.cpp');
       Flags = @("/I$Qt\include\QtConcurrent");
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib", "$Deps\zlib-v1.3.1\lib\zlibstatic.lib", "$Qt\lib\Qt6Test.lib");
       Args = @('--out', (Join-Path $runs 'wabbajackdownloads_test.log')); Desk = $false },
    @{ Name = 'wabbajackinstance_test'; Logic = $true;
       Src = @('wabbajackinstance.cpp', 'wabbajackfiles.cpp', 'wabbajackhash.cpp', 'collectionfiles.cpp');
       Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'wabbajackinstance_test.log')); Desk = $true },
    @{ Name = 'nexus_test'; Logic = $true; Moc = @('nexusinterface.h', 'nxmaccessmanager.h', 'nexusoauth.h', 'settings.h', 'persistentcookiejar.h',
         'selectiondialog.h', 'plugincontainer.h', 'gamestub.h', 'game_features.h', "$dir\nexustest_receiver.h");
       Uic = @('validationprogressdialog', 'selectiondialog'); Res = 'nexus_test.rc'; Flags = @("/I$Qt\include\QtWebSockets");
       Src = @('nexusinterface.cpp', 'nxmaccessmanager.cpp', 'nexusoauth.cpp', 'nexusoauthcore.cpp', 'bbcode.cpp', 'selectiondialog.cpp',
         'persistentcookiejar.cpp', 'apiuseraccount.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'plugincontainer.cpp', 'gamestub.cpp', 'game_features.cpp', 'previewgenerator.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", "$Qt\lib\Qt6WebSockets.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'nexus_test.log')); Desk = $true },
    @{ Name = 'processrunner_test'; Logic = $true; Moc = @('settings.h', 'profile.h', 'modinfo.h', 'game_features.h');
       Flags = @('/DDLLEXPORT=', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
       Src = @('processrunner.cpp', 'spawn.cpp', 'moshortcut.cpp', 'profile.cpp', 'modrules.cpp', 'testerevents.cpp', 'settings.cpp',
         'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'rootlaunch.cpp',
         'rootcopy.cpp', 'importpatch.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'processrunner_test.log'), $fixtures); Desk = $true },
    @{ Name = 'spawn_test'; Logic = $true; Moc = @('settings.h');
       Flags = @('/DDLLEXPORT=', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
       Src = @('spawn.cpp', 'importpatch.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'spawn_test.log'), $fixtures); Desk = $true },
    @{ Name = 'nolvus_test'; Logic = $true; Moc = @('settings.h');
       Src = @('nolvus.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'nolvus_test.log'), $fixtures); Desk = $true },
    @{ Name = 'filetrees_test'; Logic = $true;
       Src = @('archivefiletree.cpp', 'qdirfiletree.cpp', 'virtualfiletree.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
         'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp',
         'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp', 'envfs.cpp', 'env.cpp',
         'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'filetrees_test.log')); Desk = $true },
    @{ Name = 'headers_test'; Logic = $true; Src = @(); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'headers_test.log')); Desk = $true },
    @{ Name = 'loot_test'; Logic = $true; Moc = @('loot.h');
       Src = @('loot.cpp', 'lootreport.cpp'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'loot_test.log'), $fixtures); Desk = $false },
    @{ Name = 'instancemanager_test'; Logic = $true; Moc = @('settings.h');
       Src = @('instancemanager.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'instancemanager_test.log')); Desk = $true },
    @{ Name = 'nolvustransfer_test'; Logic = $true; Moc = @('settings.h');
       Src = @('nolvustransfer.cpp', 'nolvus.cpp', 'instancemanager.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp',
         'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'nolvustransfer_test.log')); Desk = $true },
    @{ Name = 'plugincontainer_test'; Logic = $true;
       Moc = @('settings.h', 'plugincontainer.h', 'game_features.h', 'gamestub.h', "$dir\plugincontainer_plugins.h");
       Src = @('plugincontainer.cpp', 'gamestub.cpp', 'game_features.cpp', 'previewgenerator.cpp', 'instancemanager.cpp', 'settings.cpp',
         'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp',
         'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
         'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'plugincontainer_test.log'), $fixtures); Desk = $true },
    @{ Name = 'winrarfallback_test'; Logic = $true; Src = @('winrarfallback.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib"); Args = @('--out', (Join-Path $runs 'winrarfallback_test.log'), $fixtures); Desk = $true },
    @{ Name = 'scriptextendersetup_test'; Logic = $true; Src = @('scriptextendersetup.cpp', 'archivefiletree.cpp', 'winrarfallback.cpp');
       Libs = $logicLibs + @("$ArchiveDir\libs\archive.lib"); Args = @('--out', (Join-Path $runs 'scriptextendersetup_test.log')); Desk = $true },
    @{ Name = 'small_test'; Logic = $true; Src = @('apiuseraccount.cpp', 'modelutils.cpp', 'persistentcookiejar.cpp', 'categoriestable.cpp');
       Flags = $qtPrivate;
       Moc = @('persistentcookiejar.h', 'categoriestable.h'); Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'small_test.log')); Desk = $true },
    # moapplication.cpp is part of the test's own source (stand-ins in moapplication_fakes.h); the exe
    # has a folder of its own: it writes stylesheets beside itself
    @{ Name = 'moapplication_test'; Logic = $true; Folder = 'moapplication'; Res = 'nexus_test.rc';
       MocPrelude = @('moapplication.h', 'moapplication_fakes.h');
       Moc = @('moapplication.h', 'multiprocess.h', 'settings.h', 'usertheme.h', "$dir\moapplication_fakes.h");
       Flags = @('/DGITID=\"test\"', '/DMO2R_TEST_SUFFIX=unittestapp');
       Src = @('multiprocess.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'moshortcut.cpp', 'usertheme.cpp', 'testerevents.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
         'envmodule.cpp', 'envreport.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
         'shared/appconfig.cpp');
       # /MANIFEST:NO: moapplication.cpp asks for the program's "dlls" assembly (dlls/dlls.manifest)
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib', 'dwmapi.lib', '/MANIFEST:NO');
       Args = @('--out', (Join-Path $runs 'moapplication_test.log'), $source); Desk = $true },
    # main.cpp is part of the test's own source (stand-ins in main_fakes.h); its logs go beside the exe
    @{ Name = 'main_test'; Logic = $true; Folder = 'main'; Src = @(); Libs = $logicLibs + @('psapi.lib');
       Args = @('--out', (Join-Path $runs 'main_test.log')); Desk = $true },
    # commandline.cpp is part of the test's own source (the core is a stand-in); it starts itself and tool.exe
    @{ Name = 'commandline_test'; Logic = $true; Moc = @('messagedialog.h'); Src = @('moshortcut.cpp', 'executableslist.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'commandline_test.log'), $fixtures); Desk = $true },
    # lootrun.cpp is part of the test's own source (the core, LOOT and its window are stand-ins)
    @{ Name = 'lootrun_test'; Logic = $true; Moc = @('loot.h'); Src = @('testerevents.cpp'); Libs = $logicLibs;
       Args = @('--out', (Join-Path $runs 'lootrun_test.log')); Desk = $true },
    # the ModInfo classes: modinfo_fakes.h, force-included, stands in for the core, the plugins and Nexus
    # the mod list's proxies on a stand-in list (modlistproxies_fakes.h, force-included) and test mods
    @{ Name = 'modlistproxies_test'; Logic = $true; Flags = @("/FI$dir\modlistproxies_fakes.h");
       Moc = @('modlistsortproxy.h', 'qtgroupingproxy.h', 'modinfo.h', 'categories.h', 'usertheme.h', "$dir\modlistproxies_fakes.h");
       Src = @('modlistsortproxy.cpp', 'qtgroupingproxy.cpp', 'modlistdropinfo.cpp', 'categories.cpp', 'fluenticons.cpp', 'usertheme.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'modlistproxies_test.log')); Desk = $true },
    # the downloads' model with a stand-in download manager (downloadlist_fakes.h, force-included)
    @{ Name = 'downloadlist_test'; Logic = $true; Flags = @("/FI$dir\downloadlist_fakes.h");
       Moc = @('downloadlist.h', 'downloadgroups.h', 'settings.h', 'usertheme.h', "$dir\downloadlist_fakes.h");
       Src = @('downloadlist.cpp', 'downloadgroups.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'settings.cpp', 'settingsutilities.cpp',
         'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
         'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'downloadlist_test.log')); Desk = $true },
    # sanitychecks.cpp looks around its exe, so the test has a folder of its own
    @{ Name = 'sanitychecks_test'; Logic = $true; Folder = 'sanitychecks'; Moc = @('settings.h');
       Src = @('sanitychecks.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'sanitychecks_test.log')); Desk = $true },
    # the Data tab's model on a real directory structure (filetreemodel_fakes.h stands in for the core)
    @{ Name = 'filetreemodel_test'; Logic = $true; Flags = @("/FI$dir\filetreemodel_fakes.h");
       Moc = @('filetreemodel.h', 'usertheme.h');
       Src = @('filetreemodel.cpp', 'filetreeitem.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
         'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp',
         'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp', 'shared/originconnection.cpp',
         'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'filetreemodel_test.log')); Desk = $true },
    # the Data tab and its commands: filetree.cpp is part of the test's own source (Explorer, the
    # shell's menu and the save picker are stand-ins), with datatab.cpp, over the real model and
    # renamer on real files (filetree_fakes.h stands in for the core, fixtures\datatab for the window)
    @{ Name = 'filetree_test'; Logic = $true; MocPrelude = @('datatab.h', 'fixtures\datatab\moc_prelude.h');
       Flags = @("/FI$dir\filetree_fakes.h", "/I$dir\fixtures\datatab", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
       Moc = @('filetree.h', 'filetreemodel.h', 'datatab.h', 'usertheme.h');
       Src = @('datatab.cpp', 'filetreemodel.cpp', 'filetreeitem.cpp', 'filerenamer.cpp', 'envshell.cpp', 'fluenticons.cpp', 'usertheme.cpp',
         'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp',
         'shared/filesorigin.cpp', 'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib', 'shell32.lib', 'ole32.lib', 'user32.lib');
       Args = @('--out', (Join-Path $runs 'filetree_test.log')); Desk = $true },
    # directoryrefresher.cpp makes its structure from real ModInfo objects, with the same stand-ins
    @{ Name = 'directoryrefresher_test'; Logic = $true; Flags = @("/FI$dir\modinfo_fakes.h");
       Moc = @('settings.h', 'modinfo.h', 'modinforegular.h', 'modinfobackup.h', 'modinfooverwrite.h', 'modinfoseparator.h',
         'modinfoforeign.h', 'categories.h', 'directoryrefresher.h', "$dir\modinfo_fakes.h");
       Src = @('directoryrefresher.cpp', 'gamearchives.cpp', 'modinfo.cpp', 'modinforegular.cpp', 'modinfobackup.cpp', 'modinfooverwrite.cpp',
         'modinfoseparator.cpp', 'modinfoforeign.cpp', 'modinfowithconflictinfo.cpp', 'categories.cpp', 'modrules.cpp',
         'qdirfiletree.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp',
         'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp',
         'shared/filesorigin.cpp', 'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'directoryrefresher_test.log')); Desk = $true },
    @{ Name = 'modinfo_test'; Logic = $true; Flags = @("/FI$dir\modinfo_fakes.h");
       Moc = @('settings.h', 'modinfo.h', 'modinforegular.h', 'modinfobackup.h', 'modinfooverwrite.h', 'modinfoseparator.h',
         'modinfoforeign.h', 'categories.h', "$dir\modinfo_fakes.h");
       Src = @('modinfo.cpp', 'modinforegular.cpp', 'modinfobackup.cpp', 'modinfooverwrite.cpp', 'modinfoseparator.cpp',
         'modinfoforeign.cpp', 'modinfowithconflictinfo.cpp', 'categories.cpp', 'modrules.cpp', 'qdirfiletree.cpp', 'settings.cpp',
         'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp',
         'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
         'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp',
         'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'modinfo_test.log')); Desk = $true },
    # envshortcut.cpp with the Desktop and Start menu in the temp folder and the real instances
    @{ Name = 'envshortcut_test'; Logic = $true; Moc = @('settings.h');
       Src = @('envshortcut.cpp', 'instancemanager.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
         'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp',
         'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'envshortcut_test.log')); Desk = $true },
    # instancesetup.cpp with the real instances; the windows, the plugins, Nexus and the Nolvus
    # search are stand-ins (instancesetup_fakes.h, force-included)
    @{ Name = 'instancesetup_test'; Logic = $true; Flags = @("/FI$dir\instancesetup_fakes.h"); Moc = @('settings.h');
       Src = @('instancesetup.cpp', 'instancemanager.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp',
         'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'instancesetup_test.log')); Desk = $true },
    # organizercore.cpp with the real settings, profiles, mods, directory refresher and Root copies;
    # the managers, lists, plugins, Nexus, VFS and windows are stand-ins (organizercore_fakes.h,
    # force-included); the exe has a folder of its own: it copies itself beside itself
    @{ Name = 'organizercore_test'; Logic = $true; Folder = 'organizercore';
       Flags = @("/FI$dir\organizercore_fakes.h", '/DDLLEXPORT=', "/I$Deps\libbsarch-0.0.12-release-x64");
       Moc = @('organizercore.h', 'settings.h', 'profile.h', 'modinfo.h', 'modinforegular.h', 'modinfobackup.h', 'modinfooverwrite.h',
         'modinfoseparator.h', 'modinfoforeign.h', 'categories.h', 'directoryrefresher.h', "$dir\organizercore_fakes.h", "$dir\organizercore_games.h");
       Src = @('organizercore.cpp', 'deployengine.cpp', 'deploymentapi.cpp', 'profile.cpp', 'directoryrefresher.cpp', 'gamearchives.cpp', 'virtualfiletree.cpp', 'rootcopy.cpp', 'rootlaunch.cpp',
         'importpatch.cpp', 'testerevents.cpp', 'collectionmanifest.cpp', 'collectionfiles.cpp', 'modinfo.cpp', 'modinforegular.cpp',
         'modinfobackup.cpp', 'modinfooverwrite.cpp', 'modinfoseparator.cpp', 'modinfoforeign.cpp', 'modinfowithconflictinfo.cpp',
         'categories.cpp', 'modrules.cpp', 'qdirfiletree.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp',
         'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'executableslist_settings.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
         'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp',
         'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp', 'shared/originconnection.cpp',
         'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
       Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", "$Deps\libbsarch-0.0.12-release-x64\libbsarch_OOP.lib",
         "$Deps\libbsarch-0.0.12-release-x64\libbsarch.lib", 'psapi.lib',
         'wbemuuid.lib', 'uuid.lib', 'dbghelp.lib');
       Args = @('--out', (Join-Path $runs 'organizercore_test.log'), $fixtures); Desk = $true },
    # usvfsconnector.cpp is part of the test's own source: the usvfs API is faked there (nothing is
    # mapped or hooked), the settings and the core are stand-ins
    @{ Name = 'usvfsconnector_test'; Logic = $true; Moc = @('usvfsconnector.h'); Flags = @('/DDLLEXPORT=');
       Src = @('envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
         'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'usvfsconnector_test.log')); Desk = $true },
    # what a plugin gets of the organizer: organizerproxy.cpp and the child proxies over a stand-in core
    # (organizerproxy_fakes.h, force-included), with the real game features and preview generator
    @{ Name = 'organizerproxy_test'; Logic = $true; Flags = @("/FI$dir\organizerproxy_fakes.h");
       Moc = @('game_features.h', "$dir\organizerproxy_fakes.h");
       Src = @('organizerproxy.cpp', 'organizerpluginhost.cpp', 'downloadmanagerproxy.cpp', 'modlistproxy.cpp', 'pluginlistproxy.cpp',
         'gamefeaturesproxy.cpp', 'game_features.cpp','previewgenerator.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp',
         'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs 'organizerproxy_test.log')); Desk = $true },
    # the mod list's by-priority tree, the plugin list's sort proxy and the conflict lists, on stand-ins
    # (listmodels_fakes.h, force-included) and test mods
    @{ Name = 'listmodels_test'; Logic = $true; Flags = @("/FI$dir\listmodels_fakes.h");
       Moc = @('modlistbypriorityproxy.h', 'pluginlistsortproxy.h', 'modinfodialogconflictsmodels.h', 'modinfo.h',
         "$dir\listmodels_fakes.h");
       Src = @('modlistbypriorityproxy.cpp', 'pluginlistsortproxy.cpp', 'modinfodialogconflictsmodels.cpp', 'modlistdropinfo.cpp',
         'modrules.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'listmodels_test.log')); Desk = $true }
  )
  # the forwarders to the running program (organizer*host.cpp and profilehost.cpp), over stand-ins
  # (organizerhosts_fakes.h, force-included); it starts only tool.exe
  $org += @{ Name = 'organizerhosts_test'; Logic = $true; Flags = @("/FI$dir\organizerhosts_fakes.h", '/DDLLEXPORT=');
     Moc = @("$dir\organizerhosts_fakes.h");
     Src = @('organizercollectionhost.cpp', 'organizerdownloadhost.cpp', 'organizerinstallhost.cpp', 'organizerloothost.cpp',
       'organizermodlisthost.cpp', 'organizerpluginlisthost.cpp', 'organizerprocesshost.cpp', 'organizerwabbajackdownloadhost.cpp',
       'organizerwabbajackinstancehost.cpp', 'profilehost.cpp', 'installationdecisions.cpp', 'modlistdropinfo.cpp',
       'apiuseraccount.cpp', 'serverinfo.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp',
       'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'organizerhosts_test.log'), $fixtures); Desk = $true }
  # gamestub.cpp, with the fixtures' game plugin DLL
  $org += @{ Name = 'gamestub_test'; Logic = $true; Moc = @('gamestub.h', "$dir\plugincontainer_plugins.h"); Src = @('gamestub.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'gamestub_test.log'), $fixtures); Desk = $true }
  # the update check, built as this version, as a development one, as the published beta 18 and
  # as the release 2.0.0; GitHub is defined by the test, nothing goes on the network
  foreach ($su in @(@('selfupdater_test', @()), @('selfupdaterdev_test', @("/FI$dir\selfupdater_dev.h")),
      @('selfupdaterbeta18_test', @("/FI$dir\selfupdater_beta18.h")), @('selfupdaterstable_test', @("/FI$dir\selfupdater_stable.h")))) {
    $org += @{ Name = $su[0]; Logic = $true; Flags = @("/FI$dir\selfupdater_fakes.h") + $su[1]; Res = 'nexus_test.rc';
       Moc = @('selfupdater.h', "$source\upstream\modorganizer_super\githubpp\src\github.h");
       Src = @('selfupdater.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
         'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
       Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
       Args = @('--out', (Join-Path $runs "$($su[0]).log")); Desk = $true }
  }
  # the Windows context menu, on temp files and a fake IContextMenu (envshell.cpp is part of the
  # test's own source)
  $org += @{ Name = 'envshell_test'; Logic = $true; Src = @(); Libs = $logicLibs + @('uuid.lib');
     Args = @('--out', (Join-Path $runs 'envshell_test.log')); Desk = $true }
  # the Qt Quick pieces: quickui.cpp is part of the test's own source, the views are stand-ins
  # (fixtures\quickui, compiled in with rcc), the Instances window comes from quickui_fakes.h
  $org += @{ Name = 'quickui_test'; Logic = $true; Qrc = 'fixtures\quickui\quickui_test.qrc';
     Flags = @("/FI$dir\quickui_fakes.h", "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Moc = @('quickui.h', 'instancesquickbridge.h', 'summaryquickbridge.h', 'themechoicequick.h', 'usertheme.h', "$dir\quickui_fakes.h");
     Src = @('instancesquickbridge.cpp', 'summaryquickbridge.cpp', 'themechoicequick.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", "$Qt\lib\Qt6Qml.lib", "$Qt\lib\Qt6Quick.lib", "$Qt\lib\Qt6QuickWidgets.lib");
     Args = @('--out', (Join-Path $runs 'quickui_test.log')); Desk = $true }
  # Ctrl+C, the file pickers' folders, the exit handshake and Tester mode's window trace, over a
  # stand-in settings and main window (smallui_fakes.h) on Qt's offscreen platform
  $org += @{ Name = 'smallui_test'; Logic = $true; Flags = @("/FI$dir\smallui_fakes.h", '/DDLLEXPORT=', '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Moc = @('copyeventfilter.h', 'fluentswitch.h', 'usertheme.h');
     Src = @('copyeventfilter.cpp', 'filedialogmemory.cpp', 'shared/utilapp.cpp', 'testeruitrace.cpp', 'testerevents.cpp',
       'fluentsettings.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'smallui_test.log')); Desk = $true }
  # where dialogs and large windows open, on Qt's offscreen platform with two screens
  $org += @{ Name = 'windowfit_test'; Logic = $true; Flags = @("/FI$dir\windowfit_fakes.h", '/DQT_GUI_LIB'); Moc = @('screenfitter.h');
     Src = @('dialogplacement.cpp', 'screenfitter.cpp'); Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'windowfit_test.log')); Desk = $true }
  # your own themes: reading, recoloring and writing them
  $org += @{ Name = 'usertheme_test'; Logic = $true; Moc = @('usertheme.h'); Src = @('usertheme.cpp'); Libs = $logicLibs;
     Args = @('--out', (Join-Path $runs 'usertheme_test.log')); Desk = $true }
  # the window that moves Overwrite's files back into the mods: syncoverwritedialog.cpp is part of
  # the test's own source (the Recycle Bin is a stand-in), on a real directory structure
  $org += @{ Name = 'syncoverwrite_test'; Logic = $true; Moc = @('syncoverwritedialog.h'); Uic = @('syncoverwritedialog');
     Flags = @("/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration",
       "/I$Qt\include\QtOpenGL");
     Src = @('envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
       'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp',
       'shared/filesorigin.cpp', 'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
     Libs = $logicLibs + $bsatkLibs + @('psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'syncoverwrite_test.log')); Desk = $true }
  # the window that copies and moves saves between the game and a profile: transfersavesdialog.cpp
  # is part of the test's own source (the shell is a stand-in), the profile is transfersaves_fakes.h
  $org += @{ Name = 'transfersaves_test'; Logic = $true; Moc = @('transfersavesdialog.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('transfersavesdialog');
     Flags = @("/FI$dir\transfersaves_fakes.h", "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'transfersaves_test.log')); Desk = $true }
  # what the mod list's menus do: modlistviewactions.cpp is part of the test's own source (the
  # shell is a stand-in), over stand-ins for the core and the windows (modlistactions_fakes.h)
  $org += @{ Name = 'modlistactions_test'; Logic = $true; Flags = @("/FI$dir\modlistactions_fakes.h");
     Moc = @('modlistviewactions.h', "$dir\modlistactions_fakes.h");
     Src = @('csvbuilder.cpp', 'modelutils.cpp', 'filerenamer.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'modlistactions_test.log')); Desk = $true }
  # the plugin list's menu: pluginlistcontextmenu.cpp is part of the test's own source (nothing is
  # opened in Explorer), over a stand-in list, view and mods (pluginmenu_fakes.h)
  $org += @{ Name = 'pluginmenu_test'; Logic = $true; Flags = @("/FI$dir\pluginmenu_fakes.h");
     Moc = @('pluginlistcontextmenu.h', 'usertheme.h'); Src = @('fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'pluginmenu_test.log')); Desk = $true }
  # the Profiles window: profilesdialog.cpp is part of the test's own source (the Recycle Bin, the
  # running programs, the shortcuts and the saves window are stand-ins), over real profiles
  $org += @{ Name = 'profilesdialog_test'; Logic = $true;
     Moc = @('settings.h', 'profile.h', 'modinfo.h', 'game_features.h', 'profilesdialog.h', 'profileinputdialog.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('profileinputdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('profile.cpp', 'modrules.cpp', 'testerevents.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
       'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp',
       'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'profileinputdialog.cpp', 'fluentpanels.cpp',
       'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'profilesdialog_test.log')); Desk = $true }
  # the Saves tab: savestab.cpp is part of the test's own source (the Recycle Bin and Explorer are
  # stand-ins), over a fake game, profile and core and real save files
  $org += @{ Name = 'savestab_test'; Logic = $true;
     Moc = @('savestab.h', 'activatemodsdialog.h', 'fluentswitch.h', 'usertheme.h'); Uic = @('activatemodsdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick",
       "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL", "/I$dir\fixtures\savestab");
     Src = @('activatemodsdialog.cpp', 'testerevents.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp',
       'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'savestab_test.log')); Desk = $true }
  # the Overwrite window: overwriteinfodialog.cpp is part of the test's own source (the Recycle Bin
  # and Explorer are stand-ins), over real files and the real file system model
  $org += @{ Name = 'overwriteinfo_test'; Logic = $true; Moc = @('overwriteinfodialog.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('overwriteinfodialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/FI$dir\overwrite_fakes.h", "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'overwriteinfo_test.log')); Desk = $true }
  # the downloads panel: downloadlistview.cpp is part of the test's own source (nothing is opened
  # in Explorer), over the real model and groups and a stand-in download manager
  $org += @{ Name = 'downloadlistview_test'; Logic = $true;
     Flags = @("/FI$dir\downloadlist_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Moc = @('downloadlistview.h', 'downloadlist.h', 'downloadgroups.h', 'settings.h', 'usertheme.h', "$dir\downloadlist_fakes.h");
     Src = @('downloaddrop.cpp', 'downloadlist.cpp', 'downloadgroups.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'settings.cpp',
       'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp',
       'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
       'shared/appconfig.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'downloadlistview_test.log')); Desk = $true }
  # the mod list's right-click menu: modlistcontextmenu.cpp is part of the test's own source, over
  # stand-ins for the mods, the list, the view and its commands (modmenu_fakes.h), offscreen (its
  # own clipboard)
  $org += @{ Name = 'modmenu_test'; Logic = $true; Flags = @("/FI$dir\modmenu_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Moc = @('modlistcontextmenu.h', "$dir\modmenu_fakes.h", 'usertheme.h'); Src = @('fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'modmenu_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Programs window: editexecutablesdialog.cpp is part of the test's own source (Explorer, the
  # file pickers, the forced libraries window and the desktop shortcut are stand-ins), over the real
  # programs list, profiles and settings
  $org += @{ Name = 'editexecutables_test'; Logic = $true;
     Moc = @('settings.h', 'profile.h', 'modinfo.h', 'game_features.h', 'editexecutablesdialog.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('editexecutablesdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('profile.cpp', 'modrules.cpp', 'testerevents.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
       'modelutils.cpp', 'executableslist.cpp', 'executableslist_settings.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
       'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'fluentpanels.cpp',
       'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'editexecutables_test.log')); Desk = $true }
  # the categories window: categoriesdialog.cpp is part of the test's own source, over the real
  # categories and settings on files in the temp folder, offscreen (its own clipboard)
  $org += @{ Name = 'categoriesdialog_test'; Logic = $true;
     Moc = @('settings.h', 'categories.h', 'modinfo.h', 'categoriesdialog.h', 'categoryimportdialog.h', 'categoriestable.h', 'messagedialog.h',
       'fluentswitch.h', 'usertheme.h');
     Uic = @('categoriesdialog', 'categoryimportdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('categories.cpp', 'categoriestable.cpp', 'categoryimportdialog.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
       'modelutils.cpp', 'executableslist.cpp', 'executableslist_settings.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
       'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'fluentpanels.cpp',
       'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'categoriesdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Instances window: instancemanagerdialog.cpp is part of the test's own source (the Recycle
  # Bin, Explorer and the folder picker are stand-ins), over real instances, settings, shortcuts and
  # Nolvus detection on folders in the temp folder (instancedialog_fakes.h stands in for the plugins)
  $org += @{ Name = 'instancedialog_test'; Logic = $true;
     Moc = @('settings.h', 'instancemanagerdialog.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @("/FI$dir\instancedialog_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('instancemanager.cpp', 'nolvus.cpp', 'nolvustransfer.cpp', 'envshortcut.cpp', 'settings.cpp', 'settingsutilities.cpp',
       'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
       'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp',
       'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'instancedialog_test.log')); Desk = $true }
  # the Filetree tab of the mod information window: modinfodialogfiletree.cpp is part of the test's
  # own source (the Recycle Bin is a folder the files are moved into, Explorer a stand-in), over real
  # files, the real file system model and renamer (modfiletree_fakes.h; fixtures\filetreetab)
  $org += @{ Name = 'modfiletree_test'; Logic = $true;
     Flags = @("/FI$dir\modfiletree_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\filetreetab");
     Moc = @('modinfodialogfiletree.h', 'modinfodialogtab.h', 'usertheme.h'); Src = @('filerenamer.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'modfiletree_test.log')); Desk = $true }
  # the Text Files and INI Files tabs of the mod information window over real files and the real
  # text editor (textfilestab_fakes.h; fixtures\textfilestab)
  $org += @{ Name = 'textfilestab_test'; Logic = $true;
     Flags = @("/FI$dir\textfilestab_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\textfilestab");
     Moc = @('modinfodialogtextfiles.h', 'modinfodialogtab.h', 'texteditor.h', 'usertheme.h');
     Src = @('texteditor.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'textfilestab_test.log')); Desk = $true }
  # the Conflicts tab of the mod information window: modinfodialogconflicts.cpp is part of the test's
  # own source (Explorer a stand-in), over real files in a real directory structure, the real lists
  # and renamer (conflictstab_fakes.h; fixtures\conflictstab)
  $org += @{ Name = 'conflictstab_test'; Logic = $true;
     Flags = @("/FI$dir\conflictstab_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\conflictstab");
     Moc = @('modinfodialogconflicts.h', 'modinfodialogconflictsmodels.h', 'modinfodialogtab.h', 'usertheme.h');
     Src = @('modinfodialogconflictsmodels.cpp', 'filerenamer.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'envfs.cpp', 'env.cpp',
       'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp',
       'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp',
       'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
     Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib', 'shell32.lib', 'ole32.lib', 'user32.lib');
     Args = @('--out', (Join-Path $runs 'conflictstab_test.log')); Desk = $true }
  # the mod list view: modlistview.cpp is part of the test's own source (Explorer is a stand-in),
  # over the real mod list, its proxies, delegates and settings, with stand-ins for the core, the
  # profile and the list's commands and menus (modlistview_fakes.h; fixtures\modlistview),
  # offscreen (its own cursor and clipboard)
  $org += @{ Name = 'modlistview_test'; Logic = $true;
     Flags = @("/FI$dir\modlistview_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\modlistview");
     Moc = @("$dir\modlistview_fakes.h", 'modlistview.h', 'modlist.h', 'modlistsortproxy.h', 'qtgroupingproxy.h', 'modlistbypriorityproxy.h',
       'modinfo.h', 'categories.h', 'settings.h', 'usertheme.h', 'icondelegate.h', 'modflagicondelegate.h', 'modconflicticondelegate.h',
       'modcontenticondelegate.h', 'copyeventfilter.h', 'drophint.h', 'lcdnumber.h', 'fluentswitch.h');
     Src = @('modlist.cpp', 'modrules.cpp', 'modlistsortproxy.cpp', 'qtgroupingproxy.cpp', 'modlistbypriorityproxy.cpp', 'modlistdropinfo.cpp',
       'categories.cpp', 'modelutils.cpp', 'viewmarkingscrollbar.cpp', 'copyeventfilter.cpp', 'icondelegate.cpp', 'modflagicondelegate.cpp',
       'modconflicticondelegate.cpp', 'modcontenticondelegate.cpp', 'modlistversiondelegate.cpp', 'fluentstatusdelegate.cpp',
       'lcdnumber.cpp', 'drophint.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'settings.cpp',
       'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'executableslist.cpp', 'executableslist_settings.cpp',
       'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
       'shared/windows_error.cpp', 'shared/appconfig.cpp', 'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp',
       'shared/originconnection.cpp', 'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
     Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'modlistview_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Optional Plugins, Categories and Notes tabs of the mod information window over real files,
  # categories and the real text editor (modinfotabs_fakes.h; fixtures\modinfotabs)
  $org += @{ Name = 'modinfotabs_test'; Logic = $true;
     Flags = @("/FI$dir\modinfotabs_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\modinfotabs");
     Moc = @('modinfodialogesps.h', 'modinfodialogtab.h', 'texteditor.h', 'modinfo.h', 'categories.h', 'usertheme.h');
     Src = @('modinfodialogesps.cpp', 'modinfodialogcategories.cpp', 'modinfodialogtab.cpp', 'texteditor.cpp', 'categories.cpp',
       'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'modinfotabs_test.log')); Desk = $true }
  # the instance creation wizard: its three sources over real instances, settings and shortcuts in
  # the temp folder, with stand-ins for the plugins and the Nexus sign-in (createinstance_fakes.h);
  # the exe has a folder of its own: an isolated copy is a copy of it
  $org += @{ Name = 'createinstance_test'; Logic = $true; Folder = 'createinstance';
     Flags = @("/FI$dir\createinstance_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Moc = @('settings.h', 'createinstancedialog.h', 'createinstancedialogui.h', 'fluentswitch.h', 'usertheme.h');
     Src = @('createinstancedialog.cpp', 'createinstancedialogpages.cpp', 'createinstancedialogui.cpp', 'instancemanager.cpp',
       'testerevents.cpp', 'envshortcut.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp',
       'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
       'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp', 'fluentpanels.cpp',
       'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'createinstance_test.log')); Desk = $true }
  # the text editor, the "Save text" window and the "already installed" question: texteditor.cpp and
  # savetextasdialog.cpp are part of the test's own source (Explorer and the file picker are
  # stand-ins), offscreen (its own clipboard)
  $org += @{ Name = 'textdialogs_test'; Logic = $true;
     Moc = @('texteditor.h', 'savetextasdialog.h', 'queryoverwritedialog.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('savetextasdialog', 'queryoverwritedialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('queryoverwritedialog.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib"); Args = @('--out', (Join-Path $runs 'textdialogs_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Paths and Workarounds pages of Settings: both sources are part of the test's own source (the
  # file pickers are stand-ins), over the real Settings and settingsutilities.cpp with the Windows
  # credentials kept in memory (settingstabs_fakes.h stands in for the Theme page's color table)
  $org += @{ Name = 'settingstabs_test'; Logic = $true; Moc = @('settings.h', 'settingsdialog.h', 'usertheme.h', "$dir\settingstabs_game.h");
     Uic = @('settingsdialog');
     Flags = @("/FI$dir\settingstabs_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('instancemanager.cpp', 'settings.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp',
       'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp',
       'shared/windows_error.cpp', 'shared/appconfig.cpp', 'fluenticons.cpp', 'usertheme.cpp',
       'deploymentapi.cpp', 'deployengine.cpp', 'rootcopy.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'settingstabs_test.log')); Desk = $true }
  # the Settings window and all its pages: settingsdialognexus.cpp, settingsdialogtheme.cpp and
  # settingsutilities.cpp are part of the test's own source (the browser, Explorer, the Recycle Bin,
  # the theme editor and the Windows credentials are stand-ins), over the real Settings and window
  # layout, with stand-ins for the plugins and Nexus (settingsdialog_fakes.h); the exe has a folder of
  # its own for the translations and themes it lists; offscreen (its own clipboard)
  $org += @{ Name = 'settingsdialog_test'; Logic = $true; Folder = 'settingsdialog';
     Moc = @('settings.h', 'settingsdialog.h', 'settingsdialognexus.h', 'usertheme.h', 'fluentswitch.h', "$dir\settingsdialog_fakes.h");
     Uic = @('settingsdialog', 'nexusmanualkey', 'disableproxyplugindialog');
     Flags = @("/FI$dir\settingsdialog_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('settingsdialog.cpp', 'settingsdialoggeneral.cpp', 'settingsdialogmodlist.cpp', 'settingsdialogpaths.cpp',
       'settingsdialogworkarounds.cpp', 'settingsdialogdiagnostics.cpp', 'settingsdialogdeveloper.cpp', 'settingsdialogplugins.cpp',
       'disableproxyplugindialog.cpp', 'noeditdelegate.cpp', 'apiuseraccount.cpp', 'instancemanager.cpp', 'settings.cpp',
       'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
       'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp',
       'fluentnavigation.cpp', 'fluentsettings.cpp', 'fluentmotion.cpp', 'fluentswitch.cpp', 'fluenticons.cpp', 'usertheme.cpp',
       'deploymentapi.cpp', 'deployengine.cpp', 'rootcopy.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib', 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'settingsdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the guide: revampedguide.cpp is part of the test's own source (the browser is a stand-in;
  # fixtures\guide stands in for the main window's header); offscreen
  $org += @{ Name = 'revampedguide_test'; Logic = $true; Moc = @('fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$dir\fixtures\guide");
     Src = @('fluentnavigation.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'revampedguide_test.log'), '--source', $source, '-platform', 'offscreen'); Desk = $true }
  # the Fluent dialogs, the choice cards and the theme editor, on themes in the temp folder, with
  # the global settings in memory (fluentdialogs_fakes.h) and a stand-in Qt Quick theme question
  # (private desktop, Windows' own platform: which button has the focus depends on it)
  $org += @{ Name = 'fluentdialogs_test'; Logic = $true; Moc = @('themeeditordialog.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @("/FI$dir\fluentdialogs_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('fluentdialogs.cpp', 'fluentchoices.cpp', 'themeeditordialog.cpp', 'fluentsettings.cpp', 'fluentswitch.cpp',
       'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentdialogs_test.log')); Desk = $true }
  # the main window's game bar and summary row, with stand-ins for the mods, the profile, the mod
  # list, the core (dashboard_fakes.h), the window's controls (fixtures\dashboard) and the Qt Quick
  # bridge; offscreen
  $org += @{ Name = 'fluentdashboard_test'; Logic = $true;
     Moc = @('fluentdashboard.h', 'summaryquickbridge.h', 'fluentswitch.h', 'usertheme.h', "$dir\dashboard_fakes.h");
     Flags = @("/FI$dir\dashboard_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$dir\fixtures\dashboard",
       "/I$Qt\include\QtConcurrent", "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml",
       "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('fluentdashboard.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentdashboard_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the mod information window and its Images page: modinfodialog.cpp and modinfodialogimages.cpp are
  # part of the test's own source (Explorer and the browser are stand-ins), with the real Notes page;
  # modinfodialog_fakes.h stands in for the core, the mods and the other pages; offscreen (its own
  # clipboard)
  $org += @{ Name = 'modinfodialog_test'; Logic = $true;
     Moc = @('modinfodialog.h', 'modinfodialogtab.h', 'modinfodialogimages.h', 'modidlineedit.h', 'texteditor.h', 'lcdnumber.h',
       'fluentswitch.h', 'usertheme.h', "$dir\fixtures\modinfodialog\ddsstandin.h");
     Uic = @('modinfodialog');
     Flags = @("/FI$dir\modinfodialog_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL",
       '/DQT_STATICPLUGIN', "/I$dir\fixtures\modinfodialog");
     Src = @('modinfodialogtab.cpp', 'texteditor.cpp', 'filerenamer.cpp', 'lcdnumber.cpp', 'modidlineedit.cpp',
       'fluentnavigation.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'modinfodialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the libraries forced into a program: forcedloaddialog.cpp and forcedloaddialogwidget.cpp are part
  # of the test's own source (the file pickers, Explorer and the dialogs' frame are stand-ins);
  # offscreen (its own clipboard)
  $org += @{ Name = 'forcedload_test'; Logic = $true;
     Moc = @('forcedloaddialog.h', 'forcedloaddialogwidget.h', 'fluentswitch.h', 'usertheme.h');
     Uic = @('forcedloaddialog', 'forcedloaddialogwidget');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$here\uibase", "/I$Qt\include\QtQuickWidgets", "/I$Qt\include\QtQuick",
       "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'forcedload_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the plugin list view: pluginlistview.cpp is part of the test's own source, with the real scroll
  # bar and Ctrl+C filter over stand-ins for the lists, the core, the menu and LOOT
  # (pluginlistview_fakes.h; fixtures\pluginlistview); offscreen (its own clipboard)
  $org += @{ Name = 'pluginlistview_test'; Logic = $true;
     Flags = @("/FI$dir\pluginlistview_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\pluginlistview");
     Moc = @("$dir\pluginlistview_fakes.h", 'pluginlistview.h', 'copyeventfilter.h', 'usertheme.h');
     Src = @('copyeventfilter.cpp', 'viewmarkingscrollbar.cpp', 'modelutils.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'pluginlistview_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Notifications window: problemsdialog.cpp is part of the test's own source (the browser is a
  # stand-in), with stand-ins for the plugin container, the settings and the game; offscreen (its
  # own clipboard)
  $org += @{ Name = 'problemsdialog_test'; Logic = $true; Moc = @('problemsdialog.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'problemsdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the log panel: loglist.cpp is part of the test's own source (Explorer, the console and the core
  # are stand-ins); offscreen (its own clipboard)
  $org += @{ Name = 'loglist_test'; Logic = $true; Moc = @('loglist.h', 'copyeventfilter.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('copyeventfilter.cpp', 'testerevents.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'shared/appconfig.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'loglist_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the LOOT window: lootdialog.cpp is part of the test's own source (the browser is a stand-in), with
  # stand-ins for Qt WebEngine, the LOOT run and the core (lootdialog_fakes.h; fixtures\lootdialog);
  # the exe has a folder of its own for the report page it reads; offscreen
  $org += @{ Name = 'lootdialog_test'; Logic = $true; Folder = 'lootdialog';
     Moc = @('lootdialog.h', "$dir\lootdialog_fakes.h"); Uic = @('lootdialog');
     Qrc = 'fixtures\lootdialog\lootdialog_test.qrc';
     Flags = @("/FI$dir\lootdialog_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\lootdialog");
     Src = @(); Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'lootdialog_test.log'), '--source', $source, '-platform', 'offscreen'); Desk = $true }
  # the About window: aboutdialog.cpp is part of the test's own source (the browser is a stand-in),
  # with a stand-in Fluent content dialog; the exe has a folder of its own for the license files;
  # offscreen (its own clipboard)
  $org += @{ Name = 'aboutdialog_test'; Logic = $true; Folder = 'aboutdialog';
     Moc = @('aboutdialog.h', 'fluentswitch.h', 'usertheme.h'); Uic = @('aboutdialog');
     Qrc = 'fixtures\aboutdialog\aboutdialog_test.qrc';
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentnavigation.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'aboutdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the status bar: statusbar.cpp is part of the test's own source, with stand-ins for the core, the
  # instances, the settings and the main window (fixtures\statusbar); offscreen
  $org += @{ Name = 'statusbar_test'; Logic = $true; Moc = @('statusbar.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\statusbar");
     Src = @('apiuseraccount.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'statusbar_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the filter pane: filterlist.cpp over the real categories and settings, with stand-ins for the
  # mods, the core, the categories window and the main window (filterlist_fakes.h;
  # fixtures\filterlist); offscreen
  $org += @{ Name = 'filterlist_test'; Logic = $true;
     Flags = @("/FI$dir\filterlist_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\filterlist");
     Moc = @('filterlist.h', 'categories.h', 'settings.h', 'usertheme.h', "$dir\filterlist_fakes.h");
     Src = @('filterlist.cpp', 'categories.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
       'modelutils.cpp', 'executableslist.cpp', 'fluenticons.cpp', 'usertheme.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp',
       'envmodule.cpp', 'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'filterlist_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Nexus tab of the mod information window: modinfodialognexus.cpp is part of the test's own
  # source (the browser is a stand-in), over the real form, tab base and BBCode, with stand-ins for
  # Qt WebEngine, the mod, the core and the games (nexustab_fakes.h); offscreen
  $org += @{ Name = 'nexustab_test'; Logic = $true;
     Moc = @('modinfodialognexus.h', 'modinfodialogtab.h', 'modidlineedit.h', 'texteditor.h', 'lcdnumber.h', 'usertheme.h',
       "$dir\nexustab_fakes.h");
     Uic = @('modinfodialog');
     Flags = @("/FI$dir\nexustab_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtQuickWidgets",
       "/I$Qt\include\QtQuick", "/I$Qt\include\QtQml", "/I$Qt\include\QtQmlIntegration", "/I$Qt\include\QtOpenGL");
     Src = @('modinfodialogtab.cpp', 'texteditor.cpp', 'filerenamer.cpp', 'lcdnumber.cpp', 'modidlineedit.cpp', 'bbcode.cpp',
       'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'nexustab_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the notices: messagedialog.cpp is part of the test's own source (the sound is a stand-in), with
  # a stand-in setting and the collection window's class name (messagedialog_fakes.h); offscreen
  $org += @{ Name = 'messagedialog_test'; Logic = $true; Moc = @('messagedialog.h', 'usertheme.h', "$dir\messagedialog_fakes.h");
     Flags = @("/FI$dir\messagedialog_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'messagedialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the update notice: updatenoticedialog.cpp is part of the test's own source (the browser is a
  # stand-in), with a stand-in for the settings; offscreen
  $org += @{ Name = 'updatenotice_test'; Logic = $true; Moc = @('updatenoticedialog.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'updatenotice_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the game's files against Steam's lists, over a made-up Steam library; offscreen
  $org += @{ Name = 'gamefilecheck_test'; Logic = $true; Moc = @("$dir\gamefilecheck_links.h", 'gamefilesdialog.h', 'fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('gamefilecheck.cpp', 'gamefilesdialog.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'gamefilecheck_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the list a thing is chosen from: listdialog.cpp is part of the test's own source, with a
  # stand-in for the settings; offscreen
  $org += @{ Name = 'listdialog_test'; Logic = $true; Moc = @('listdialog.h', 'fluentswitch.h', 'usertheme.h'); Uic = @('listdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'listdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the file preview window: previewdialog.cpp is part of the test's own source, with stand-ins for
  # the settings and the dialogs' frame; offscreen
  $org += @{ Name = 'previewdialog_test'; Logic = $true; Moc = @('previewdialog.h', 'usertheme.h'); Uic = @('previewdialog');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB'); Src = @('fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'previewdialog_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the color table of Settings over the real icon delegates, with stand-ins for the settings and
  # the mod list (colortable_fakes.h); offscreen
  $org += @{ Name = 'colortable_test'; Logic = $true;
     Moc = @('icondelegate.h', 'modflagicondelegate.h', 'modconflicticondelegate.h', 'usertheme.h');
     Flags = @("/FI$dir\colortable_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('colortable.cpp', 'icondelegate.cpp', 'modflagicondelegate.cpp', 'modconflicticondelegate.cpp', 'fluenticons.cpp',
       'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'colortable_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the delegate of the icons a model gives for a cell: genericicondelegate.cpp is part of the
  # test's own source; offscreen
  $org += @{ Name = 'genericicondelegate_test'; Logic = $true; Moc = @('icondelegate.h', 'genericicondelegate.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB'); Src = @('icondelegate.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'genericicondelegate_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the downloads panel's wiring: downloadstab.cpp over the real list view, model and groups, with
  # stand-ins for the download manager and the core (downloadlist_fakes.h) and the main window's
  # controls (fixtures\downloadstab); offscreen
  $org += @{ Name = 'downloadstab_test'; Logic = $true;
     Flags = @("/FI$dir\downloadlist_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\downloadstab");
     Moc = @('downloadstab.h', 'downloadlistview.h', 'downloadlist.h', 'downloadgroups.h', 'settings.h', 'usertheme.h',
       "$dir\downloadlist_fakes.h");
     Src = @('downloadstab.cpp', 'downloadlistview.cpp', 'downloaddrop.cpp', 'downloadlist.cpp', 'downloadgroups.cpp',
       'fluenticons.cpp', 'usertheme.cpp', 'settings.cpp', 'settingsutilities.cpp', 'serverinfo.cpp', 'nexusoauthcore.cpp',
       'modelutils.cpp', 'executableslist.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp', 'envsecurity.cpp',
       'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'psapi.lib', 'wbemuuid.lib', 'uuid.lib');
     Args = @('--out', (Join-Path $runs 'downloadstab_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the lock while a program runs: uilocker.cpp is part of the test's own source, without the main
  # window's header; offscreen
  $org += @{ Name = 'uilocker_test'; Logic = $true; Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB'); Src = @();
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'uilocker_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the borderless window of the Run menu: borderlesswindow.cpp is part of the test's own source,
  # with stand-ins for the core, the profile, the settings and the game; its watcher takes the frame
  # off windows of copies of the exe, on the private desktop only; the exe has a folder of its own
  # (it puts the stand-in DLL beside itself)
  $org += @{ Name = 'borderlesswindow_test'; Logic = $true; Folder = 'borderlesswindow';
     Flags = @(); Src = @(); Libs = $logicLibs;
     Args = @('--out', (Join-Path $runs 'borderlesswindow_test.log')); Desk = $true }
  # the DLL a game loads to lose its frame: mo2r_borderless.cpp is part of the test's own source (the clock,
  # the monitor, the screen's pixels and DWM's cloaking are stand-ins), over windows of its own and of a copy
  # of the exe; private desktop, TMP is the test's own folder
  $org += @{ Name = 'borderlessdll_test'; Logic = $true; Folder = 'borderlessdll';
     Flags = @("/I$source\revamped\borderless"); Src = @(); Libs = $logicLibs + @('dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'borderlessdll_test.log')); Desk = $true }
  # the main window's Fluent layer: fluentmainwindow.cpp is part of the test's own source, with
  # stand-ins for the window, the core, the instances and the header (fixtures\fluentmainwindow:
  # the form's controls); on the private desktop, with Windows' icon fonts
  $org += @{ Name = 'fluentmainwindow_test'; Logic = $true; Moc = @('usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$dir\fixtures\fluentmainwindow");
     Src = @('fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentmainwindow_test.log')); Desk = $true }
  # the Windows 11 scroll bars, painted over bars of the test's own; on the private desktop, with
  # Windows' icon fonts
  $org += @{ Name = 'fluentscrollbar_test'; Logic = $true; Moc = @('fluentscrollbar.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentscrollbar.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentscrollbar_test.log')); Desk = $true }
  # the tabs with the Windows 11 selection pill and the fade between pages; offscreen
  $org += @{ Name = 'fluenttabwidget_test'; Logic = $true; Moc = @('fluenttabwidget.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluenttabwidget.cpp', 'fluentmotion.cpp', 'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluenttabwidget_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the animations: fluentmotion.cpp is part of the test's own source (Windows' "Animation effects"
  # is a stand-in); the screen's rate is changed through Qt's own events; offscreen
  $org += @{ Name = 'fluentmotion_test'; Logic = $true; Moc = @('usertheme.h', "$dir\fluentmotion_fakes.h");
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtGui\6.12.0\QtGui");
     Src = @('fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentmotion_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the Run button (runmenutoolbutton.h) with synthetic mouse events; offscreen
  $org += @{ Name = 'runmenubutton_test'; Logic = $true; Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB'); Src = @();
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib");
     Args = @('--out', (Join-Path $runs 'runmenubutton_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the main window: mainwindow.cpp is part of the test's own source (the helpers of its
  # unnamed namespace are reached so), with fluentmainwindow.cpp, the real form (uic of
  # mainwindow.ui), settings, profile, mods, categories, executables, log list and Fluent
  # pieces; the core, the plugins, the lists, the managers, Nexus, the form's own widgets, the
  # tabs, the windows it opens and Qt WebEngine are stand-ins (mainwindow_fakes.h, force-
  # included; fixtures\mainwindow). Offscreen on the private desktop; a folder of its own (it
  # puts a stand-in web engine helper beside itself)
  $org += @{ Name = 'mainwindow_test'; Logic = $true; Folder = 'mainwindow'; Uic = @('mainwindow', 'selectiondialog');
     Flags = @("/FI$dir\mainwindow_fakes.h", '/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', '/DDLLEXPORT=', "/I$dir\fixtures\mainwindow",
       "/I$Qt\include\QtConcurrent", "/I$Deps\libbsarch-0.0.12-release-x64");
     Moc = @('mainwindow.h', 'gamefilesdialog.h', 'settings.h', 'profile.h', 'modinfo.h', 'modinforegular.h', 'modinfobackup.h', 'modinfooverwrite.h',
       'modinfoseparator.h', 'modinfoforeign.h', 'categories.h', 'usertheme.h', 'fluentswitch.h', 'themeeditordialog.h',
       'lcdnumber.h', 'drophint.h', 'fluenttabwidget.h', 'loglist.h', 'copyeventfilter.h', 'selectiondialog.h',
       "$dir\mainwindow_fakes.h");
     Src = @('fluentmainwindow.cpp', 'gamefilecheck.cpp', 'gamefilesdialog.cpp', 'fluentpanels.cpp', 'modinfo.cpp', 'modinforegular.cpp', 'modinfobackup.cpp', 'modinfooverwrite.cpp',
       'modinfoseparator.cpp', 'modinfoforeign.cpp', 'modinfowithconflictinfo.cpp', 'profile.cpp', 'categories.cpp', 'modrules.cpp',
       'qdirfiletree.cpp', 'testerevents.cpp', 'collectionmanifest.cpp', 'collectionfiles.cpp', 'settings.cpp', 'settingsutilities.cpp',
       'serverinfo.cpp', 'nexusoauthcore.cpp', 'modelutils.cpp', 'executableslist.cpp', 'executableslist_settings.cpp',
       'apiuseraccount.cpp', 'selectiondialog.cpp', 'fluenticons.cpp', 'fluentmotion.cpp', 'fluentdialogs.cpp', 'fluentchoices.cpp',
       'fluentsettings.cpp', 'fluentswitch.cpp', 'themeeditordialog.cpp', 'usertheme.cpp', 'lcdnumber.cpp', 'drophint.cpp',
       'fluenttabwidget.cpp', 'loglist.cpp', 'copyeventfilter.cpp', 'envfs.cpp', 'env.cpp', 'envmetrics.cpp', 'envmodule.cpp',
       'envsecurity.cpp', 'envwindows.cpp', 'shared/util.cpp', 'shared/windows_error.cpp', 'shared/appconfig.cpp',
       'shared/fileentry.cpp', 'shared/directoryentry.cpp', 'shared/filesorigin.cpp', 'shared/originconnection.cpp',
       'shared/fileregister.cpp', 'shared/directorystats.cpp') + $bsatkAll;
     Libs = $logicLibs + $bsatkLibs + @("$Qt\lib\Qt6Test.lib", "$Qt\lib\Qt6Concurrent.lib", 'psapi.lib', 'wbemuuid.lib',
       'uuid.lib', 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'mainwindow_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the shared Fluent pieces (Settings rows, the page list, switches, plain headings, the game
  # badge) over real widgets; offscreen
  $org += @{ Name = 'fluentwidgets_test'; Logic = $true; Moc = @('fluentswitch.h', 'usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB');
     Src = @('fluentsettings.cpp', 'fluentnavigation.cpp', 'fluentpanels.cpp', 'fluentswitch.cpp', 'fluentmotion.cpp',
       'fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs + @("$Qt\lib\Qt6Test.lib", 'dwmapi.lib');
     Args = @('--out', (Join-Path $runs 'fluentwidgets_test.log'), '-platform', 'offscreen'); Desk = $true }
  # the icon glyphs from their SVGs and the recolored icons, with MO2's own resources; offscreen
  $org += @{ Name = 'fluenticons_test'; Logic = $true; Moc = @('usertheme.h');
     Flags = @('/DQT_GUI_LIB', '/DQT_WIDGETS_LIB', "/I$Qt\include\QtGui\6.12.0", "/I$Qt\include\QtGui\6.12.0\QtGui",
       "/I$Qt\include\QtCore\6.12.0", "/I$Qt\include\QtCore\6.12.0\QtCore");
     Qrc = '..\..\..\..\modorganizer\src\resources.qrc'; Src = @('fluenticons.cpp', 'usertheme.cpp');
     Libs = $logicLibs; Args = @('--out', (Join-Path $runs 'fluenticons_test.log'), '-platform', 'offscreen'); Desk = $true }
  if ($OnlyTests) { $OnlyTests = @($OnlyTests | ForEach-Object { $_ -split ',' }) }
  foreach ($t in $org) {
    if ($OnlyTests -and ($OnlyTests -notcontains $t.Name)) { continue }
    # a test that writes beside its exe has a folder of its own
    $exeDir = if ($t.Folder) { Join-Path $bin $t.Folder } else { $bin }
    New-Item -ItemType Directory -Force $exeDir | Out-Null
    $exe = "$exeDir\$($t.Name).exe"
    $extra = @()
    foreach ($h in $t.Moc) {
      $mocOut = Join-Path $runs ('moc_' + [IO.Path]::GetFileNameWithoutExtension($h) + '.cpp')
      $mocIn = if ([IO.Path]::IsPathRooted($h)) { $h } else { "$orgSrc\$h" }   # a header of the tests' own comes with its path
      & "$Qt\bin\moc.exe" $mocIn -o $mocOut "-I$orgSrc" "-I$dir" "-I$uibaseSrc" "-I$uibaseSrc\game_features" "-I$Qt\include" "-I$Qt\include\QtCore" "-I$Qt\include\QtWidgets" "-I$Qt\include\QtGui" | Out-Null
      if ($LASTEXITCODE -ne 0) { throw "moc failed: $h" }
      # the moc output of a header whose classes' member types come from a test's stand-ins
      if ($t.MocPrelude -and $h -eq $t.MocPrelude[0]) {
        Set-Content -Encoding utf8 $mocOut ("#include `"$dir\$($t.MocPrelude[1])`"`r`n" + [IO.File]::ReadAllText($mocOut))
      }
      $extra += $mocOut
    }
    # forms the sources include as ui_<name>.h
    $uiFlags = @()
    if ($t.Uic) {
      $uiDir = Join-Path $runs 'ui'
      New-Item -ItemType Directory -Force $uiDir | Out-Null
      foreach ($u in $t.Uic) {
        & "$Qt\bin\uic.exe" "$orgSrc\$u.ui" -o "$uiDir\ui_$u.h"
        if ($LASTEXITCODE -ne 0) { throw "uic failed: $u" }
      }
      $uiFlags = @("/I$uiDir")
    }
    # a version resource for a test exe whose program reads its own version
    $resLibs = @()
    if ($t.Res) {
      $resOut = Join-Path $runs ([IO.Path]::GetFileNameWithoutExtension($t.Res) + '.res')
      & rc.exe /nologo "/fo$resOut" "$dir\$($t.Res)" | Out-Null
      if ($LASTEXITCODE -ne 0) { throw "rc failed: $($t.Res)" }
      $resLibs = @($resOut)
    }
    # Qt resources the test brings (rcc)
    if ($t.Qrc) {
      $qrcName = [IO.Path]::GetFileNameWithoutExtension($t.Qrc)
      $qrcOut = Join-Path $runs "qrc_$qrcName.cpp"
      & "$Qt\bin\rcc.exe" -name $qrcName "$dir\$($t.Qrc)" -o $qrcOut
      if ($LASTEXITCODE -ne 0) { throw "rcc failed: $($t.Qrc)" }
      $extra += $qrcOut
    }
    Build-Binary $t.Name (@("$dir\$($t.Name).cpp") + @($t.Src | Where-Object { $_ } | ForEach-Object { if ([IO.Path]::IsPathRooted($_)) { $_ } else { "$orgSrc\$_" } }) + $extra) $(if ($t.Logic) { $logicFlags + @($t.Flags) + $uiFlags } else { $orgFlags }) (@($t.Libs) + $resLibs + $quiet) $exe
    Instrument $exe
    $tests += @{ Name = $t.Name; Exe = $exe; Args = $t.Args; Desk = [bool]$t.Desk }
  }
}

# ---- own: the Bethesda game plugins (revamped\games\bethesda)
if ($suites -contains 'own') {
  if ($OnlyTests) { $OnlyTests = @($OnlyTests | ForEach-Object { $_ -split ',' }) }
  $dir = (Resolve-Path (Join-Path $here '..\bethesda')).Path
  $bg = Join-Path $source 'revamped\games\bethesda'
  $zlib = Join-Path $Deps 'zlib-v1.3.1'
  $zlibLib = "$zlib\lib\zlibstatic.lib"
  $ownFlags = @('/permissive-', '/DQT_NO_DEBUG', "/I$bg", "/I$zlib\include")
  # the console tests of the readers and the list formats: they exit with 0 when all pass
  $readers = @(
    @{ Name = 'boundedreader_test'; Src = @(); Flags = @("/I$bg\util"); Args = @() },
    @{ Name = 'savereaders_test'; Args = @()
       Src = @('saves\lz4block.cpp', 'saves\zlibprefix.cpp', 'saves\skyrimsave.cpp', 'saves\fallout4save.cpp', 'saves\fallout3save.cpp') },
    @{ Name = 'savereaders_more_test'; Src = @('saves\oblivionsave.cpp', 'saves\morrowindsave.cpp', 'saves\starfieldsave.cpp'); Args = @() },
    @{ Name = 'loadorderfiles_test'; Src = @('plugins\loadorderfiles.cpp'); Flags = @("/I$bg\plugins"); Args = @("$dir\golden\skyrimse") },
    @{ Name = 'steamlibraries_test'; Src = @('detection\steamlibraries.cpp'); Flags = @("/I$bg\detection"); Args = @() })
  foreach ($t in $readers) {
    if ($OnlyTests -and ($OnlyTests -notcontains $t.Name)) { continue }
    $exe = "$bin\$($t.Name).exe"
    Build-Binary $t.Name (@("$dir\$($t.Name).cpp") + @($t.Src | Where-Object { $_ } | ForEach-Object { "$bg\$_" })) ($ownFlags + @($t.Flags)) @($zlibLib, 'user32.lib', 'advapi32.lib') $exe
    Instrument $exe
    $tests += @{ Name = $t.Name; Exe = $exe; Args = $t.Args; Desk = $false }
  }
  # the framework and every game plugin in one program, so all their lines are measured: the files
  # the plugins write (the profile's lists, the games' INIs and Data folders), on temp folders with
  # a stand-in organizer. QT_STATICPLUGIN: one program can't export fourteen Qt plugins
  if (-not $OnlyTests -or ($OnlyTests -contains 'gamefiles_test')) {
    $mocDir = Join-Path $runs 'moc-bethesda'
    New-Item -ItemType Directory -Force $mocDir | Out-Null
    $bgSources = @(Get-ChildItem $bg -Recurse -Filter *.cpp | ForEach-Object FullName)
    $bgHeaders = @(Get-ChildItem $bg -Recurse -Filter *.h | Where-Object { Select-String -Path $_.FullName -Pattern '^\s*Q_OBJECT\b' -Quiet })
    $bgMocs = @(foreach ($h in $bgHeaders) {
        $mocOut = Join-Path $mocDir "moc_$($h.BaseName).cpp"
        & "$Qt\bin\moc.exe" $h.FullName -o $mocOut "-I$bg" "-I$uibaseSrc" "-I$uibaseSrc\game_features" "-I$Qt\include" "-I$Qt\include\QtCore" | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "moc failed: $($h.FullName)" }
        $mocOut })
    $exe = "$bin\gamefiles_test.exe"
    Build-Binary 'gamefiles_test' (@("$dir\gamefiles_test.cpp") + $bgSources + $bgMocs) ($ownFlags + @('/DQT_STATICPLUGIN', "/I$here",
        "/I$here\uibase", "/I$uibaseSrc", "/I$uibaseSrc\game_features", "/I$source\upstream\modorganizer_super\revamped_fluent") + $qtInc) `
      (@($uibaseLib, $zlibLib) + $qtLib[0..2] + @('version.lib', 'advapi32.lib', 'shell32.lib', 'ole32.lib', 'user32.lib', 'shlwapi.lib', 'gdi32.lib') + $quiet) $exe
    Instrument $exe
    $tests += @{ Name = 'gamefiles_test'; Exe = $exe; Args = @('--out', "$runs\gamefiles_test.log", '-platform', 'offscreen'); Desk = $true }
  }
}

# ---- own: concurrent NXM registrations, isolated from the Windows registry
if (($suites -contains 'own') -and (-not $OnlyTests -or ($OnlyTests -contains 'handlerstorage_test'))) {
  $nxmSrc = Join-Path $source 'nxmhandler\src'
  $mocOut = Join-Path $runs 'moc_handlerstorage.cpp'
  & "$Qt\bin\moc.exe" "$nxmSrc\handlerstorage.h" -o $mocOut "-I$Qt\include" "-I$Qt\include\QtCore" | Out-Null
  if ($LASTEXITCODE -ne 0) { throw 'moc failed for handlerstorage.h' }
  $exe = Join-Path $bin 'handlerstorage_test.exe'
  Build-Binary 'handlerstorage_test' @("$here\own\handlerstorage_test.cpp", $mocOut) (@('/permissive-', '/DQT_NO_DEBUG',
    '/D_CRT_SECURE_NO_WARNINGS', "/I$nxmSrc") + $qtInc) @($qtLib[0]) $exe
  Instrument $exe
  $tests += @{ Name = 'handlerstorage_test'; Exe = $exe; Args = @('--out', "$runs\handlerstorage_test.log"); Desk = $true }
}

# ---- own: the NXM handler's file update, with a synthetic browser state
if (($suites -contains 'own') -and (-not $OnlyTests -or ($OnlyTests -contains 'chromeprotocol_test'))) {
  $exe = Join-Path $bin 'chromeprotocol_test.exe'
  Build-Binary 'chromeprotocol_test' @("$here\own\chromeprotocol_test.cpp") (@('/permissive-', '/DQT_NO_DEBUG',
    '/D_CRT_SECURE_NO_WARNINGS', "/I$source\nxmhandler\src") + $qtInc) @($qtLib[0]) $exe
  Instrument $exe
  $tests += @{ Name = 'chromeprotocol_test'; Exe = $exe; Args = @() }
}

# ---- own: the installer's Qt window (revamped\installer\qtui\main.cpp is part of the test's own source;
# the setup engine is a stand-in, a copy of the exe; everything on temp folders, on the private desktop)
if ($suites -contains 'own') {
  if (-not $OnlyTests -or ($OnlyTests -contains 'installerwindow_test')) {
    $qtui = Join-Path $source 'revamped\installer\qtui'
    $ownCpp = Join-Path $here 'own'
    $qrcOut = Join-Path $runs 'qrc_resources.cpp'
    & "$Qt\bin\rcc.exe" -name resources "$qtui\resources.qrc" -o $qrcOut
    if ($LASTEXITCODE -ne 0) { throw 'rcc failed: installer resources' }
    $exeDir = Join-Path $bin 'installerwindow'
    New-Item -ItemType Directory -Force $exeDir | Out-Null
    $exe = "$exeDir\installerwindow_test.exe"
    Build-Binary 'installerwindow_test' @("$ownCpp\installerwindow_test.cpp", $qrcOut) (@('/permissive-', '/DQT_NO_DEBUG', '/D_CRT_SECURE_NO_WARNINGS', "/I$here\organizer", "/I$qtui") + $qtInc) `
      (@($qtLib[0..2]) + @('user32.lib', 'gdi32.lib', 'shell32.lib', 'ole32.lib', 'dwmapi.lib', 'uuid.lib', 'advapi32.lib') + $quiet) $exe
    Instrument $exe
    $tests += @{ Name = 'installerwindow_test'; Exe = $exe; Args = @('--out', "$runs\installerwindow_test.log"); Desk = $true }
  }
}

# ---- own: the installer's C#. Its sources go into a library (not instrumented here: collect
# measures .NET Framework assemblies as they load, from their .pdb) that a test program loads
if ($OnlyTests) { $OnlyTests = @($OnlyTests | ForEach-Object { $_ -split ',' }) }
if (($suites -contains 'own') -and (-not $OnlyTests -or ($OnlyTests -contains 'release_versions_test') -or ($OnlyTests -contains 'uninstall_test') -or ($OnlyTests -contains 'install_test'))) {
  $cs = Join-Path $source 'revamped\installer'
  $csDir = Join-Path $bin 'installer'
  New-Item -ItemType Directory -Force $csDir | Out-Null
  $csSources = @(Get-ChildItem $cs -Filter *.cs | ForEach-Object FullName)
  $refs = @('System.Windows.Forms', 'System.Drawing', 'System.Web.Extensions', 'System.IO.Compression',
    'System.IO.Compression.FileSystem' | ForEach-Object { "/reference:$_.dll" })
  $csTexts = @(Get-ChildItem "$cs\texts" -Filter *.json | ForEach-Object { "/resource:$($_.FullName),Mo2RevampedSetup.texts.$($_.Name)" })
  Wait-Memory
  & $Csc /nologo /define:INVENTORY_FIXTURES /target:library /langversion:5 /debug:full /optimize- /platform:x64 "/out:$csDir\setupparts.dll" @refs @csTexts @csSources |
    Set-Content -Encoding utf8 (Join-Path $objRoot 'setupparts.csc.log')
  if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $objRoot 'setupparts.csc.log') -Tail 20 | Out-Host; throw 'setupparts: csc failed' }
  $csSources | Add-Content -Encoding utf8 $compiledList
  & $Csc /nologo /target:exe /platform:x64 "/out:$csDir\release_versions_test.exe" (Join-Path $here '..\installer\release_versions_test.cs') |
    Set-Content -Encoding utf8 (Join-Path $objRoot 'release_versions_test.csc.log')
  if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $objRoot 'release_versions_test.csc.log') -Tail 20 | Out-Host; throw 'release_versions_test: csc failed' }
  if (-not $OnlyTests -or ($OnlyTests -contains 'release_versions_test')) {
    $tests += @{ Name = 'release_versions_test'; Exe = "$csDir\release_versions_test.exe"; Args = @("$csDir\setupparts.dll"); Desk = $false }
  }
  # the uninstall over folders and a registry key of its own (SetupEngine's seams; it stops
  # itself before any change outside them); on the private desktop: it starts copies of itself
  if (-not $OnlyTests -or ($OnlyTests -contains 'uninstall_test')) {
    & $Csc /nologo /target:exe /platform:x64 /debug:pdbonly "/out:$csDir\uninstall_test.exe" (Join-Path $here '..\installer\uninstall_test.cs') |
      Set-Content -Encoding utf8 (Join-Path $objRoot 'uninstall_test.csc.log')
    if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $objRoot 'uninstall_test.csc.log') -Tail 20 | Out-Host; throw 'uninstall_test: csc failed' }
    $tests += @{ Name = 'uninstall_test'; Exe = "$csDir\uninstall_test.exe"; Args = @('--out', (Join-Path $runs 'uninstall_test.log'), "$csDir\setupparts.dll"); Desk = $true }
  }
  # the install, update and restore: the same harness with install_test.cs (INSTALL_TEST)
  if (-not $OnlyTests -or ($OnlyTests -contains 'install_test')) {
    & $Csc /nologo /target:exe /platform:x64 /debug:pdbonly /define:INSTALL_TEST /reference:System.IO.Compression.dll /reference:System.Web.Extensions.dll "/win32manifest:$(Join-Path $here '..\installer\install_test.manifest')" "/out:$csDir\install_test.exe" (Join-Path $here '..\installer\uninstall_test.cs') (Join-Path $here '..\installer\install_test.cs') (Join-Path $here '..\installer\backend_test.cs') (Join-Path $here '..\installer\vcruntime_test.cs') (Join-Path $here '..\installer\engine_edges_test.cs') |
      Set-Content -Encoding utf8 (Join-Path $objRoot 'install_test.csc.log')
    if ($LASTEXITCODE -ne 0) { Get-Content (Join-Path $objRoot 'install_test.csc.log') -Tail 20 | Out-Host; throw 'install_test: csc failed' }
    $tests += @{ Name = 'install_test'; Exe = "$csDir\install_test.exe"; Args = @('--out', (Join-Path $runs 'install_test.log'), "$csDir\setupparts.dll"); Desk = $true }
  }
}

# ---- usvfs: its own CMake build (x64), the whole tree instrumented
if ($suites -contains 'usvfs') {
  $script:reused = $false   # its binaries are always built again
  $copy = Join-Path $Out 'usvfs-src'
  $ubuild = Join-Path $Out 'usvfs-build'
  if (-not (Test-Path "$UsvfsDeps\x64-windows-static-md\include\gtest")) { throw "no vcpkg packages with gtest in -UsvfsDeps: $UsvfsDeps" }
  # the copy (build outputs and test leftovers stay out; the exes are deleted below so they relink uninstrumented)
  & robocopy.exe $usvfsSrc $copy /MIR /XD bin lib vsbuild32 vsbuild64 temp .git /XF *.log /NFL /NDL /NJH /NJS /NP | Out-Null
  if ($LASTEXITCODE -ge 8) { throw "robocopy of usvfs failed ($LASTEXITCODE)" }
  # the reference logs of usvfs_test_runner are the only logs the copy wants
  $refFixtures = Join-Path $usvfsSrc 'test\fixtures'
  Get-ChildItem $refFixtures -Recurse -Filter *.log | ForEach-Object {
    Copy-Item $_.FullName (Join-Path $copy ('test\fixtures' + $_.FullName.Substring($refFixtures.Length))) -Force
  }
  # no reproducible-build flags: /pathmap would rewrite the source paths the coverage data names; no /OPT:ICF or /OPT:REF
  $cm = Join-Path $copy 'CMakeLists.txt'
  (Get-Content $cm -Raw).Replace('$<NOT:$<CONFIG:DEBUG>>', '$<CONFIG:CoverageOff>') | Set-Content -Encoding utf8 -NoNewline $cm
  Remove-Item (Join-Path $copy 'test\temp') -Recurse -Force -ErrorAction SilentlyContinue   # leftovers of an aborted run break the next one
  foreach ($d in 'bin', 'test\bin', 'lib') {
    Get-ChildItem (Join-Path $copy $d) -Include *.exe, *.dll -File -ErrorAction SilentlyContinue | Remove-Item -Force
  }
  $env:VCPKG_ROOT = $VcpkgRoot
  $linkCov = '/DEBUG /PROFILE /OPT:NOREF /OPT:NOICF /INCREMENTAL:NO'
  Wait-Memory
  $ErrorActionPreference = 'Continue'
  & cmake.exe -S $copy -B $ubuild -G 'Visual Studio 17 2022' -A x64 -T v143 -DBUILD_TESTING=ON `
    "-DCMAKE_TOOLCHAIN_FILE=$VcpkgRoot\scripts\buildsystems\vcpkg.cmake" -DVCPKG_MANIFEST_MODE=OFF "-DVCPKG_INSTALLED_DIR=$UsvfsDeps" `
    -DVCPKG_TARGET_TRIPLET=x64-windows-static-md '-DCMAKE_CXX_FLAGS=/EHsc /MP2 /W3' '-DCMAKE_CXX_FLAGS_RELEASE=/MD /Zi /Od /Ob0 /DNDEBUG' `
    "-DCMAKE_EXE_LINKER_FLAGS_RELEASE=$linkCov" "-DCMAKE_SHARED_LINKER_FLAGS_RELEASE=$linkCov" `
    "-DCMAKE_MODULE_LINKER_FLAGS_RELEASE=$linkCov" 2>&1 | Set-Content -Encoding utf8 (Join-Path $objRoot 'usvfs.configure.log')
  $code = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($code -ne 0) { Get-Content (Join-Path $objRoot 'usvfs.configure.log') -Tail 20 | Out-Host; throw 'usvfs configure failed' }
  Wait-Memory
  $ErrorActionPreference = 'Continue'
  & cmake.exe --build $ubuild --config Release -- /m:2 /nodeReuse:false /v:minimal /clp:ErrorsOnly 2>&1 |
    Set-Content -Encoding utf8 (Join-Path $objRoot 'usvfs.build.log')
  $code = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($code -ne 0) { Get-Content (Join-Path $objRoot 'usvfs.build.log') -Tail 30 | Out-Host; throw 'usvfs build failed' }
  # Only the precompiled header sources are listed as compiled: they have no code. Any other
  # source the data doesn't name ran in no instrumented binary, and the report must say so.
  Get-ChildItem (Join-Path $copy 'src') -Recurse -Filter pch.cpp | ForEach-Object FullName | Add-Content -Encoding utf8 $compiledList
  Set-Content -Encoding utf8 (Join-Path $Out 'usvfs-root.txt') (Join-Path $copy 'src')
  $ubin = Join-Path $copy 'test\bin'
  foreach ($f in @(Get-ChildItem $ubin -Filter *_x64.exe) + @(Get-ChildItem $ubin -Filter *_x64.dll) +
      @(Get-Item (Join-Path $copy 'lib\usvfs_x64.dll'), (Join-Path $copy 'bin\usvfs_proxy_x64.exe'))) {
    Instrument $f.FullName
  }
  foreach ($n in 'tvfs_test', 'shared_test', 'benaphore_test', 'thooklib_test', 'tinjectlib_test', 'maptracker_test', 'usvfs_proxy_test',
      'usvfs_test_runner', 'usvfs_global_test_runner') {
    $a = if ($n -like '*runner') { @('--gtest_filter=-*x86*:*ops32*') } else { @() }
    $tests += @{ Name = "usvfs_$n"; Exe = "$ubin\${n}_x64.exe"; Args = $a; Desk = $false; Dir = $copy }
  }
}

# ---- run every test under collect (the instrumented uibase.dll sits next to the exes)
$env:PATH = "$bin;$Qt\bin;$env:PATH"
$failed = @()
foreach ($t in $tests) {
  Wait-Memory
  $covFile = "$runs\$($t.Name).coverage"
  if ($t.Desk) {
    $quoted = ($t.Args | ForEach-Object { "`"$_`"" }) -join ' '
    $line = "`"$cov`" collect --nologo -f coverage -o `"$covFile`" `"$($t.Exe)`" $quoted"
    & $Desk -CommandLine $line -WorkDir $bin -Wait -TimeoutMs 600000 | Out-Null
    $log = $t.Args[1]
    # a test that started programs can still hold its log for a moment after collect returns
    $text = ''
    for ($try = 0; $try -lt 60 -and (Test-Path $log); $try++) {
      try { $text = [IO.File]::ReadAllText($log); break } catch [System.IO.IOException] { Start-Sleep -Milliseconds 500 }
    }
    $summary = ($text -split "`n" | Where-Object { $_ -match "^$($t.Name): \d+ passed" } | Select-Object -First 1)
    if (-not $summary -or $summary -notmatch ' 0 failed') { $failed += $t.Name }
    Write-Host "$($t.Name): $summary"
  } else {
    Push-Location $(if ($t.Dir) { $t.Dir } else { $bin })
    $ErrorActionPreference = 'Continue'   # collect writes the tests' stderr; that must not abort the run
    try { & $cov collect --nologo -f coverage -o $covFile $t.Exe @($t.Args) 2>&1 | Tee-Object -Variable said | Select-Object -Last 3 | Out-Host; @($said) -match '^FAIL' | Out-Host } finally { Pop-Location; $ErrorActionPreference = 'Stop' }
    # collect returns the test's exit code
    if ($LASTEXITCODE -ne 0) { $failed += $t.Name }
  }
  if (-not (Test-Path $covFile)) { Write-Host "$($t.Name): no coverage file"; $failed += $t.Name }
}

# ---- own: me3_compat, the Rust crate of the DLL injected into Elden Ring. cargo llvm-cov runs its unit
# tests (tests_unit\*.rs, included by the sources with #[path]) and writes lcov; what only runs inside the
# game is marked `// cov-exclude: why` in the source, as in the C++. Offline: the dependencies are in
# cargo's cache; the tests' temp files go to a folder of their own
if (($suites -contains 'own' -or $suites -contains 'rust') -and (-not $OnlyTests -or ($OnlyTests -contains 'me3_compat_test'))) {
  $crate = Join-Path $source 'revamped\plugins\basic_games\games\me3_compat'
  $rustTarget = Join-Path $Out 'rust-target'
  $rustTmp = Join-Path $Out 'rust-tmp'
  New-Item -ItemType Directory -Force $rustTmp | Out-Null
  Wait-Memory
  $savedEnv = @{ PATH = $env:PATH; TEMP = $env:TEMP; TMP = $env:TMP; CARGO_TARGET_DIR = $env:CARGO_TARGET_DIR }
  $env:PATH = "$LlvmCovDir;$CargoBin;$env:PATH"
  $env:CARGO_TARGET_DIR = $rustTarget; $env:TEMP = $rustTmp; $env:TMP = $rustTmp
  Push-Location $crate
  $ErrorActionPreference = 'Continue'   # cargo writes its progress to stderr
  try {
    & cargo.exe llvm-cov --offline --lib --lcov --ignore-filename-regex tests_unit --output-path (Join-Path $runs 'me3_compat.lcov') 2>&1 |
      Tee-Object (Join-Path $objRoot 'me3_compat.cargo.log') | Where-Object { "$_" -match 'test result|FAILED|panicked|error' } | Select-Object -First 8 | Out-Host
    $rustCode = $LASTEXITCODE
  } finally {
    Pop-Location; $ErrorActionPreference = 'Stop'
    foreach ($k in $savedEnv.Keys) { if ($null -ne $savedEnv[$k]) { Set-Item -Path "env:$k" -Value $savedEnv[$k] } else { Remove-Item "env:$k" -ErrorAction SilentlyContinue } }
  }
  Write-Host "me3_compat_test: cargo llvm-cov exit $rustCode"
  if ($rustCode -ne 0 -or -not (Test-Path (Join-Path $runs 'me3_compat.lcov'))) { $failed += 'me3_compat_test' }
  # the build folder is large (about a gigabyte): kept only with -KeepRuns, for the next run
  if (-not $KeepRuns) { Remove-Item $rustTarget -Recurse -Force -ErrorAction SilentlyContinue }
  Remove-Item $rustTmp -Recurse -Force -ErrorAction SilentlyContinue
}

# ---- own: the build and publish scripts (revamped\installer\*.ps1), by Pester 6 in a process of its own:
# they are never run as they are (see tests\installer\powershell\harness.ps1); the coverage comes back as lcov
if (($suites -contains 'own' -or $suites -contains 'powershell') -and (-not $OnlyTests -or ($OnlyTests -contains 'powershell_test'))) {
  Wait-Memory
  $psOut = Join-Path $Out 'powershell'
  New-Item -ItemType Directory -Force $psOut | Out-Null
  $ErrorActionPreference = 'Continue'
  try {
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $here '..\installer\powershell\Invoke-PowerShellTests.ps1') -Out $psOut -Lcov (Join-Path $runs 'powershell.lcov') *> (Join-Path $objRoot 'powershell.pester.log')
    $psCode = $LASTEXITCODE
  } finally { $ErrorActionPreference = 'Stop' }
  Get-Content (Join-Path $objRoot 'powershell.pester.log') | Where-Object { $_ -match '^(Tests Passed|powershell_test|coverage:|\[-\])' } | Out-Host
  Write-Host "powershell_test: Pester exit $psCode"
  if ($psCode -ne 0 -or -not (Test-Path (Join-Path $runs 'powershell.lcov'))) { $failed += 'powershell_test' }
  Remove-Item $psOut -Recurse -Force -ErrorAction SilentlyContinue
}

# ---- merge and export
$files = @(Get-ChildItem $runs -Filter *.coverage | ForEach-Object FullName)
$lcovs = @(Get-ChildItem $runs -Filter *.lcov | ForEach-Object FullName)   # Rust and PowerShell: lcov, which coverage_report.py reads as it is
if (-not $files -and -not $lcovs) { throw 'no coverage collected' }
# an earlier export must not stay beside this one and be taken for it
$partsDir = Join-Path $Out 'parts'
$whole = Join-Path $Out 'coverage.cobertura.xml'
Remove-Item $whole -ErrorAction SilentlyContinue
Get-ChildItem $partsDir -Filter part*.cobertura.xml -ErrorAction SilentlyContinue | Remove-Item -Force

# exports one batch; a batch that fails (memory) is tried again in two halves
$script:coberturas = @()
function Export-Coverage([string[]]$batch) {
  Wait-Memory
  $xml = if ($batch.Count -eq $files.Count) { $whole } else {
    New-Item -ItemType Directory -Force $partsDir | Out-Null
    Join-Path $partsDir "part$($script:coberturas.Count).cobertura.xml"
  }
  $ErrorActionPreference = 'Continue'
  $mergeLog = & $cov merge --nologo --disable-console-output @batch -f cobertura -o $xml 2>&1
  $code = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($code -eq 0 -and (Test-Path $xml)) {
    $script:coberturas += $xml
    Write-Host "cobertura: $xml ($($batch.Count) runs)"
    return
  }
  Remove-Item $xml -ErrorAction SilentlyContinue
  $mergeLog | Select-Object -Last 10 | Out-Host
  if ($batch.Count -le 1) { throw "merge failed: $($batch -join ', ')" }
  $half = [int][Math]::Ceiling($batch.Count / 2)
  Write-Host "merge of $($batch.Count) runs failed, trying $half at a time"
  Export-Coverage $batch[0..($half - 1)]
  Export-Coverage $batch[$half..($batch.Count - 1)]
}
for ($i = 0; $i -lt $files.Count; $i += $MergeBatch) {
  Export-Coverage $files[$i..([Math]::Min($i + $MergeBatch, $files.Count) - 1)]
}
$script:coberturas += $lcovs

$usvfsRoot = Join-Path $Out 'usvfs-root.txt'
$reportArgs = $script:coberturas + @('--source', $source, '--compiled', $compiledList, '--json', (Join-Path $Out 'coverage-summary.json'),
  '--files', (Join-Path $Out 'uncovered-files.tsv'), '--excluded', (Join-Path $Out 'excluded-lines.tsv'))
if ($KeepRuns -or $MergeOnly -or $ReuseBuilt) { $reportArgs += '--retained' }
# Retained usvfs runs still refer to the instrumented copy during a partial rerun.
$hasUsvfs = @($files | Where-Object { [IO.Path]::GetFileName($_) -like 'usvfs_*.coverage' }).Count -gt 0
if ($hasUsvfs) {
  $copyRoot = (Get-Content -LiteralPath $usvfsRoot -Raw -Encoding UTF8).Trim()
  if (-not (Test-Path -LiteralPath $copyRoot -PathType Container)) {
    throw "Missing usvfs source copy for the retained runs: $copyRoot"
  }
  $reportArgs += @('--usvfs-src', $copyRoot)
}
& $Python -I (Join-Path $here 'coverage_report.py') @reportArgs
if ($LASTEXITCODE -ne 0) { throw "Coverage report failed ($LASTEXITCODE). Ignore any earlier summary in $Out." }
if ($failed) { Write-Host "tests that failed or gave no coverage: $($failed -join ', ')" }
exit $failed.Count
