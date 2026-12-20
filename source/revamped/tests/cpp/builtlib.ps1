# MO2 Revamped: is a built uibase (or bsatk) current for the sources of this tree?
# Dot-sourced by the C++ test runners, so a test never links, without saying so, a
# library older than the sources it is compiled against.
#
# A CMake build folder is current when the sources it was configured from have the
# same content as this tree's (line endings aside) and none of them changed after the
# library was last built. File times of this tree don't matter: a new checkout or
# worktree can use the build of another one.

$script:CompiledKinds = '.cpp', '.h', '.hpp', '.rc', '.ui', '.qrc', '.def'

# the source folders of a library, relative to source\upstream (or a build's own source folder)
function Get-LibrarySourceDirs([string]$project) {
  $dirs = @("modorganizer_super\$project\src")
  if ($project -eq 'uibase') { $dirs += 'modorganizer_super\revamped_fluent' }
  return $dirs
}

# relative path -> file, for what takes part in a build
function Get-LibrarySources([string]$root, [string]$project) {
  $files = @{}
  foreach ($dir in Get-LibrarySourceDirs $project) {
    $full = Join-Path $root $dir
    if (-not (Test-Path -LiteralPath $full)) { continue }
    $full = (Get-Item -LiteralPath $full).FullName
    foreach ($f in Get-ChildItem -LiteralPath $full -Recurse -File) {
      if ($script:CompiledKinds -contains $f.Extension -or $f.Name -eq 'CMakeLists.txt') {
        $files["$dir\$($f.FullName.Substring($full.Length + 1))"] = $f
      }
    }
  }
  return $files
}

# why the library of a CMake build folder can't be used for this tree; nothing when it can.
# $repoSource is this tree's "source" folder.
function Get-StaleLibraryReason([string]$build, [string]$project, [string]$repoSource) {
  $lib = "$build\$project\src\RelWithDebInfo\$project.lib"
  if (-not (Test-Path -LiteralPath $lib)) { return "no $project.lib ($lib)" }
  $cache = "$build\CMakeCache.txt"
  $found = $null
  if (Test-Path -LiteralPath $cache) {
    $found = Select-String -LiteralPath $cache -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL=(.+)$' | Select-Object -First 1
  }
  if (-not $found) { return "can't tell which sources it was built from (no CMake cache in $build)" }
  $home_ = $found.Matches[0].Groups[1].Value.Trim()

  $ours = Get-LibrarySources (Join-Path $repoSource 'upstream') $project
  $theirs = Get-LibrarySources $home_ $project
  if ($ours.Count -eq 0) { throw "no $project sources under $repoSource" }
  foreach ($name in @($ours.Keys) + @($theirs.Keys) | Sort-Object -Unique) {
    if (-not $ours.ContainsKey($name) -or -not $theirs.ContainsKey($name)) {
      return "built from other sources: $name is only in $(if ($ours.ContainsKey($name)) { 'this tree' } else { $home_ })"
    }
    $a = [IO.File]::ReadAllText($ours[$name].FullName).Replace("`r`n", "`n")
    $b = [IO.File]::ReadAllText($theirs[$name].FullName).Replace("`r`n", "`n")
    if (-not [string]::Equals($a, $b, [StringComparison]::Ordinal)) {
      return "built from other sources: $name differs from $home_"
    }
  }

  # MSBuild touches lastbuildstate on every successful build, also when nothing was linked again
  $built = (@($lib, "$build\$project\src\RelWithDebInfo\$project.dll",
      "$build\$project\src\$project.dir\RelWithDebInfo\$project.tlog\$project.lastbuildstate") |
      Where-Object { Test-Path -LiteralPath $_ } | ForEach-Object { (Get-Item -LiteralPath $_).LastWriteTime } |
      Sort-Object -Descending | Select-Object -First 1)
  $newer = $theirs.Values | Where-Object { $script:CompiledKinds -contains $_.Extension -and $_.LastWriteTime -gt $built } |
    Sort-Object LastWriteTime -Descending | Select-Object -First 1
  if ($newer) {
    return ("older than its sources: built {0:yyyy-MM-dd HH:mm}, {1} changed {2:yyyy-MM-dd HH:mm}" -f $built, $newer.FullName, $newer.LastWriteTime)
  }
}

# a build folder the caller named: stop (or only warn, with -AllowStale) when it isn't current
function Assert-CurrentLibrary([string]$build, [string]$project, [string]$repoSource, [switch]$AllowStale) {
  $reason = Get-StaleLibraryReason $build $project $repoSource
  if (-not $reason) { return }
  $message = "${project} in ${build}: $reason"
  if ($AllowStale) { Write-Warning "$message (used anyway: -AllowStale)" }
  else { throw "$message. Build $project from these sources, or pass -AllowStale to use it anyway." }
}

# the most recently built CMake folder under $root whose $project is current for this tree
function Find-CurrentLibraryBuild([string]$project, [string]$repoSource, [string]$root = 'D:\mo2build') {
  $candidates = @(foreach ($d in Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue) {
      foreach ($c in $d.FullName, "$($d.FullName)\build", "$($d.FullName)\upstream\build") {
        $lib = "$c\$project\src\RelWithDebInfo\$project.lib"
        if (Test-Path -LiteralPath $lib) {
          $out = "$c\$project\src\RelWithDebInfo\$project.dll"
          if (-not (Test-Path -LiteralPath $out)) { $out = $lib }
          [pscustomobject]@{ Build = $c; Time = (Get-Item -LiteralPath $out).LastWriteTime }
        }
      }
    }) | Sort-Object Time -Descending
  $rejected = @()
  foreach ($c in $candidates) {
    $reason = Get-StaleLibraryReason $c.Build $project $repoSource
    if (-not $reason) {
      Write-Host "using $project of $($c.Build)"
      return $c.Build
    }
    $rejected += "  $($c.Build): $reason"
  }
  throw ("no current $project build under $root for the sources in $repoSource. Build it first " +
    "(cmake --build <upstream build> --config RelWithDebInfo --target $project, or " +
    "D:\mo2build\scripts\build-worktree-upstream.cmd) and pass its folder." +
    $(if ($rejected) { "`n" + (($rejected | Select-Object -First 5) -join "`n") }))
}
