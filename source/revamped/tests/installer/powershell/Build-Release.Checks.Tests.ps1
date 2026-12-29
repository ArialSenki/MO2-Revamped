# Build-Release.ps1, the functions that check what is staged, make the payload archives and run the external
# tools (csc, python, cmd, git): defined from the parsed script (its top level, the build itself, is never run)
# and run over temporary folders, with stand-ins for csc and python.
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $script:original = Join-Path $script:InstallerDir 'Build-Release.ps1'
    $script:root = New-TestFolder 'checks'
    $script:fake = New-FakeToolSource $script:root
    . (Get-FunctionFile $script:original)
    $script:repoRoot = Join-Path $script:root 'repo'
    $script:version = '9.9.9'

    function New-Stage { param([string]$Name) $path = Join-Path $script:root $Name; New-Item -ItemType Directory -Force -Path $path | Out-Null; return $path }
    function Get-Files { param([string]$Folder) @(Get-ChildItem -LiteralPath $Folder -File -Recurse -Force | ForEach-Object { $_.FullName.Substring($Folder.Length).TrimStart('\') } | Sort-Object) }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Test-FileContainsPathNeedle and Test-NoLocalBuildPaths' {
    BeforeAll {
        $script:needleDir = New-Stage 'needle'
        [IO.File]::WriteAllBytes((Join-Path $script:needleDir 'ascii.bin'), [Text.Encoding]::ASCII.GetBytes('padding C:\Users\Someone\Repo\file.cpp padding'))
        [IO.File]::WriteAllBytes((Join-Path $script:needleDir 'wide.bin'), [Text.Encoding]::Unicode.GetBytes('padding C:\Users\Someone\Repo\file.cpp padding'))
        [IO.File]::WriteAllBytes((Join-Path $script:needleDir 'clean.bin'), [Text.Encoding]::ASCII.GetBytes('nothing of this machine'))
    }
    It 'finds a path, in any case, as ASCII or UTF-16' {
        Test-FileContainsPathNeedle -Path (Join-Path $script:needleDir 'ascii.bin') -Needles @('c:\users\SOMEONE') | Should -BeTrue
        Test-FileContainsPathNeedle -Path (Join-Path $script:needleDir 'wide.bin') -Needles @('', 'c:\users\someone\repo') | Should -BeTrue
        Test-FileContainsPathNeedle -Path (Join-Path $script:needleDir 'clean.bin') -Needles @('c:\users\someone') | Should -BeFalse
        Test-FileContainsPathNeedle -Path (Join-Path $script:needleDir 'ascii.bin') -Needles @('', $null) | Should -BeFalse
    }
    It 'finds a path split across two reads' {
        $text = ('a' * 40) + 'C:\Needle\Path' + ('b' * 40)
        $file = Join-Path $script:needleDir 'chunks.bin'
        [IO.File]::WriteAllBytes($file, [Text.Encoding]::ASCII.GetBytes($text))
        Test-FileContainsPathNeedle -Path $file -Needles @('c:\needle\path') -ChunkSize 47 | Should -BeTrue
        Test-FileContainsPathNeedle -Path $file -Needles @('c:\needle\other') -ChunkSize 47 | Should -BeFalse
    }
    It 'does not infer a checkout from words split at read boundaries' {
        $file = Join-Path $script:needleDir 'words.bin'
        foreach ($word in 'reported', 'preposition', 'myrepo', 'repoManager') {
            foreach ($offset in 0..12) {
                [IO.File]::WriteAllText($file, (' ' * $offset) + $word + ' ', [Text.Encoding]::ASCII)
                Test-FileContainsPathNeedle -Path $file -Needles @('D:\work\repo') -CheckoutName 'repo' -ChunkSize 5 | Should -BeFalse
            }
        }
        foreach ($value in 'repo', 'prefix repo', 'repo suffix', 'X\repo', 'X/repo/', 'src/RePo/file') {
            [IO.File]::WriteAllText($file, $value, [Text.Encoding]::ASCII)
            Test-FileContainsPathNeedle -Path $file -Needles @('D:\work\repo') -CheckoutName 'repo' -ChunkSize 3 | Should -BeTrue
        }
    }
    It 'keeps partial paths but accepts ordinary words in <Name>' -ForEach @(
        @{ Name='ASCII'; Wide=$false; Offset=0; Large=$false }
        @{ Name='UTF-16LE'; Wide=$true; Offset=0; Large=$false }
        @{ Name='unaligned UTF-16LE'; Wide=$true; Offset=1; Large=$false }
        @{ Name='large ASCII'; Wide=$false; Offset=0; Large=$true }
        @{ Name='large UTF-16LE'; Wide=$true; Offset=0; Large=$true }
        @{ Name='large unaligned UTF-16LE'; Wide=$true; Offset=1; Large=$true }
    ) {
        $old = $script:repoRoot
        try {
            $script:repoRoot = 'D:\Work\repo'
            $stage = New-Stage 'checkout-token'
            $file = Join-Path $stage 'payload.bin'
            $encoding = if ($Wide) { [Text.Encoding]::Unicode } else { [Text.Encoding]::ASCII }
            foreach ($value in 'reported self-reported myrepo repository', 'RePo\source', 'rEpO/src', 'folder/repo', 'D:/Work/Repo/app.cpp') {
                $stream = [IO.File]::Create($file)
                try {
                    if ($Large) {
                        $stream.SetLength(4194400)
                        # The first four characters end at the read boundary.
                        $stream.Position = 4194304 - $encoding.GetByteCount('repo') + $Offset
                    } else { $stream.Position = $Offset }
                    $bytes = $encoding.GetBytes($value)
                    $stream.Write($bytes, 0, $bytes.Length)
                } finally { $stream.Dispose() }
                if ($value.StartsWith('reported')) {
                    Test-NoLocalBuildPaths -StagePaths @($stage)
                } else {
                    { Test-NoLocalBuildPaths -StagePaths @($stage) } | Should -Throw "*local build path in 'payload.bin'*"
                }
            }
        } finally { $script:repoRoot = $old }
    }
    It 'refuses a payload with this computer''s paths in it, small or large, and takes a clean one' {
        $saved = $env:USERPROFILE
        $env:USERPROFILE = 'C:\Users\Someone'
        try {
            $script:repoRoot = 'D:\Work\SomeRepo'
            $clean = New-Stage 'stage-clean'
            Write-TestFile (Join-Path $clean 'a.txt') 'MO2-Revamped.ini and ModOrganizer'
            Test-NoLocalBuildPaths -StagePaths @($clean)

            $small = New-Stage 'stage-small'
            Write-TestFile (Join-Path $small 'bin\a.dll') 'built in C:/Users/Someone/x'
            { Test-NoLocalBuildPaths -StagePaths @($small) } | Should -Throw "*contains a local build path in 'bin\a.dll'*"

            $large = New-Stage 'stage-large'
            $stream = [IO.File]::Create((Join-Path $large 'big.bin'))
            try { $stream.SetLength(4194304 + 100); $stream.Position = 4194304; $bytes = [Text.Encoding]::ASCII.GetBytes('D:\Work\SomeRepo\x'); $stream.Write($bytes, 0, $bytes.Length) } finally { $stream.Dispose() }
            { Test-NoLocalBuildPaths -StagePaths @($large) } | Should -Throw "*local build path in 'big.bin'*"

            # a checkout named after the product does not match the product's own file names
            $script:repoRoot = 'D:\Work\MO2-Revamped'
            $product = New-Stage 'stage-product'
            Write-TestFile (Join-Path $product 'MO2-Revamped.ini') '[Settings]'
            Test-NoLocalBuildPaths -StagePaths @($product)
            # without USERPROFILE and with a repository folder that has no name there is nothing to look for
            $env:USERPROFILE = ''
            $script:repoRoot = ''
            Test-NoLocalBuildPaths -StagePaths @($small)
        } finally {
            $env:USERPROFILE = $saved
            $script:repoRoot = Join-Path $script:root 'repo'
        }
    }
}

Describe 'the Elden Ring only payload' {
    BeforeAll {
        $script:required = @(
            'eldenring_mo2_native_profile_tool.py', 'eldenring_mo2_save_isolation.py', 'eldenring_mo2_startup_tool.py', 'eldenring_mo2_archive_installer\installer.py',
            'eldenring_mo2_tools\save_isolation.py', 'eldenring_mo2_tools\native_profile_tool.py', 'eldenring_mo2_tools\startup_tool.py', 'eldenring_mo2_tools\stub.py',
            'eldenring_mo2_reforged_ui.py', 'eldenring_mo2_tools\reforged_ui_tool.py', 'basic_games\games\eldenring\reforged_ui.py',
            'basic_games\games\game_eldenring_mo2.py', 'basic_games\games\eldenring\common.py', 'basic_games\games\eldenring\recovery_probe.py',
            'data\revamped_fluent.py', 'installer_wizard\dialog.py', 'mo2_revamped_tester\__init__.py',
            'basic_games\games\eldenring_mo2_bridge.dll', 'basic_games\games\eldenring_mo2_me3_compat.dll',
            'plugin_python\plugin_python.dll', 'installer_fomod_csharp.dll', 'installer_fomod_csharp\dotnet\installer_fomod_csharp.dll',
            'plugin_python\dlls\python312.dll', 'plugin_python\libs\pythoncore.zip', 'plugin_python\libs\_ssl.pyd', 'plugin_python\libs\_hashlib.pyd',
            'plugin_python\libs\_sqlite3.pyd', 'plugin_python\libs\sqlite3.dll')
        $script:extra = @('DDSPreview.py', 'inibakery.dll', 'data\DDS\a.dds', 'basic_games\games\__init__.py', 'basic_games\games\eldenring\other.py', 'basic_games\lib\x.py')
        $script:extra += 'installer_wizard\ui\other.py'
        $script:notCopied = @('unrelated.py', 'other_plugin\a.py', 'basic_games\games\game_skyrim.py', 'basic_games\games\skyrim\a.py', 'basic_games\games\eldenring\data.json', 'data\other.json', 'data\settings.json',
            'installer_omod\installer_omod.dll', 'basic_games\lib\psutil\tests\t.py', 'plugin_python\__pycache__\x.pyc')
        $script:notCopied += @(
            'basic_games\games\quarantine\game_masseffectlegendary.py', 'data\pyCfgDialog.py',
            'installer_wizard\ui\__init__.py', 'installer_wizard\ui\wizardinstallercomplete.py',
            'installer_wizard\ui\wizardinstallerdialog.py', 'installer_wizard\ui\wizardinstallererror.py',
            'installer_wizard\ui\wizardinstallerpage.py', 'installer_wizard\ui\wizardinstallerrequires.py',
            'installer_wizard\ui\__pycache__\wizardinstallerpage.cpython-312.opt-2.pyc'
        )
        $script:completeStage = New-Stage 'complete'
        foreach ($file in $script:required + $script:extra + $script:notCopied) { Write-TestFile (Join-Path $script:completeStage "plugins\$file") $file }
    }
    It 'copies only what the Elden Ring payload lists, and checks that what must be there is' {
        $isolated = New-Stage 'isolated'
        Copy-EldenRingPlugins -SourceRoot $script:completeStage -DestinationRoot $isolated
        $copied = Get-Files (Join-Path $isolated 'plugins')
        foreach ($file in $script:required + $script:extra) { $copied | Should -Contain $file }
        foreach ($file in $script:notCopied) { $copied | Should -Not -Contain $file }
    }
    It 'refuses a payload without a required plugin file' {
        $missing = New-Stage 'complete-missing'
        Copy-Item -Path (Join-Path $script:completeStage '*') -Destination $missing -Recurse
        Remove-Item (Join-Path $missing 'plugins\eldenring_mo2_tools\stub.py')
        { Copy-EldenRingPlugins -SourceRoot $missing -DestinationRoot (New-Stage 'isolated-missing') } | Should -Throw '*is missing a required plugin file: eldenring_mo2_tools\stub.py*'
    }
}

Describe 'Test-IsolatedCoreParity' {
    BeforeEach {
        $script:complete = New-Stage ('par-c-' + [guid]::NewGuid().ToString('N').Substring(0, 5))
        $script:isolated = New-Stage ('par-i-' + [guid]::NewGuid().ToString('N').Substring(0, 5))
        foreach ($stage in $script:complete, $script:isolated) {
            Write-TestFile (Join-Path $stage 'ModOrganizer.exe') 'exe'
            Write-TestFile (Join-Path $stage 'dlls\a.dll') 'dll'
            Write-TestFile (Join-Path $stage 'plugins\keep.py') 'keep'
        }
        Write-TestFile (Join-Path $script:complete 'plugins\only_complete.py') 'x'
        Write-TestFile (Join-Path $script:complete 'unins000.exe') 'general'
        Write-TestFile (Join-Path $script:isolated 'unins000.exe') 'eldenring'
    }
    It 'accepts stages with the same core and the isolated plugins as in Complete' {
        { Test-IsolatedCoreParity -CompleteStage $script:complete -IsolatedStage $script:isolated } | Should -Not -Throw
    }
    It 'refuses a different set of core files and a different core file' {
        Write-TestFile (Join-Path $script:isolated 'extra.txt') 'x'
        { Test-IsolatedCoreParity -CompleteStage $script:complete -IsolatedStage $script:isolated } | Should -Throw '*do not contain the same non-plugin core files*'
        Remove-Item (Join-Path $script:isolated 'extra.txt')
        Write-TestFile (Join-Path $script:isolated 'dlls\a.dll') 'changed'
        { Test-IsolatedCoreParity -CompleteStage $script:complete -IsolatedStage $script:isolated } | Should -Throw "*core payloads differ at 'dlls\a.dll'*"
    }
    It 'refuses an isolated plugin that Complete does not have or that differs' {
        Write-TestFile (Join-Path $script:isolated 'plugins\new.py') 'x'
        { Test-IsolatedCoreParity -CompleteStage $script:complete -IsolatedStage $script:isolated } | Should -Throw '*absent from Complete: plugins\new.py*'
        Remove-Item (Join-Path $script:isolated 'plugins\new.py')
        Write-TestFile (Join-Path $script:isolated 'plugins\keep.py') 'changed'
        { Test-IsolatedCoreParity -CompleteStage $script:complete -IsolatedStage $script:isolated } | Should -Throw "*plugin versions differ at 'plugins\keep.py'*"
    }
}

Describe 'the Python plugins as bytecode' {
    BeforeAll {
        function New-PythonCoreZip {
            param([string]$Stage, [byte[]]$FirstPycBytes = [byte[]](0xcb, 0x0d, 0x0d, 0x0a, 1, 2, 3), [switch]$NoPyc)
            $zip = Join-Path $Stage 'plugins\plugin_python\libs\pythoncore.zip'
            New-Item -ItemType Directory -Force -Path (Split-Path $zip) | Out-Null
            $stream = [IO.File]::Create($zip)
            $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
            try {
                $entry = $archive.CreateEntry($(if ($NoPyc) { 'readme.txt' } else { 'os.pyc' }))
                $out = $entry.Open(); try { $out.Write($FirstPycBytes, 0, $FirstPycBytes.Length) } finally { $out.Dispose() }
            } finally { $archive.Dispose(); $stream.Dispose() }
        }
        $script:PythonExecutable = Join-Path $script:root 'python\python.exe'
    }
    It 'tells compile_python_plugins.py the bytecode version the bundled interpreter reads' {
        New-FakeTool $script:fake $script:PythonExecutable
        $stage = New-Stage 'pyc-ok'
        New-PythonCoreZip $stage
        Compile-PythonPlugins -StageRoot $stage
        (Get-FakeToolCalls $script:PythonExecutable)[0] | Should -Match "^-I .*compile_python_plugins\.py $([regex]::Escape($stage)) cb0d0d0a "
    }
    It 'refuses a pythoncore.zip without bytecode or with a damaged one, and a failing compile' {
        $none = New-Stage 'pyc-none'
        New-PythonCoreZip $none -NoPyc
        { Compile-PythonPlugins -StageRoot $none } | Should -Throw '*has no .pyc to read the bundled bytecode version from*'
        $short = New-Stage 'pyc-short'
        New-PythonCoreZip $short -FirstPycBytes ([byte[]](1, 2))
        { Compile-PythonPlugins -StageRoot $short } | Should -Throw '*has a damaged .pyc*'
        New-FakeTool $script:fake $script:PythonExecutable @("exit`t1")
        $stage = New-Stage 'pyc-fails'
        New-PythonCoreZip $stage
        { Compile-PythonPlugins -StageRoot $stage } | Should -Throw '*Compiling the Python plugins in*failed*'
    }
    It 'writes the basic_games manifest through python and checks that it was written' {
        New-FakeTool $script:fake $script:PythonExecutable
        $stage = New-Stage 'manifest-ok'
        { Write-BasicGamesManifest -StageRoot $stage } | Should -Throw '*The basic_games manifest was not written*'
        Write-TestFile (Join-Path $stage 'plugins\basic_games\games\manifest.json') '{}'
        { Write-BasicGamesManifest -StageRoot $stage } | Should -Not -Throw
        New-FakeTool $script:fake $script:PythonExecutable @("exit`t2")
        { Write-BasicGamesManifest -StageRoot $stage } | Should -Throw '*Writing the basic_games manifest in*failed*'
    }
    It 'gives the isolated stage the compiled files of the plugins it has' {
        $complete = New-Stage 'compiled-c'
        $isolated = New-Stage 'compiled-i'
        Write-TestFile (Join-Path $complete 'plugins\sub\__pycache__\a.cpython-312.opt-2.pyc') 'compiled'
        Write-TestFile (Join-Path $isolated 'plugins\sub\a.py') 'a'
        Write-TestFile (Join-Path $isolated 'plugins\root.py') 'single-file plugins have none'
        Copy-CompiledPythonPlugins -SourceRoot $complete -DestinationRoot $isolated
        Get-Files $isolated | Should -Contain 'plugins\sub\__pycache__\a.cpython-312.opt-2.pyc'
        Write-TestFile (Join-Path $isolated 'plugins\sub\b.py') 'b'
        { Copy-CompiledPythonPlugins -SourceRoot $complete -DestinationRoot $isolated } | Should -Throw '*Complete stage has no compiled plugins\sub\b.py*'
    }
}

Describe 'the licenses' {
    BeforeAll {
        $r = $script:repoRoot
        Write-TestFile (Join-Path $r 'licenses\MIT.txt') 'mit'
        Write-TestFile (Join-Path $r 'licenses\Apache.txt') 'apache'
        Write-TestFile (Join-Path $r 'licenses\MO2-Revamped-THIRD-PARTY-NOTICES.txt') 'the older copy'
        Write-TestFile (Join-Path $r 'THIRD-PARTY-NOTICES.md') "Uses [MIT](licenses/MIT.txt) and [Apache](licenses/Apache.txt) and again [MIT](licenses/MIT.txt)."
    }
    It 'copies the repository''s licenses and the current notices, dropping the older text copy' {
        $stage = New-Stage 'licenses-ok'
        Copy-RevampedLicenses -DestinationRoot $stage
        Get-Files $stage | Should -Be @('licenses\Apache.txt', 'licenses\MIT.txt', 'licenses\MO2-Revamped-THIRD-PARTY-NOTICES.md')
        { Test-RevampedLicenses -StageRoot $stage } | Should -Not -Throw
    }
    It 'refuses a stage without a license the notices name, or without the notices' {
        $stage = New-Stage 'licenses-missing'
        Copy-RevampedLicenses -DestinationRoot $stage
        Remove-Item (Join-Path $stage 'licenses\Apache.txt'), (Join-Path $stage 'licenses\MO2-Revamped-THIRD-PARTY-NOTICES.md')
        { Test-RevampedLicenses -StageRoot $stage } | Should -Throw '*Licence files missing from*Apache.txt, MO2-Revamped-THIRD-PARTY-NOTICES.md*'
    }
    It 'refuses notices that name no license, since the check would prove nothing' {
        $saved = $script:repoRoot
        $script:repoRoot = New-Stage 'repo-nonames'
        Write-TestFile (Join-Path $script:repoRoot 'THIRD-PARTY-NOTICES.md') 'nothing here'
        try { { Test-RevampedLicenses -StageRoot (New-Stage 'licenses-x') } | Should -Throw '*names no licence file*' } finally { $script:repoRoot = $saved }
    }
}

Describe 'the payload archives' {
    BeforeAll {
        $script:payloadStage = New-Stage 'payload'
        Write-TestFile (Join-Path $script:payloadStage 'a.txt') 'alpha'
        Write-TestFile (Join-Path $script:payloadStage 'sub\b.txt') 'bravo'
        $script:zip = Join-Path $script:root 'payload.zip'
        $script:manifest = Join-Path $script:root 'payload.json'
    }
    It 'zips the stage, lists every file in a manifest, and the archive checks out against it' {
        (New-PayloadArchive -StagePath $script:payloadStage -ZipPath $script:zip -ManifestPath $script:manifest) | Should -Be 2
        $listed = Get-Content -LiteralPath $script:manifest -Raw | ConvertFrom-Json
        $listed.Version | Should -Be '9.9.9'
        $listed.TotalBytes | Should -Be 10
        @($listed.Files.Path) | Should -Be @('a.txt', 'sub\b.txt')
        $listed.Files[0].Sha256 | Should -Match '^[0-9A-F]{64}$'
        { Test-PayloadArchive -ZipPath $script:zip -ManifestPath $script:manifest } | Should -Not -Throw
    }
    It 'notices a changed file, a different size, a different count and a missing file' {
        $original = Get-Content -LiteralPath $script:manifest -Raw
        $record = $original | ConvertFrom-Json
        # a changed hash
        $changed = $original | ConvertFrom-Json; $changed.Files[0].Sha256 = ('0' * 64)
        [IO.File]::WriteAllText($script:manifest, ($changed | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:zip -ManifestPath $script:manifest } | Should -Throw '*Payload hash mismatch: a.txt*'
        # a different size
        $sized = $original | ConvertFrom-Json; $sized.Files[1].Length = 99
        [IO.File]::WriteAllText($script:manifest, ($sized | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:zip -ManifestPath $script:manifest } | Should -Throw '*missing or has a different size: sub\b.txt*'
        # a file the archive does not have
        $renamed = $original | ConvertFrom-Json; $renamed.Files[1].Path = 'sub\other.txt'
        [IO.File]::WriteAllText($script:manifest, ($renamed | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:zip -ManifestPath $script:manifest } | Should -Throw '*missing or has a different size: sub\other.txt*'
        # another count
        $fewer = $original | ConvertFrom-Json; $fewer.Files = @($fewer.Files[0])
        [IO.File]::WriteAllText($script:manifest, ($fewer | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:zip -ManifestPath $script:manifest } | Should -Throw '*entry count differs*'
        [IO.File]::WriteAllText($script:manifest, $original)
    }
    It 'notices a duplicate entry in the archive' {
        $dup = Join-Path $script:root 'dup.zip'
        $stream = [IO.File]::Create($dup)
        $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
        try { foreach ($n in 1..2) { $entry = $archive.CreateEntry('a.txt'); $out = $entry.Open(); $out.WriteByte(65); $out.Dispose() } } finally { $archive.Dispose(); $stream.Dispose() }
        $two = Join-Path $script:root 'dup.json'
        [IO.File]::WriteAllText($two, (@{ Version = 'x'; TotalBytes = 2; Files = @(@{ Path = 'a.txt'; Length = 1; Sha256 = 'x' }, @{ Path = 'a.txt'; Length = 1; Sha256 = 'x' }) } | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $dup -ManifestPath $two } | Should -Throw '*Duplicate ZIP entry: a.txt*'
    }
    It 'will not make an empty payload' {
        { New-PayloadArchive -StagePath (New-Stage 'payload-empty') -ZipPath (Join-Path $script:root 'e.zip') -ManifestPath (Join-Path $script:root 'e.json') } | Should -Throw '*Refusing to create an empty payload*'
    }
}

Describe 'the isolated edition as a list of the complete package' {
    BeforeAll {
        $script:fullStage = New-Stage 'shared-full'
        Write-TestFile (Join-Path $script:fullStage 'ModOrganizer.exe') 'program'
        Write-TestFile (Join-Path $script:fullStage 'unins000.exe') 'general'
        Write-TestFile (Join-Path $script:fullStage 'plugins\er.py') 'er'
        Write-TestFile (Join-Path $script:fullStage 'plugins\skyrim.py') 'skyrim'
        $script:isoStage = New-Stage 'shared-isolated'
        Write-TestFile (Join-Path $script:isoStage 'ModOrganizer.exe') 'program'
        Write-TestFile (Join-Path $script:isoStage 'unins000.exe') 'eldenring'
        Write-TestFile (Join-Path $script:isoStage 'plugins\er.py') 'er'
        $script:fullZip = Join-Path $script:root 'shared-full.zip'
        $script:fullList = Join-Path $script:root 'shared-full.json'
        $script:isoZip = Join-Path $script:root 'shared-iso.zip'
        $script:isoList = Join-Path $script:root 'shared-iso.json'
        New-PayloadArchive -StagePath $script:fullStage -ZipPath $script:fullZip -ManifestPath $script:fullList | Out-Null
    }
    It 'lists every isolated file but packs only those the complete package lacks or has otherwise' {
        (New-PayloadArchive -StagePath $script:isoStage -ZipPath $script:isoZip -ManifestPath $script:isoList -ReferenceManifestPath $script:fullList) | Should -Be 3
        @((Get-Content -LiteralPath $script:isoList -Raw | ConvertFrom-Json).Files.Path) | Should -Be @('ModOrganizer.exe', 'plugins\er.py', 'unins000.exe')
        $archive = [IO.Compression.ZipFile]::OpenRead($script:isoZip)
        try { @($archive.Entries.FullName) | Should -Be @('unins000.exe') } finally { $archive.Dispose() }
        { Test-PayloadArchive -ZipPath $script:isoZip -ManifestPath $script:isoList -ReferenceZipPath $script:fullZip } | Should -Not -Throw
    }
    It 'checks the listed files it takes from the complete package' {
        # without the complete package the list doesn't add up
        { Test-PayloadArchive -ZipPath $script:isoZip -ManifestPath $script:isoList } | Should -Throw '*entry count differs*'
        # a complete package without one of the files
        $partial = Join-Path $script:root 'shared-partial.zip'
        $stream = [IO.File]::Create($partial)
        $archive = [IO.Compression.ZipArchive]::new($stream, [IO.Compression.ZipArchiveMode]::Create, $false)
        try { $entry = $archive.CreateEntry('plugins/er.py'); $out = $entry.Open(); $bytes = [Text.Encoding]::UTF8.GetBytes('er'); $out.Write($bytes, 0, $bytes.Length); $out.Dispose() } finally { $archive.Dispose(); $stream.Dispose() }
        { Test-PayloadArchive -ZipPath $script:isoZip -ManifestPath $script:isoList -ReferenceZipPath $partial } | Should -Throw '*missing or has a different size: ModOrganizer.exe*'
        $original = Get-Content -LiteralPath $script:isoList -Raw
        $changed = $original | ConvertFrom-Json; $changed.Files[1].Sha256 = ('0' * 64)
        [IO.File]::WriteAllText($script:isoList, ($changed | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:isoZip -ManifestPath $script:isoList -ReferenceZipPath $script:fullZip } | Should -Throw '*Payload hash mismatch: plugins\er.py*'
        [IO.File]::WriteAllText($script:isoList, $original)
    }
    It 'refuses a packed file the list does not name' {
        $fewer = (Get-Content -LiteralPath $script:isoList -Raw) | ConvertFrom-Json
        $fewer.Files = @($fewer.Files | Where-Object { $_.Path -ne 'unins000.exe' })
        $short = Join-Path $script:root 'shared-short.json'
        [IO.File]::WriteAllText($short, ($fewer | ConvertTo-Json -Depth 8))
        { Test-PayloadArchive -ZipPath $script:isoZip -ManifestPath $short -ReferenceZipPath $script:fullZip } | Should -Throw '*not in its manifest: unins000.exe*'
    }
}

Describe 'Test-QtVersionLiteral' {
    It 'distinguishes the final version from a candidate in either direction' {
        $rc = [Text.Encoding]::Unicode.GetBytes("prefix$([char]0)2.0.0-rc.7$([char]0)other")
        $stable = [Text.Encoding]::Unicode.GetBytes("prefix$([char]0)2.0.0$([char]0)other")
        Test-QtVersionLiteral $rc '2.0.0-rc.7' | Should -BeTrue
        Test-QtVersionLiteral $stable '2.0.0' | Should -BeTrue
        Test-QtVersionLiteral $rc '2.0.0' | Should -BeFalse
        Test-QtVersionLiteral $stable '2.0.0-rc.7' | Should -BeFalse
    }
    It 'rejects a matching substring at either edge of a different version' {
        $data = [Text.Encoding]::Unicode.GetBytes("$([char]0)12.0.0$([char]0)2.0.0-rc.70$([char]0)")
        Test-QtVersionLiteral $data '2.0.0' | Should -BeFalse
        Test-QtVersionLiteral $data '2.0.0-rc.7' | Should -BeFalse
    }
}

Describe 'Test-QtInstallerVersion' {
    It 'checks the exact Qt subtitle version in the deployed runtime' {
        $folder = New-Stage 'qt-subtitle'
        $ui = Join-Path $folder 'MO2RevampedSetupQt.exe'
        $zip = Join-Path $script:root 'qt-subtitle.zip'
        $data = [Text.Encoding]::Unicode.GetBytes("prefix$([char]0)9.8.7-rc.12$([char]0)other")
        [IO.File]::WriteAllBytes($ui, $data)
        [IO.Compression.ZipFile]::CreateFromDirectory($folder, $zip)
        { Test-QtInstallerVersion $zip '9.8.7-rc.12' } | Should -Not -Throw
        { Test-QtInstallerVersion $zip '9.8.7-rc.1' } | Should -Throw '*Qt installer version*'
        { Test-QtInstallerVersion $zip '9.8.7-rc.13' } | Should -Throw '*Qt installer version*'
        $empty = New-Stage 'qt-missing'
        $missing = Join-Path $script:root 'qt-missing.zip'
        [IO.Compression.ZipFile]::CreateFromDirectory($empty, $missing)
        { Test-QtInstallerVersion $missing '9.8.7-rc.12' } | Should -Throw '*one MO2RevampedSetupQt.exe*'
    }
}

Describe 'Test-SetupVersionResource' -Skip:([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    It 'checks both native versions and rejects a missing version resource' {
        $folder = New-Stage 'setupversion'
        $source = Join-Path $folder 'version.cs'
        $exe = Join-Path $folder 'version.exe'
        [IO.File]::WriteAllText($source, 'using System.Reflection; [assembly: AssemblyFileVersion("9.8.7.0")] [assembly: AssemblyInformationalVersion("9.8.7-rc.2")] class P { static void Main() {} }')
        Invoke-TestCsc @('/target:winexe', "/out:$exe", $source)
        { Test-SetupVersionResource $exe '9.8.7.0' '9.8.7-rc.2' } | Should -Not -Throw
        { Test-SetupVersionResource $exe '9.8.6.0' '9.8.7-rc.2' } | Should -Throw '*RT_VERSION*'
        { Test-SetupVersionResource $exe '9.8.7.0' '9.8.7-rc.1' } | Should -Throw '*RT_VERSION*'
        $empty = Join-Path $folder 'empty.exe'
        Write-TestFile $empty 'no resources'
        { Test-SetupVersionResource $empty '9.8.7.0' '9.8.7-rc.2' } | Should -Throw '*RT_VERSION*'
    }
}

Describe 'Test-EmbeddedResources' {
    BeforeAll {
        $folder = New-Stage 'resources'
        Write-TestFile (Join-Path $folder 'data1.txt') 'one'
        Write-TestFile (Join-Path $folder 'data2.txt') 'two'
        [IO.File]::WriteAllText((Join-Path $folder 'p.cs'), 'class P { static void Main() { } }')
        $script:sourceDir = $folder
        Write-TestFile (Join-Path $folder 'texts\xx.json') '{}'
        Invoke-TestCsc @('/target:exe', "/out:$folder\p.exe", "/resource:$folder\texts\xx.json,Mo2RevampedSetup.texts.xx.json", "/resource:$folder\data1.txt,Mo2RevampedSetup.one", "/resource:$folder\data2.txt,Mo2RevampedSetup.icon.ico", "$folder\p.cs")
        $script:exe = Join-Path $folder 'p.exe'
        $script:iconPath = Join-Path $folder 'data1.txt'
    }
    It 'compares the embedded resources with the requested package, counting the icon when there is one' {
        { Test-EmbeddedResources -InstallerPath $script:exe -ExpectedResources @('Mo2RevampedSetup.one') } | Should -Not -Throw
        { Test-EmbeddedResources -InstallerPath $script:exe -ExpectedResources @('Mo2RevampedSetup.one', 'Mo2RevampedSetup.other') } | Should -Throw '*Embedded resources do not match the requested package*'
        # a language whose texts are not in the executable
        $second = Join-Path $script:sourceDir 'texts\yy.json'
        Write-TestFile $second '{}'
        { Test-EmbeddedResources -InstallerPath $script:exe -ExpectedResources @('Mo2RevampedSetup.one') } | Should -Throw '*Embedded resources do not match*'
        Remove-Item -LiteralPath $second
        # without an icon file the icon is not expected, and the executable has one
        $script:iconPath = Join-Path $script:root 'no-icon.ico'
        { Test-EmbeddedResources -InstallerPath $script:exe -ExpectedResources @('Mo2RevampedSetup.one') } | Should -Throw '*Embedded resources do not match*'
    }
}

Describe 'running the external tools' {
    It 'runs a cmd script, passing its output and warnings on and leaving the exit code' {
        $cmd = Join-Path $script:root 'tool.cmd'
        [IO.File]::WriteAllText($cmd, "@echo off`r`necho output line`r`necho warning line 1>&2`r`nexit /b 5`r`n", [Text.Encoding]::ASCII)
        $lines = @(Invoke-CmdScript $cmd)
        $lines | Should -Contain 'output line'
        ($lines -join "`n") | Should -Match 'warning line'
        $LASTEXITCODE | Should -Be 5
    }
    It 'asks csc to compile, with every argument quoted, and reports a failure' {
        $script:CscPath = Join-Path $script:root 'csc\csc.exe'
        New-FakeTool $script:fake $script:CscPath @("*`tcompiler says hi")
        Invoke-Compiler -Arguments @('/nologo', '/out:C:\a b\x.exe', 'with "quotes".cs')
        (Get-FakeToolCalls $script:CscPath)[0] | Should -Match '^/nologo /out:C:\\a b\\x\.exe with "quotes"\.cs'
        New-FakeTool $script:fake $script:CscPath @("exit`t1")
        { Invoke-Compiler -Arguments @('x.cs') } | Should -Throw '*C# compiler failed with exit code 1*'
    }
    It 'compiles the setup with its resources, the icon, the defines and the Qt runtime archive' {
        $folder = New-Stage 'setupcompile'
        $script:CscPath = Join-Path $folder 'csc.exe'
        New-FakeTool $script:fake $script:CscPath @("write-out`t1")
        $script:manifestPath = Join-Path $folder 'app.manifest'
        $script:iconPath = Join-Path $folder 'icon.ico'
        $script:sourceFiles = @('One.cs', 'Two.cs')
        $script:qtRuntimeZip = Join-Path $folder 'qt.zip'
        # the translated texts of the languages InstallerText.cs doesn't hold: every .json, no other file
        $script:sourceDir = Join-Path $folder 'source'
        Write-TestFile (Join-Path $script:sourceDir 'texts\de.json') '{}'
        Write-TestFile (Join-Path $script:sourceDir 'texts\fr.json') '{}'
        Write-TestFile (Join-Path $script:sourceDir 'texts\notes.txt') 'not a language'
        Write-TestFile $script:iconPath 'icon'
        Write-TestFile $script:qtRuntimeZip 'zip'
        $output = Join-Path $folder 'Setup.exe'
        Invoke-SetupCompile -OutputPath $output -Defines @('A', 'B') -Resources @('/resource:x.zip,Setup.x')
        $call = (Get-FakeToolCalls $script:CscPath)[0]
        $call | Should -Match '/target:winexe'
        $call | Should -Match '/define:A;B'
        $call | Should -Match '/win32icon:.*icon\.ico /resource:.*icon\.ico,Mo2RevampedSetup\.icon\.ico'
        $call | Should -Match '/resource:x\.zip,Setup\.x /resource:[^ ]*de\.json,Mo2RevampedSetup\.texts\.de\.json /resource:[^ ]*fr\.json,Mo2RevampedSetup\.texts\.fr\.json /resource:.*qt\.zip,Mo2RevampedSetup\.qt-runtime\.zip One\.cs Two\.cs'
        $call | Should -Not -Match 'notes\.txt'
        $output | Should -Exist
        # no icon, no defines
        Remove-Item $script:iconPath
        Invoke-SetupCompile -OutputPath (Join-Path $folder 'Setup2.exe') -Defines @() -Resources @()
        (Get-FakeToolCalls $script:CscPath)[1] | Should -Not -Match 'win32icon|/define:'
        # no Qt archive; a compiler that makes nothing
        Remove-Item $script:qtRuntimeZip
        { Invoke-SetupCompile -OutputPath $output -Defines @() -Resources @() } | Should -Throw '*Qt installer runtime archive was not built*'
        Write-TestFile $script:qtRuntimeZip 'zip'
        New-FakeTool $script:fake $script:CscPath
        { Invoke-SetupCompile -OutputPath (Join-Path $folder 'Never.exe') -Defines @() -Resources @() } | Should -Throw '*did not create the expected executable*'
    }
    It 'reads git''s output and answers nothing when git fails' {
        $repo = New-Stage 'gitrepo'
        & git init -q $repo
        $script:repoRoot = $repo
        try {
            Get-GitOutput @('rev-parse', '--git-dir') | Should -Be '.git'
            Get-GitOutput @('rev-parse', 'no-such-revision') | Should -BeNullOrEmpty
        } finally { $script:repoRoot = Join-Path $script:root 'repo' }
    }
}
