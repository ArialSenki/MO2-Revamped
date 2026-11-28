# MO2 Revamped: builds and runs the archive library's C++ test (not shipped).
# The library's sources are compiled into the test; 7z.dll is copied next to it.
# The zip and 7z fixtures are made with Windows' tar.exe, the rar ones with
# WinRAR's Rar.exe when it is installed (skipped, and said, when it isn't).
#   powershell -ExecutionPolicy Bypass -File run.ps1 [-Out <folder>]
# Exit code: 0 when every check passed.
param(
  [string]$Out = (Join-Path $env:TEMP 'mo2r-cpp-archive'),
  [string]$SevenZip = 'D:\mo2build\upstream-out-612\7zip-26.06',
  [string]$SevenZipDll = 'D:\mo2build\upstream-out-612\install\bin\dlls\7z.dll',
  [string]$Rar = 'C:\Program Files\WinRAR\Rar.exe',
  [string]$VsDevCmd = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat'
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$source = (Resolve-Path (Join-Path $here '..\..\..\..')).Path
$src = Join-Path $source 'upstream\modorganizer_super\archive\src'

# the compiler's environment, once per shell
if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
  $envText = & cmd.exe /c "set `"PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%`" && `"$VsDevCmd`" -no_logo -arch=amd64 -host_arch=amd64 >nul && set"
  foreach ($line in $envText) {
    if ($line -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($matches[1])" -Value $matches[2] }
  }
}

$obj = Join-Path $Out 'obj'
$work = Join-Path $Out 'work'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $obj, (Join-Path $Out 'dlls'), $work | Out-Null
Copy-Item $SevenZipDll (Join-Path $Out 'dlls\7z.dll') -Force

$sources = @(Get-ChildItem $src -Filter *.cpp | ForEach-Object FullName)
& cl.exe /nologo /MP4 /std:c++20 /EHsc /MD /Zi /W1 /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DDLLEXPORT= `
  "/I$src" "/I$SevenZip\CPP" "/Fo$obj\\" "/Fd$obj\\" "/Fe$Out\archive_test.exe" (Join-Path $here 'archive_test.cpp') @sources `
  /link ole32.lib oleaut32.lib user32.lib advapi32.lib shlwapi.lib | Out-Host
if ($LASTEXITCODE -ne 0) { throw "archive_test didn't build" }

# the fixtures: one file in each format, and the same under names that are only
# an extension, have none, or the wrong one
Push-Location $work
try {
  Set-Content -Encoding ascii payload.txt 'payload'
  & "$env:SystemRoot\System32\tar.exe" -a -cf plain.zip payload.txt
  if ($LASTEXITCODE -ne 0) { throw 'no zip fixture' }
  & "$env:SystemRoot\System32\tar.exe" --format 7zip -cf plain.7z payload.txt
  if ($LASTEXITCODE -ne 0) { throw 'no 7z fixture' }
  $formats = @('zip', '7z')
  if (Test-Path $Rar) {
    & $Rar a -idq plain.rar payload.txt | Out-Host
    if ($LASTEXITCODE -ne 0) { throw 'no rar fixture' }
    $formats += 'rar'
  } else {
    Write-Host 'Rar.exe not found: rar not tested'
  }
  $cases = @()
  foreach ($f in $formats) {
    foreach ($name in "plain.$f", ".$f", "noext-$f", "upper.$($f.ToUpper())", "$f-as.dat") {
      if ($name -ne "plain.$f") { Copy-Item "plain.$f" $name }
      $cases += @('open', (Join-Path $work $name))
    }
  }
  Copy-Item plain.7z wrong.zip
  $cases += @('open', (Join-Path $work 'wrong.zip'))
  New-Item -ItemType Directory junk | Out-Null
  foreach ($name in '.zip', '.7z', '.rar', 'junk', 'junk.zip') {
    Set-Content -Encoding ascii "junk\$name" 'this is not an archive'
    $cases += @('junk', (Join-Path $work "junk\$name"))
  }
} finally { Pop-Location }

& "$Out\archive_test.exe" @cases | Out-Host
exit $LASTEXITCODE
