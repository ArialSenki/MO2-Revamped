# Build-UpstreamPlugins.ps1: its -WriteAbiReference mode run whole over a copy of the script in a
# temporary tree (so what it writes lands there, not in source\upstream\abi), and the functions that
# read dumpbin's output and run a command in the developer shell, with stand-ins for dumpbin,
# vswhere and the Visual Studio files. The build itself (cmake, msbuild, nmake, sip, the ABI checks
# of the install tree) is marked cov-exclude in the script: it builds MO2's whole upstream.
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    $script:original = Join-Path $script:InstallerDir 'Build-UpstreamPlugins.ps1'
    $script:root = New-TestFolder 'upstreamplugins'
    $script:fake = New-FakeToolSource $script:root

    # a tree shaped like the repository: <tree>\source\revamped\installer\<script>, <tree>\source\upstream\shipped-files.txt
    function New-Tree {
        param([string]$Name, [string[]]$Shipped)
        # one tree at a fixed place (its script is instrumented): what an earlier test left in it goes
        $tree = Get-UpstreamTree
        foreach ($leftover in 'source\upstream', 'vs', 'programs-x86') { Remove-Item -LiteralPath (Join-Path $tree $leftover) -Recurse -Force -ErrorAction SilentlyContinue }
        Write-TestFile (Join-Path $tree 'source\upstream\shipped-files.txt') (($Shipped -join "`r`n") + "`r`n")
        return $tree
    }

    # Visual Studio: vswhere, VsDevCmd.bat and dumpbin where the script looks for them; dumpbin answers from $Dumpbin
    function New-VisualStudio {
        param([string]$Tree, [string[]]$Dumpbin = @(), [switch]$NoVswhere, [switch]$NoDumpbin, [switch]$NoVsRoot)
        $vs = Join-Path $Tree 'vs'
        $programs = Join-Path $Tree 'programs-x86'
        foreach ($leftover in $vs, $programs) { Remove-Item -LiteralPath $leftover -Recurse -Force -ErrorAction SilentlyContinue }
        if (-not $NoVswhere) { New-FakeTool $script:fake (Join-Path $programs 'Microsoft Visual Studio\Installer\vswhere.exe') @($(if ($NoVsRoot) { "*`t" } else { "*`t$vs" })) }
        Write-TestFile (Join-Path $vs 'Common7\Tools\VsDevCmd.bat') "@echo off`r`n"
        Write-TestFile (Join-Path $vs 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt') "14.99.12345`r`n"
        $dumpbinPath = Join-Path $vs 'VC\Tools\MSVC\14.99.12345\bin\Hostx64\x64\dumpbin.exe'
        if (-not $NoDumpbin) { New-FakeTool $script:fake $dumpbinPath $Dumpbin }
        return @{ Programs = $programs; Dumpbin = $dumpbinPath; VsDevCmd = (Join-Path $vs 'Common7\Tools\VsDevCmd.bat') }
    }

    function Invoke-WithPrograms {
        param([string]$Programs, [scriptblock]$Do)
        $saved = ${env:ProgramFiles(x86)}
        ${env:ProgramFiles(x86)} = $Programs
        try { & $Do } finally { ${env:ProgramFiles(x86)} = $saved }
    }

    $script:exports = '          1    0 00001010 ?ModifiedSymbol@@YAXXZ\n          2    1 00001020 AnotherSymbol\n          3    2 00001030 AnotherSymbol'
    $script:abiDumpbin = @(
        "/exports uibase.dll`t$script:exports",
        "/dependents uibase.dll`t    KERNEL32.dll\n    Qt6Core.dll\n    Qt6Core.dll",
        "/exports usvfs_x64.dll`t          1    0 00002000 usvfsInit",
        "/dependents usvfs_x64.dll`t    KERNEL32.dll\n    helper.exe",
        "/exports thing.pyd`t          1    0 00003000 PyInit_thing",
        "/dependents thing.pyd`t    python312.dll",
        "/dependents libloot.dll`t    KERNEL32.dll"
    )
    $script:shipped = @(
        '# the files the release takes', '',
        'native uibase.dll', 'native usvfs_x64.dll', 'native plugins/thing.pyd', 'native loot/lootcli.exe',
        'dotnet plugins/installer_fomod_csharp/dotnet/Lib.dll', 'dotnet plugins/installer_omod/dotnet/Omod.dll', 'dotnet other/Plain.dll',
        'file plugins/plugin_python/libs/PyQt6/__init__.py', 'shim plugins/installer_dotnet_shim.dll'
    )
    # a reference tree (2.5.2's files, where Get-ReferencePath looks for them)
    function New-Reference {
        param([string]$Name, [switch]$MissingNative, [switch]$MissingDotNet)
        $reference = Join-Path $script:root $Name
        foreach ($file in 'uibase.dll', 'usvfs_x64.dll', 'plugins\thing.pyd', 'loot\lootcli.exe') { Write-TestFile (Join-Path $reference $file) 'binary' }
        Add-Content -LiteralPath (Join-Path $reference 'uibase.dll') 'com.tannin.ModOrganizer.IPluginGame/2.0 com.tannin.ModOrganizer.IPlugin/2.0 com.tannin.ModOrganizer.IPlugin/2.0'
        Write-TestFile (Join-Path $reference 'plugins\Lib.dll') 'a library'
        Write-TestFile (Join-Path $reference 'plugins\installer_omod\Omod.dll') 'another library'
        Write-TestFile (Join-Path $reference 'other\Plain.dll') 'plain'
        if ($MissingNative) { Remove-Item (Join-Path $reference 'plugins\thing.pyd') }
        if ($MissingDotNet) { Remove-Item (Join-Path $reference 'plugins\Lib.dll') }
        return $reference
    }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Build-UpstreamPlugins.ps1 -WriteAbiReference' {
    It 'writes the exports, the binaries'' dependencies, interfaces and exports, and the hashes of the .NET libraries' {
        $tree = New-Tree 'write' $script:shipped
        $vs = New-VisualStudio $tree $script:abiDumpbin
        $reference = New-Reference 'ref-ok'
        $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
        $output = Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $reference 6>&1 | ForEach-Object { "$_" } }
        $abi = Join-Path $tree 'source\upstream\abi'
        $output | Should -Contain "ABI reference written to $abi from $reference"

        # the exports, once each, in the order sorted case-sensitively
        [IO.File]::ReadAllLines((Join-Path $abi 'uibase-exports.txt')) | Should -Be @('?ModifiedSymbol@@YAXXZ', 'AnotherSymbol')
        $records = Get-Content -LiteralPath (Join-Path $abi 'binaries.json') -Raw | ConvertFrom-Json
        $records.'uibase.dll'.dependents | Should -Be @('kernel32.dll', 'qt6core.dll')
        $records.'uibase.dll'.interfaces | Should -Be @('com.tannin.ModOrganizer.IPlugin/2.0', 'com.tannin.ModOrganizer.IPluginGame/2.0')
        $records.'usvfs_x64.dll'.exports | Should -Be @('usvfsInit')
        $records.'usvfs_x64.dll'.dependents | Should -Be @('helper.exe', 'kernel32.dll')
        $records.'plugins/thing.pyd'.exports | Should -Be @('PyInit_thing')
        # only the called-by-name files have exports
        $records.'loot/lootcli.exe'.PSObject.Properties.Name | Should -Not -Contain 'exports'
        $hashes = [IO.File]::ReadAllLines((Join-Path $abi 'dotnet-sha256.txt'))
        $hashes.Count | Should -Be 3
        $expected = (Get-FileHash -LiteralPath (Join-Path $reference 'plugins\Lib.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
        $hashes[0] | Should -Be "$expected  plugins/installer_fomod_csharp/dotnet/Lib.dll"
        $hashes[1] | Should -Match '  plugins/installer_omod/dotnet/Omod\.dll$'
        # no byte order mark
        ([IO.File]::ReadAllBytes((Join-Path $abi 'binaries.json'))[0]) | Should -Be ([byte][char]'{')
    }

    It 'reads its own list: a kind it does not know, or no native or no .NET files, is refused' {
        foreach ($case in @(
            @{ Name = 'badkind'; Lines = @('native a.dll', 'dotnet b.dll', 'mystery c.dll') },
            @{ Name = 'nonative'; Lines = @('dotnet b.dll') },
            @{ Name = 'nodotnet'; Lines = @('native a.dll') })) {
            $tree = New-Tree $case.Name $case.Lines
            $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
            { & $copy -WriteAbiReference $script:root } | Should -Throw '*lists no native or no dotnet files, or an unknown kind*'
        }
    }

    It 'needs vswhere, a Visual Studio with the C++ tools, and its dumpbin' {
        $tree = New-Tree 'novs' $script:shipped
        $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
        $vs = New-VisualStudio $tree -NoVswhere
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $script:root } } | Should -Throw '*vswhere.exe was not found*'
        $vs = New-VisualStudio $tree -NoVsRoot
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $script:root } } | Should -Throw '*No Visual Studio with the C++ x64 tools was found*'
        $vs = New-VisualStudio $tree -NoDumpbin
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $script:root } } | Should -Throw '*Visual Studio tool was not found*dumpbin.exe*'
    }

    It 'refuses a reference with a missing binary or .NET library, or one that exports nothing' {
        $tree = New-Tree 'badref' $script:shipped
        $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
        $vs = New-VisualStudio $tree $script:abiDumpbin
        $missingNative = New-Reference 'ref-nonative' -MissingNative
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $missingNative } } | Should -Throw '*Reference binary was not found*'
        $missingDotNet = New-Reference 'ref-nodotnet' -MissingDotNet
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference $missingDotNet } } | Should -Throw '*Reference file was not found*'
        # nothing was written by the failed runs
        @(Get-ChildItem -LiteralPath (Join-Path $tree 'source\upstream\abi') -Force -ErrorAction SilentlyContinue).Count | Should -Be 0

        $silent = New-VisualStudio $tree @("/dependents uibase.dll`t    KERNEL32.dll")
        { Invoke-WithPrograms $silent.Programs { & $copy -WriteAbiReference (New-Reference 'ref-silent') } } | Should -Throw '*uibase.dll in*exports nothing*'
        $noPyd = New-VisualStudio $tree @("/exports uibase.dll`t$script:exports", "/exports usvfs_x64.dll`t          1    0 00002000 usvfsInit")
        { Invoke-WithPrograms $noPyd.Programs { & $copy -WriteAbiReference (New-Reference 'ref-nopyd') } } | Should -Throw '*thing.pyd in*exports nothing*'
    }

    It 'stops when dumpbin fails' {
        $tree = New-Tree 'dumpbinfails' $script:shipped
        $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
        $vs = New-VisualStudio $tree @("exit`t1")
        { Invoke-WithPrograms $vs.Programs { & $copy -WriteAbiReference (New-Reference 'ref-fails') } } | Should -Throw '*dumpbin /exports failed*'
    }

    It 'will not build into the repository' {
        $tree = New-Tree 'inrepo' $script:shipped
        $copy = Join-Path $tree 'source\revamped\installer\Build-UpstreamPlugins.ps1'
        $vs = New-VisualStudio $tree $script:abiDumpbin
        $inside = Join-Path $tree 'source\build-output'
        { Invoke-WithPrograms $vs.Programs { & $copy -OutputDirectory $inside -ThirdPartyDirectory $script:root -QtDirectory $script:root -PythonDirectory $script:root } } |
            Should -Throw '*The output directory must be outside the repository*'
    }
}

Describe 'Build-UpstreamPlugins.ps1 functions' {
    BeforeAll {
        $tree = New-Tree 'functions' $script:shipped
        $script:vs = New-VisualStudio $tree @(
            "/imports a.dll`t    Dump of file a.dll\n\n    File Type: DLL\n\n  Section contains the following imports:\n\n    KERNEL32.dll\n              1000 Import Address Table\n              2000 CreateFileW\n\n    uibase.dll\n              3000 Import Address Table\n         2A  ?Used@@YAXXZ\n         2B  Another\n\n    USER32.dll\n         2C  NotUibase\n\n  Summary\n\n        1000 .data\n    uibase.dll\n         2D  AfterSummary",
            "/dependents b.dll`t    KERNEL32.dll\n    Qt6Core.DLL\n    tool.exe\n    notadll.txt"
        )
        $script:outputRoot = Join-Path $script:root 'vs-output'
        New-Item -ItemType Directory -Force -Path $script:outputRoot | Out-Null
        $script:dumpbin = $script:vs.Dumpbin
        $script:vsDevCmd = $script:vs.VsDevCmd
        . (Get-FunctionFile $script:original)
    }

    It 'reads the symbols a binary imports from uibase.dll, only until the summary' {
        Get-UibaseImports 'C:\any\a.dll' | Should -Be @('?Used@@YAXXZ', 'Another')
    }

    It 'reads the DLLs a binary depends on, lowercased and once each' {
        Get-Dependents 'C:\any\b.dll' | Should -Be @('kernel32.dll', 'qt6core.dll', 'tool.exe')
        Get-Exports 'C:\any\none.dll' | Should -BeNullOrEmpty
    }

    It 'finds the plugin interface ids in the bytes of a binary, as ASCII and as UTF-16' {
        $file = Join-Path $script:root 'ids.bin'
        $bytes = [Text.Encoding]::ASCII.GetBytes('x com.tannin.ModOrganizer.IPluginTool/1.0 y ') + [Text.Encoding]::Unicode.GetBytes('com.tannin.ModOrganizer.IPluginDiagnose/2.1.3 ')
        [IO.File]::WriteAllBytes($file, $bytes)
        Get-InterfaceIds $file | Should -Be @('com.tannin.ModOrganizer.IPluginDiagnose/2.1.3', 'com.tannin.ModOrganizer.IPluginTool/1.0')
    }

    It 'maps the .NET installers'' folders to where 2.5.2 had them, and leaves the rest' {
        Get-ReferencePath 'plugins\installer_fomod_csharp\dotnet\Lib.dll' | Should -Be 'plugins\Lib.dll'
        Get-ReferencePath 'plugins\installer_omod\dotnet\Omod.dll' | Should -Be 'plugins\installer_omod\Omod.dll'
        Get-ReferencePath 'plugins\other.dll' | Should -Be 'plugins\other.dll'
    }

    It 'gives CMake forward slashes' {
        ConvertTo-CMakePath 'C:\a b\c' | Should -Be 'C:/a b/c'
    }

    It 'runs a command in the developer shell and reports its failure' {
        $marker = Join-Path $script:outputRoot 'ran.txt'
        Invoke-InVsShell -CommandLine "echo hello > `"$marker`"" -Setup @('set X=1')
        (Get-Content -LiteralPath $marker -Raw).Trim() | Should -Be 'hello'
        Get-Content -LiteralPath (Join-Path $script:outputRoot 'vs-step.cmd') -Raw | Should -Match 'call ".*VsDevCmd\.bat" -no_logo -arch=amd64 -host_arch=amd64'
        { Invoke-InVsShell -CommandLine 'exit /b 7' -Arch 'x86' } | Should -Throw '*Command failed (7): exit /b 7*'
    }
}
