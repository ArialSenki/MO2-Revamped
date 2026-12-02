# Runs the Pester tests of the build and publish scripts (revamped\installer\*.ps1) with code coverage and writes
# the coverage as lcov, which coverage_report.py reads (module "powershell"; coverage.ps1 -Only powershell, or the
# own suite, calls this).
#
#   powershell -ExecutionPolicy Bypass -File Invoke-PowerShellTests.ps1 -Out <folder> -Lcov <file.lcov> [-NoCoverage]
#
# Needs Pester 6 (Import-Module Pester -RequiredVersion 6.2.0). No script is run as it is: see harness.ps1. The
# tests only write inside -Out (a temp folder of their own, MO2R_PS_TEST_TEMP) and compile and run stand-ins of
# external tools there; nothing is built, signed, published or installed, and no registry is touched.
#
# The coverage the lcov holds is of the scripts' own lines: the scripts run whole (Copy-QtRuntime,
# Build-PythonRuntimeOverlay, Check-Upstream), the copy of Build-UpstreamPlugins.ps1 in a made-up tree, and the
# functions of Build-Release.ps1 and Build-UpstreamPlugins.ps1 (their function files, at the scripts' own line
# numbers). Lines of Build-Release.ps1 outside its functions (the build) are listed with no hits, so that the
# cov-exclude marks of the script account for them.
param(
    [Parameter(Mandatory)][string]$Out,
    [Parameter(Mandatory)][string]$Lcov,
    [string]$PesterVersion = '6.2.0',
    [switch]$NoCoverage
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
. (Join-Path $here 'harness.ps1')
$installer = $script:InstallerDir

$temp = Join-Path $Out 'ps-temp'
if (Test-Path -LiteralPath $temp) { Remove-Item -LiteralPath $temp -Recurse -Force }
New-Item -ItemType Directory -Force -Path $temp | Out-Null
$env:MO2R_PS_TEST_TEMP = $temp
Import-Module Pester -RequiredVersion $PesterVersion

# the files instrumented: made before Pester starts
$wholeScripts = 'Copy-QtRuntime.ps1', 'Build-PythonRuntimeOverlay.ps1', 'Check-Upstream.ps1' | ForEach-Object { Join-Path $installer $_ }
$functionFiles = 'Build-Release.ps1', 'Build-UpstreamPlugins.ps1' | ForEach-Object { Get-FunctionFile (Join-Path $installer $_) }
$treeScript = Join-Path (Get-UpstreamTree) 'source\revamped\installer\Build-UpstreamPlugins.ps1'

$config = New-PesterConfiguration
$config.Run.Path = $here
$config.Run.PassThru = $true
$config.Output.Verbosity = 'Normal'
$config.CodeCoverage.Enabled = -not $NoCoverage
$config.CodeCoverage.Path = @($wholeScripts) + @($functionFiles) + @($treeScript)
$config.CodeCoverage.OutputFormat = 'Cobertura'
$config.CodeCoverage.OutputPath = (Join-Path $Out 'powershell.cobertura.xml')
# Pester cuts the length of this root off the start of every file name: with the drive's root, the rest is a path from it
$driveRoot = [IO.Path]::GetPathRoot($Out)
$config.CodeCoverage.ReportRoot = $driveRoot
$result = Invoke-Pester -Configuration $config

if (-not $NoCoverage) {
    # the original path of each instrumented file
    $original = @{}
    foreach ($script in $wholeScripts) { $original[$script.ToLowerInvariant()] = $script }
    foreach ($file in $functionFiles + @($treeScript)) { $original[$file.ToLowerInvariant()] = Join-Path $installer ([IO.Path]::GetFileName($file)) }
    $hits = @{}
    [xml]$xml = Get-Content -LiteralPath $config.CodeCoverage.OutputPath.Value -Raw
    foreach ($class in $xml.SelectNodes('//class')) {
        $name = $class.filename
        $name = [IO.Path]::GetFullPath($(if ([IO.Path]::IsPathRooted($name)) { $name } else { Join-Path $driveRoot $name }))
        $target = $original[$name.ToLowerInvariant()]
        if (-not $target) { continue }
        if (-not $hits.ContainsKey($target)) { $hits[$target] = @{} }
        foreach ($line in $class.SelectNodes('.//line')) {
            $n = [int]$line.number; $h = [int]$line.hits
            if (-not $hits[$target].ContainsKey($n) -or $hits[$target][$n] -lt $h) { $hits[$target][$n] = $h }
        }
    }
    # Build-Release.ps1's own lines outside its functions, which no test runs (the build itself)
    $buildRelease = Join-Path $installer 'Build-Release.ps1'
    $tokens = $null; $errors = $null
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($buildRelease, [ref]$tokens, [ref]$errors)
    $functions = @($ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false))
    $outside = {
        param($node)
        if ($node -isnot [System.Management.Automation.Language.CommandAst] -and $node -isnot [System.Management.Automation.Language.AssignmentStatementAst] -and
            $node -isnot [System.Management.Automation.Language.ThrowStatementAst]) { return $false }
        for ($parent = $node.Parent; $parent; $parent = $parent.Parent) { if ($parent -is [System.Management.Automation.Language.ParamBlockAst]) { return $false } }
        $line = $node.Extent.StartLineNumber
        foreach ($function in $functions) { if ($line -ge $function.Extent.StartLineNumber -and $line -le $function.Extent.EndLineNumber) { return $false } }
        return $true
    }
    if (-not $hits.ContainsKey($buildRelease)) { $hits[$buildRelease] = @{} }
    foreach ($node in $ast.FindAll($outside, $true)) {
        $n = $node.Extent.StartLineNumber
        if (-not $hits[$buildRelease].ContainsKey($n)) { $hits[$buildRelease][$n] = 0 }
    }
    $text = New-Object System.Text.StringBuilder
    foreach ($file in $hits.Keys | Sort-Object) {
        [void]$text.AppendLine("SF:$file")
        foreach ($n in $hits[$file].Keys | Sort-Object { [int]$_ }) { [void]$text.AppendLine("DA:$n,$($hits[$file][$n])") }
        [void]$text.AppendLine('end_of_record')
    }
    [IO.File]::WriteAllText($Lcov, $text.ToString(), [Text.UTF8Encoding]::new($false))
    Write-Host "coverage: $Lcov"
}
Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
Write-Host "powershell_test: $($result.PassedCount) passed, $($result.FailedCount) failed"
exit $result.FailedCount
