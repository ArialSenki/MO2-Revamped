# Helpers of the Pester tests of the build and publish scripts (revamped\installer\*.ps1).
# Dot-sourced by every *.Tests.ps1 and by Invoke-PowerShellTests.ps1.
#
# The scripts build and publish a release, so none of them is ever run as it is: the ones that
# only copy files and call external tools (Copy-QtRuntime, Build-PythonRuntimeOverlay,
# Check-Upstream) run whole over temporary folders with stand-ins for the tools and the network;
# Build-Release.ps1, whose top level is the build itself, is read with the PowerShell parser and
# only its functions are defined (Import-ScriptFunctions), at their own line numbers.

$script:HarnessRoot = $PSScriptRoot
$script:InstallerDir = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..\installer')).Path
$script:Csc = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"

# the functions of a script, and nothing else, in a file with the same line numbers (the other
# lines are blank): dot-sourcing it defines them, and the coverage of its lines is the original's.
# Returns the path of that file.
function Export-ScriptFunctions {
    param([string]$ScriptPath, [string]$OutFolder)
    $tokens = $null; $errors = $null
    $ast = [System.Management.Automation.Language.Parser]::ParseFile($ScriptPath, [ref]$tokens, [ref]$errors)
    if ($errors.Count) { throw "$ScriptPath does not parse: $($errors[0].Message)" }
    $lines = [IO.File]::ReadAllLines($ScriptPath)
    $out = New-Object string[] $lines.Length
    for ($i = 0; $i -lt $out.Length; $i++) { $out[$i] = '' }
    $functions = $ast.FindAll({ param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $false)
    foreach ($function in $functions) {
        for ($n = $function.Extent.StartLineNumber; $n -le $function.Extent.EndLineNumber; $n++) { $out[$n - 1] = $lines[$n - 1] }
    }
    New-Item -ItemType Directory -Force -Path $OutFolder | Out-Null
    $target = Join-Path $OutFolder ([IO.Path]::GetFileName($ScriptPath))
    [IO.File]::WriteAllLines($target, $out, [Text.UTF8Encoding]::new($false))
    return $target
}

# the tests' temp folder: Invoke-PowerShellTests.ps1 sets it (and makes the files whose coverage is measured
# before Pester starts: Pester instruments the files it is given at the start)
function Get-TestBase {
    if ($env:MO2R_PS_TEST_TEMP) { $base = $env:MO2R_PS_TEST_TEMP } else { $base = Join-Path ([IO.Path]::GetTempPath()) 'mo2r-ps-tests' }
    New-Item -ItemType Directory -Force -Path $base | Out-Null
    return $base
}

# the functions of a script of revamped\installer, in a file at a fixed place (see Export-ScriptFunctions)
function Get-FunctionFile {
    param([string]$ScriptPath)
    $target = Join-Path (Join-Path (Get-TestBase) 'fn') ([IO.Path]::GetFileName($ScriptPath))
    if (-not (Test-Path -LiteralPath $target)) { Export-ScriptFunctions $ScriptPath (Split-Path $target) | Out-Null }
    return $target
}

# a copy of Build-UpstreamPlugins.ps1 in a tree shaped like the repository, at a fixed place: the script finds
# source\upstream relative to itself, so what a test makes there is all it sees (-WriteAbiReference writes in it)
function Get-UpstreamTree {
    $tree = Join-Path (Get-TestBase) 'upstream-tree'
    $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
    if (-not (Test-Path -LiteralPath $copy)) {
        New-Item -ItemType Directory -Force -Path (Split-Path $copy) | Out-Null
        Copy-Item -LiteralPath (Join-Path $script:InstallerDir 'Build-UpstreamPlugins.ps1') -Destination $copy
    }
    return $tree
}

# a new empty folder under the tests' temp folder
function New-TestFolder {
    param([string]$Name)
    $base = Get-TestBase
    $folder = Join-Path $base ('mo2r-ps-' + $PID + '-' + $Name + '-' + [guid]::NewGuid().ToString('N').Substring(0, 6))
    New-Item -ItemType Directory -Force -Path $folder | Out-Null
    return $folder
}

# writes a file (and its folders); text as UTF-8 without BOM
function Write-TestFile {
    param([string]$Path, [string]$Text = 'x')
    New-Item -ItemType Directory -Force -Path (Split-Path $Path) | Out-Null
    [IO.File]::WriteAllText($Path, $Text, [Text.UTF8Encoding]::new($false))
}

# a stand-in for an external tool: logs its arguments to <exe>.calls, answers what <exe>.cfg says
# (a line "exit<TAB>3" for the exit code, "<switch> <file name><TAB>text" for the output of a
# call, "*<TAB>text" for any other, "exit:<switch> <file name><TAB>3" for the exit code of one call) and exits 0
$script:FakeToolSource = @'
using System;
using System.Collections.Generic;
using System.IO;
class FakeTool {
    static int Main(string[] a) {
        string exe = System.Reflection.Assembly.GetExecutingAssembly().Location;
        var map = new Dictionary<string, string>();
        int code = 0;
        if (File.Exists(exe + ".cfg")) {
            foreach (string line in File.ReadAllLines(exe + ".cfg")) {
                int tab = line.IndexOf('\t');
                if (tab < 0) continue;
                string key = line.Substring(0, tab), value = line.Substring(tab + 1);
                // Paths returned by vswhere and searched by lrelease can contain
                // a literal backslash and n, for example C:\native\tools.
                bool absolute = value.StartsWith(@"\\") ||
                    (value.Length >= 3 && value[1] == ':' && value[2] == '\\');
                if (!absolute) value = value.Replace("\\n", "\n");
                if (key == "exit") code = int.Parse(value); else map[key] = value;
            }
        }
        File.AppendAllText(exe + ".calls", string.Join(" ", a) + " | PYTHONHOME=" + Environment.GetEnvironmentVariable("PYTHONHOME") + " PYTHONPATH=" + Environment.GetEnvironmentVariable("PYTHONPATH") + "\n");
        string third = a.Length >= 3 ? a[2].Substring(a[2].LastIndexOfAny(new char[] { (char)92, '/' }) + 1) : "";
        string find = a.Length >= 3 ? a[1] + " " + third : (a.Length > 0 ? a[a.Length - 1] : "");
        string text;
        if (map.TryGetValue("require-first-path", out text) &&
            !string.Equals((Environment.GetEnvironmentVariable("PATH") ?? "").Split(';')[0], text, StringComparison.OrdinalIgnoreCase))
            return 19;
        // "write-after<TAB>-qm": creates the file named by the argument after that one (lrelease, csc)
        if (map.TryGetValue("write-after", out text)) {
            int at = Array.IndexOf(a, text);
            if (at >= 0 && at + 1 < a.Length) File.WriteAllText(a[at + 1], "made");
        }
        // "write-out<TAB>1": creates the file of an /out: argument (csc)
        if (map.ContainsKey("write-out")) foreach (string arg in a) if (arg.StartsWith("/out:")) File.WriteAllText(arg.Substring(5), "made");
        if (map.TryGetValue("exit:" + find, out text)) code = int.Parse(text);
        if (map.TryGetValue(find, out text) || map.TryGetValue("*", out text)) Console.Out.Write(text + "\n");
        return code;
    }
}
'@

# compiles C# with the .NET Framework's csc (nothing else on the machine is touched)
function Invoke-TestCsc {
    param([string[]]$Arguments)
    $output = & $script:Csc /nologo @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) { throw "csc failed: $output" }
}

function New-FakeToolSource {
    param([string]$Folder)
    $source = Join-Path $Folder 'FakeTool.cs'
    [IO.File]::WriteAllText($source, $script:FakeToolSource, [Text.Encoding]::ASCII)
    $built = Join-Path $Folder 'FakeTool.exe'
    Invoke-TestCsc @('/target:exe', "/out:$built", $source)
    return $built
}

# a copy of the stand-in under another name, with its answers
function New-FakeTool {
    param([string]$Built, [string]$Path, [string[]]$Config = @())
    New-Item -ItemType Directory -Force -Path (Split-Path $Path) | Out-Null
    Copy-Item -LiteralPath $Built -Destination $Path -Force
    Remove-Item -LiteralPath "$Path.cfg" -ErrorAction SilentlyContinue
    if ($Config.Count) { [IO.File]::WriteAllLines("$Path.cfg", $Config, [Text.Encoding]::ASCII) }
    Remove-Item -LiteralPath "$Path.calls" -ErrorAction SilentlyContinue
}

function Get-FakeToolCalls {
    param([string]$Path)
    if (Test-Path -LiteralPath "$Path.calls") { return , @(Get-Content -LiteralPath "$Path.calls") }
    return , @()
}

# a DLL (a .NET library) that only carries a version, for the checks that read file versions
function New-VersionedDll {
    param([string]$Path, [string]$FileVersion, [string]$ProductVersion = $FileVersion)
    New-Item -ItemType Directory -Force -Path (Split-Path $Path) | Out-Null
    $source = [IO.Path]::ChangeExtension($Path, '.cs')
    [IO.File]::WriteAllText($source, "using System.Reflection;`n[assembly: AssemblyFileVersion(`"$FileVersion`")]`n[assembly: AssemblyInformationalVersion(`"$ProductVersion`")]`n", [Text.Encoding]::ASCII)
    Invoke-TestCsc @('/target:library', "/out:$Path", $source)
    Remove-Item -LiteralPath $source
}
