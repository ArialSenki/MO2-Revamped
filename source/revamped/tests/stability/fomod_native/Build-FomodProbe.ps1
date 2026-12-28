# Compile only. The GUI probe requires a separate private-desktop launcher.
[CmdletBinding()]
param(
  [Parameter(Mandatory)][string]$Runtime,
  [Parameter(Mandatory)][string]$Qt,
  [Parameter(Mandatory)][string]$Build,
  [string]$Python = 'python.exe',
  [ValidatePattern('^run[0-9]+$')][string]$Run = 'run1'
)
$ErrorActionPreference = 'Stop'
$Runtime = (Get-Item -LiteralPath $Runtime).FullName
$Qt = (Get-Item -LiteralPath $Qt).FullName
$ui = (Get-Item -LiteralPath "$PSScriptRoot\..\..\..\..\upstream\modorganizer_super\uibase\src").FullName
$Build = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Build)
if ((Test-Path -LiteralPath $Build) -or
    $Build.StartsWith("$Runtime\", [StringComparison]::OrdinalIgnoreCase)) {
  throw 'Choose a new disposable build directory outside the runtime'
}
$Python = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
foreach ($tool in 'cl.exe', 'dumpbin.exe', 'lib.exe') {
  Get-Command $tool -CommandType Application | Out-Null
}
foreach ($file in 'uibase.dll', 'plugins\installer_fomod.dll', 'revamped-fomod\installer_fomod.dll',
                  'dlls\Qt6Core.dll', 'dlls\Qt6Gui.dll', 'dlls\Qt6Widgets.dll', 'platforms\qwindows.dll') {
  if (-not (Test-Path -LiteralPath "$Runtime\$file" -PathType Leaf)) { throw "Missing $file" }
}

$oldTemp = $env:TEMP
$oldTmp = $env:TMP
New-Item -ItemType Directory -Path $Build | Out-Null
Push-Location -LiteralPath $Build
try {
  $env:TEMP = $env:TMP = $Build
  & $Python -B -I "$PSScriptRoot\prepare.py" make $Run
  if ($LASTEXITCODE) { throw 'Fixture generation failed' }
  # Import the runtime under test. Never copy or replace a runtime DLL.
  $exports = & dumpbin.exe /nologo /exports "$Runtime\uibase.dll"
  if ($LASTEXITCODE) { throw 'Cannot read uibase exports' }
  $names = @(foreach ($line in $exports) {
    if ($line -match '^\s*\d+\s+[A-F0-9]+\s+[A-F0-9]+\s+(\?\S+)') { $Matches[1] }
  })
  if (!$names.Count) { throw 'No C++ exports in uibase.dll' }
  @('LIBRARY uibase.dll', 'EXPORTS') + $names | Set-Content -Encoding ascii uibase.def
  & lib.exe /nologo /machine:x64 /def:uibase.def /out:uibase.lib
  if ($LASTEXITCODE) { throw 'Import library generation failed' }
  $flags = @(
    '/nologo', '/std:c++20', '/MD', '/EHsc', '/utf-8', '/Zc:__cplusplus', '/permissive-',
    '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/DQT_NO_DEBUG',
    '/D_ENABLE_EXTENDED_ALIGNED_STORAGE', '/I.', "/I$ui", "/I$ui\game_features",
    "/I$Qt\include", "/I$Qt\include\QtCore", "/I$Qt\include\QtGui", "/I$Qt\include\QtWidgets",
    "$PSScriptRoot\main.cpp", '/Fe:probe.exe', '/link', '/machine:x64', "/libpath:$Qt\lib",
    'uibase.lib', 'Qt6Core.lib', 'Qt6Gui.lib', 'Qt6Widgets.lib', 'user32.lib', 'shell32.lib'
  )
  & cl.exe @flags
  if ($LASTEXITCODE) { throw 'FOMOD probe build failed' }
  Write-Output "Built $Build\probe.exe and prepared $Run"
} finally {
  Pop-Location
  $env:TEMP = $oldTemp
  $env:TMP = $oldTmp
}
