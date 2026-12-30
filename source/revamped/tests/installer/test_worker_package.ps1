# PowerShell on Windows with .NET Framework. No UAC, setup entry points or subprocesses
# other than csc. All inputs are small synthetic files in a fresh directory.
param([Parameter(Mandatory=$true)][string]$OutputDirectory)
$ErrorActionPreference = 'Stop'
$installer = (Resolve-Path "$PSScriptRoot\..\..\installer").ProviderPath
$sourceDir = $installer
$sourceFiles = @('AssemblyInfo.cs','Mo2RevampedSetup.cs','InstallerText.cs','InstallerBackend.cs','VcRuntime.cs','SafeFiles.cs') |
    ForEach-Object { Join-Path $sourceDir $_ }
$iconPath = Join-Path $sourceDir '..\branding\MO2-Revamped.ico'
$manifestPath = Join-Path $sourceDir 'app.manifest'
$CscPath = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (Test-Path -LiteralPath $OutputDirectory) { throw 'Use an unused output directory.' }
$workRoot = (New-Item -ItemType Directory -Path $OutputDirectory).FullName
$qtRuntimeZip = Join-Path $workRoot 'qt.zip'
[IO.File]::WriteAllText($qtRuntimeZip, 'Qt fixture')
$parseErrors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile((Join-Path $sourceDir 'Build-Release.ps1'), [ref]$null, [ref]$parseErrors)
if ($parseErrors) { throw $parseErrors[0] }
$names = 'Invoke-Compiler', 'Invoke-SetupCompile', 'New-SetupBundle', 'Test-EmbeddedResources'
foreach ($func in $ast.FindAll({param($n) $n -is [Management.Automation.Language.FunctionDefinitionAst] -and $n.Name -in $names}, $true)) {
    . ([scriptblock]::Create($func.Extent.Text))
}
$resources = @()
$extra = @()
foreach ($leaf in 'payload.zip','eldenring-payload.zip','payload-manifest.json','eldenring-payload-manifest.json') {
    $file = Join-Path $workRoot $leaf
    [IO.File]::WriteAllText($file, "fixture-$leaf")
    $resources += "/resource:$file,Mo2RevampedSetup.$leaf"
    $extra += "Mo2RevampedSetup.$leaf"
}
foreach ($mode in 'setup','uninstall','isolated') {
    $output = Join-Path $workRoot "$mode.exe"
    $flags = @()
    $data = @()
    $expected = @('Mo2RevampedSetup.qt-runtime.zip','Mo2RevampedSetup.worker.exe','Mo2RevampedSetup.worker.sha256')
    if ($mode -eq 'setup') {
        $data = $resources
        $expected += $extra
    } else {
        $flags += 'UNINSTALLER_STUB'
        if ($mode -eq 'isolated') { $flags += 'ELDENRING_ONLY_INSTALLER' }
    }
    New-SetupBundle -OutputPath $output -Defines $flags -Resources $data
    Test-EmbeddedResources -InstallerPath $output -ExpectedResources $expected
    $assembly = [Reflection.Assembly]::LoadFrom($output)
    $embedded = $assembly.GetManifestResourceStream('Mo2RevampedSetup.worker.exe')
    $checksum = [IO.StreamReader]::new($assembly.GetManifestResourceStream('Mo2RevampedSetup.worker.sha256'))
    $alg = [Security.Cryptography.SHA256]::Create()
    try {
        $actual = [BitConverter]::ToString($alg.ComputeHash($embedded)).Replace('-', '')
        if ($actual -cne $checksum.ReadToEnd()) { throw "Worker hash mismatch in $mode" }
    } finally { $embedded.Dispose(); $checksum.Dispose(); $alg.Dispose() }
    $workerPath = Join-Path $workRoot "$mode-worker.exe"
    if ((Get-FileHash -LiteralPath $workerPath -Algorithm SHA256).Hash -cne $actual) { throw 'Worker differs from resource' }
    $worker = [Reflection.Assembly]::LoadFile($workerPath)
    $reader = $worker.GetType('Mo2RevampedSetup.InstallerBackend').GetMethod('WorkerResourceStream',[Reflection.BindingFlags]'Static,NonPublic')
    foreach ($leaf in 'payload.zip','eldenring-payload.zip') {
        $name = "Mo2RevampedSetup.$leaf"
        $s = $reader.Invoke($null, @($name))
        if ($mode -ne 'setup') {
            if ($null -ne $s) { throw 'Uninstall worker opened installation data' }
            continue
        }
        try {
            if ($s.Position -ne 0 -or $s.Length -ne "fixture-$leaf".Length) { throw "Incorrect stream for $leaf" }
        } finally { $s.Dispose() }
        $path = Join-Path $workRoot $leaf
        [IO.File]::WriteAllText($path, 'changed test fixture')
        $rejected = $false
        try { $reader.Invoke($null,@($name)).Dispose() }
        catch { $rejected = $_.Exception.GetBaseException() -is [IO.InvalidDataException] }
        if (!$rejected) { throw "Expected checksum failure for $leaf" }
        [IO.File]::WriteAllText($path, "fixture-$leaf")
    }
    Write-Output "PASS $mode"
}
