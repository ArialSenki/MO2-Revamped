# Build-Release.ps1, the functions that decide what goes into the release and copy it: its top level (the build, the
# installers) is never run; the functions are defined from the parsed script (Export-ScriptFunctions) and run over
# temporary folders, with stand-ins for lrelease.
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    $script:original = Join-Path $script:InstallerDir 'Build-Release.ps1'
    $script:root = New-TestFolder 'copy'
    $script:fake = New-FakeToolSource $script:root
    . (Get-FunctionFile $script:original)
    $script:repoRoot = Join-Path $script:root 'repo'
    $script:version = '9.9.9'

    function New-Stage { param([string]$Name) $path = Join-Path $script:root $Name; New-Item -ItemType Directory -Force -Path $path | Out-Null; return $path }
    function Get-Files { param([string]$Folder) @(Get-ChildItem -LiteralPath $Folder -File -Recurse -Force | ForEach-Object { $_.FullName.Substring($Folder.Length).TrimStart('\') } | Sort-Object) }
    function Get-Hash { param([string]$Text) $sha = [Security.Cryptography.SHA256]::Create(); try { 'sha256=' + [Convert]::ToBase64String($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($Text))).TrimEnd('=').Replace('+', '-').Replace('/', '_') } finally { $sha.Dispose() } }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Test-ExcludedRuntimeFile' {
    It 'keeps user data and leftovers out of a runtime copy' -ForEach @(
        @{ Path = 'profiles\Default\modlist.txt' }, @{ Path = 'mods\Skyrim\a.esp' }, @{ Path = 'plugins\x\__pycache__\a.cpython-312.pyc' },
        @{ Path = 'Mods/a/b.dll' }, @{ Path = 'cache\thumbs.db' }, @{ Path = 'Elden Ring Shared Saves\ER0000.sl2' },
        @{ Path = 'nightreign global save backups\x.bak' }, @{ Path = 'ModOrganizer.ini' }, @{ Path = 'nxmhandler.ini' },
        @{ Path = 'portable.txt' }, @{ Path = 'unins000.exe' }, @{ Path = 'MO2ForkUninstaller.exe' },
        @{ Path = 'stylesheets\+dark.qss' }, @{ Path = 'stylesheets\dark-black.qss' }, @{ Path = 'stylesheets\classic-refined-x.qss' },
        @{ Path = 'stylesheets\mo2-classic-refined-x\icon.png' }, @{ Path = 'plugins\plugin_python\data\settings.json' },
        @{ Path = 'plugins\lib\psutil\tests\test_a.py' }, @{ Path = 'logs\mo.log' }, @{ Path = 'dlls\x.tmp' }, @{ Path = 'a.dmp' }, @{ Path = 'a.PYC' }
    ) {
        Test-ExcludedRuntimeFile -RelativePath $Path | Should -BeTrue
    }
    It 'keeps what the release ships' -ForEach @(
        @{ Path = 'ModOrganizer.exe' }, @{ Path = 'dlls\Qt6Core.dll' }, @{ Path = 'plugins\a.py' }, @{ Path = 'stylesheets\Light.qss' },
        @{ Path = 'cache' }, @{ Path = 'plugins\cache\x.py' }, @{ Path = 'stylesheets\dark.qss' }, @{ Path = 'ModOrganizer.ini.txt' }
    ) {
        Test-ExcludedRuntimeFile -RelativePath $Path | Should -BeFalse
    }
}

Describe 'Test-RuntimeQtFile' {
    It 'tells 2.5.2''s Qt files from the rest' -ForEach @(
        @{ Path = 'dlls\Qt6Core.dll'; Expected = $true }, @{ Path = 'dlls\QtWebEngineProcess.exe'; Expected = $true }, @{ Path = 'dlls\qt.conf'; Expected = $true },
        @{ Path = 'dlls\imageformats\qgif.dll'; Expected = $true }, @{ Path = 'dlls\tls\q.dll'; Expected = $true }, @{ Path = 'platforms\qwindows.dll'; Expected = $true },
        @{ Path = 'styles\a.dll'; Expected = $true }, @{ Path = 'qml\QtQml\qmldir'; Expected = $true }, @{ Path = 'QtWebEngineProcess.exe'; Expected = $true },
        @{ Path = 'resources\qtwebengine_resources.pak'; Expected = $true }, @{ Path = 'resources\icudtl.dat'; Expected = $true }, @{ Path = 'resources\v8_context_snapshot.bin'; Expected = $true },
        @{ Path = 'translations\qtmultimedia_pt_BR.qm'; Expected = $true }, @{ Path = 'translations/qtbase_es.qm'; Expected = $true },
        @{ Path = 'translations\qt_de.qm'; Expected = $true }, @{ Path = 'translations\qtwebengine_locales\en-US.pak'; Expected = $true },
        @{ Path = 'dlls\7z.dll'; Expected = $false }, @{ Path = 'resources\mo_icon.png'; Expected = $false }, @{ Path = 'translations\organizer_de.qm'; Expected = $false },
        @{ Path = 'uibase.dll'; Expected = $false }
    ) {
        Test-RuntimeQtFile -RelativePath $Path | Should -Be $Expected
    }
}

Describe 'Copy-ThirdPartyRuntime' {
    BeforeAll {
        $script:vendor = New-Stage 'third-party'
        $script:vendorList = Join-Path $script:root 'third-party.sha256'
        $script:vendorFiles = @('dlls/liblz4.dll', 'explorer++/Explorer++ Help.chm',
            'plugins/basic_games/lib/a/b.pyd', 'plugins/installer_wizard/lib/b.py')
        $script:manifestLines = @(foreach ($entry in $script:vendorFiles) {
            $path = Join-Path $script:vendor $entry
            Write-TestFile $path $entry
            (Get-FileHash -LiteralPath $path).Hash.ToLowerInvariant() + '  ' + $entry
        })
        foreach ($extra in 'plugins\custom.dll', 'plugins\basic_games\lib\local-data.txt',
                'plugins\installer_wizard\ui\wizardinstallerpage.py', 'exports\local.txt', 'ModOrganizer.exe') {
            Write-TestFile (Join-Path $script:vendor $extra)
        }
    }
    BeforeEach {
        $script:target = New-Stage ('vendor-' + [Guid]::NewGuid().ToString('N'))
        [IO.File]::WriteAllLines($script:vendorList, [string[]]$script:manifestLines)
        $script:vendorArgs = @{ SourceRoot = $script:vendor; DestinationRoot = $script:target
            Manifest = $script:vendorList; ExpectedCount = $script:vendorFiles.Count }
    }
    It 'pins the complete set of third-party inputs' {
        $manifest = Join-Path $script:InstallerDir 'third-party-runtime.sha256'
        $lines = [IO.File]::ReadAllLines($manifest)
        $lines.Count | Should -Be 169
        @($lines | Where-Object { $_ -cnotmatch '^[a-f0-9]{64}  [^\\:]+$' }).Count | Should -Be 0
        @($lines | ForEach-Object { $_.Substring(66) } | Sort-Object -Unique).Count | Should -Be 169
    }
    It 'stages only the checked bytes even if the input contains extra files' {
        Copy-ThirdPartyRuntime @vendorArgs
        Get-Files $script:target | Should -Be ($script:vendorFiles.Replace('/', '\') | Sort-Object)
        foreach ($entry in $script:vendorFiles) {
            [IO.File]::ReadAllText((Join-Path $script:target $entry)) | Should -BeExactly $entry
        }
    }
    It 'leaves the stage empty if the final file differs' {
        $lines = [string[]]$script:manifestLines.Clone()
        $lines[-1] = '0' * 64 + '  ' + $script:vendorFiles[-1]
        [IO.File]::WriteAllLines($script:vendorList, $lines)
        { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw '*SHA-256 mismatch*'
        @(Get-Files $script:target).Count | Should -Be 0
    }
    It 'rejects a missing dependency without staging a partial set' {
        $lines = [string[]]$script:manifestLines.Clone()
        $lines[-1] = '0' * 64 + '  dlls/missing.dll'
        [IO.File]::WriteAllLines($script:vendorList, $lines)
        { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw
        @(Get-Files $script:target).Count | Should -Be 0
    }
    It 'rejects incomplete or empty manifests' {
        foreach ($count in 0, 3) {
            [IO.File]::WriteAllLines($script:vendorList, [string[]]@($script:manifestLines | Select-Object -First $count))
            { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw '*Expected 4*'
        }
        @(Get-Files $script:target).Count | Should -Be 0
    }
    It 'rejects a duplicate regardless of case' {
        $lines = [string[]]$script:manifestLines.Clone()
        $lines[-1] = $lines[0].Replace('liblz4', 'LIBLZ4')
        [IO.File]::WriteAllLines($script:vendorList, $lines)
        { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw '*Ambiguous*'
        @(Get-Files $script:target).Count | Should -Be 0
    }
    It 'rejects invalid manifest path <Path>' -ForEach @(
        @{ Path = 'dlls/../outside.dll' }, @{ Path = 'dlls//name' }, @{ Path = 'dlls/name.' },
        @{ Path = 'dlls/dir /name' }, @{ Path = 'profiles/default/settings.ini' },
        @{ Path = 'dlls/name:stream' }, @{ Path = 'C:\outside' }, @{ Path = 'plugins/other/mine.py' }
    ) {
        Write-TestFile $script:vendorList ('0' * 64 + '  ' + $Path)
        { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw '*third-party runtime*'
        @(Get-Files $script:target).Count | Should -Be 0
    }
    It 'rejects a junction in an approved path' {
        $linked = Join-Path $script:vendor 'dlls\linked'
        New-Item -ItemType Junction -Path $linked -Target (Join-Path $script:vendor 'plugins') | Out-Null
        try {
            Write-TestFile $script:vendorList ('0' * 64 + '  dlls/linked/custom.dll')
            { Copy-ThirdPartyRuntime @vendorArgs } | Should -Throw '*Linked third-party runtime*'
            @(Get-Files $script:target).Count | Should -Be 0
        } finally { [IO.Directory]::Delete($linked) }
    }
}

Describe 'Copy-RuntimeTree' {
    BeforeAll {
        $script:source = New-Stage 'runtime-source'
        foreach ($file in 'ModOrganizer.exe', 'unins000.exe', 'plugins\a.py', 'plugins\sub\b.py', 'dlls\Qt6Core.dll', 'dlls\7z.dll', 'platforms\qwindows.dll', 'keep\one.txt', 'keep\two.txt',
            'skipme\x.txt', 'profiles\p.txt', 'logs\a.log') { Write-TestFile (Join-Path $script:source $file) $file }
        $script:link = $false
        try {
            Write-TestFile (Join-Path $script:root 'link-target.txt') 'target'
            New-Item -ItemType SymbolicLink -Path (Join-Path $script:source 'keep\link.txt') -Target (Join-Path $script:root 'link-target.txt') | Out-Null
            $script:link = $true
        } catch { }
    }
    It 'copies the runtime without the executables the release brings itself, user data and links' {
        $destination = New-Stage 'runtime-all'
        Copy-RuntimeTree -SourceRoot $script:source -DestinationRoot $destination
        Get-Files $destination | Should -Be @('dlls\7z.dll', 'dlls\Qt6Core.dll', 'keep\one.txt', 'keep\two.txt', 'platforms\qwindows.dll', 'plugins\a.py', 'plugins\sub\b.py', 'skipme\x.txt')
    }
    It 'can leave out the plugins, the runtime''s Qt, listed files and folders' {
        $destination = New-Stage 'runtime-skip'
        Copy-RuntimeTree -SourceRoot $script:source -DestinationRoot $destination -SkipPlugins -SkipRuntimeQt -Exclude @('keep\one.txt') -ExcludePrefix @('SKIPME\')
        Get-Files $destination | Should -Be @('dlls\7z.dll', 'keep\two.txt')
    }
    It 'does not reintroduce retired modules from an older Complete runtime' {
        $older = New-Stage 'runtime-retired'
        $destination = New-Stage 'runtime-clean'
        $retired = @(
            'basic_games\games\quarantine\game_masseffectlegendary.py', 'data\PYCFGDialog.py',
            'installer_wizard\ui\__init__.py', 'installer_wizard\ui\wizardinstallercomplete.py',
            'installer_wizard\ui\wizardinstallerdialog.py', 'installer_wizard\ui\wizardinstallererror.py',
            'installer_wizard\ui\wizardinstallerpage.py', 'installer_wizard\ui\wizardinstallerrequires.py',
            'installer_wizard\ui\__pycache__\wizardinstallerpage.cpython-312.opt-2.pyc'
        )
        $kept = @('basic_games\games\quarantine\other.py', 'data\settings.json',
            'installer_wizard\dialog.py', 'installer_wizard\ui\other.py', 'other\pyCfgDialog.py')
        foreach ($file in $retired + $kept) { Write-TestFile (Join-Path $older "plugins\$file") $file }
        Copy-RuntimeTree -SourceRoot $older -DestinationRoot $destination -SkipRuntimeQt
        Get-Files (Join-Path $destination 'plugins') | Should -Be $kept
    }
}

Describe 'Test-PyQtStub, Copy-UpstreamBinaries and Copy-OrganizerFiles' {
    It 'tells PyQt6''s stubs' {
        Test-PyQtStub -RelativePath 'plugins\plugin_python\libs\PyQt6\QtCore.pyi' | Should -BeTrue
        Test-PyQtStub -RelativePath 'plugins\plugin_python\libs\PyQt6\QtCore.pyd' | Should -BeFalse
        Test-PyQtStub -RelativePath 'plugins\plugin_python\libs\PyQt6\sub\x.pyi' | Should -BeFalse
    }
    It 'copies the upstream stage''s files except the stubs' {
        $script:upstreamStageRoot = New-Stage 'upstream-stage'
        $script:upstreamFiles = @('uibase.dll', 'plugins\plugin_python\libs\PyQt6\QtCore.pyd', 'plugins\plugin_python\libs\PyQt6\QtCore.pyi')
        foreach ($file in $script:upstreamFiles) { Write-TestFile (Join-Path $script:upstreamStageRoot $file) $file }
        $destination = New-Stage 'upstream-copy'
        Copy-UpstreamBinaries -DestinationRoot $destination
        Get-Files $destination | Should -Be @('plugins\plugin_python\libs\PyQt6\QtCore.pyd', 'uibase.dll')
    }
    It 'copies the organizer''s own files from the repository' {
        $script:organizerFiles = [ordered]@{ 'MO2-Revamped.ico' = 'source\icon.ico'; 'resources\mo_icon.png' = 'source\src\icon.png' }
        Write-TestFile (Join-Path $script:repoRoot 'source\icon.ico') 'ico'
        Write-TestFile (Join-Path $script:repoRoot 'source\src\icon.png') 'png'
        $destination = New-Stage 'organizer-copy'
        Copy-OrganizerFiles -DestinationRoot $destination
        Get-Files $destination | Should -Be @('MO2-Revamped.ico', 'resources\mo_icon.png')
    }
}

Describe 'the translations' {
    BeforeAll {
        $script:lrelease = Join-Path $script:root 'tools\lrelease.exe'
        New-FakeTool $script:fake $script:lrelease @("write-after`t-qm")
        $ts = Join-Path $script:root 'translations-ts'
        foreach ($name in 'organizer_de', 'organizer_es') { Write-TestFile (Join-Path $ts "$name.ts") '<TS/>' }
        $script:mo2Translations = @(Get-ChildItem -LiteralPath $ts -Filter '*.ts' -File | Sort-Object Name)
    }
    It 'compiles MO2''s translations with lrelease' {
        $destination = New-Stage 'qm-mo2'
        Copy-Mo2Translations -DestinationRoot $destination
        Get-Files $destination | Should -Be @('translations\organizer_de.qm', 'translations\organizer_es.qm')
        (Get-FakeToolCalls $script:lrelease)[0] | Should -Match '^-silent .*organizer_de\.ts -qm .*organizer_de\.qm'
    }
    It 'stops when lrelease fails' {
        $failing = Join-Path $script:root 'tools\lrelease-fails.exe'
        New-FakeTool $script:fake $failing @("exit`t1")
        $saved = $script:lrelease
        $script:lrelease = $failing
        try { { Copy-Mo2Translations -DestinationRoot (New-Stage 'qm-fails') } | Should -Throw '*Compiling the MO2 translation failed: organizer_de.ts*' } finally { $script:lrelease = $saved }
    }
    It 'gives lrelease the MinGW runtime without changing the caller PATH' {
        $previousTool = $script:lrelease
        $previousRuntime = $script:translationRuntime
        $previousPath = $env:PATH
        try {
            $script:lrelease = Join-Path $script:root 'tools\lrelease-mingw.exe'
            $script:translationRuntime = Join-Path $script:root 'Qt SDK\Tools\mingw1310_64\bin'
            New-FakeTool $script:fake $script:lrelease @(
                ('require-first-path' + [char]9 + $script:translationRuntime), ('write-after' + [char]9 + '-qm'))
            $destination = New-Stage 'qm in spaces'
            Copy-Mo2Translations -DestinationRoot $destination
            Get-Files $destination | Should -Be @('translations\organizer_de.qm', 'translations\organizer_es.qm')
            $env:PATH | Should -BeExactly $previousPath
        } finally {
            $script:lrelease = $previousTool
            $script:translationRuntime = $previousRuntime
        }
    }
}

Describe 'Copy-PythonPluginOverlay' {
    BeforeAll {
        $source = Join-Path $script:repoRoot 'source\mo2-python-plugins'
        $lib = 'installer_wizard\lib'
        Write-TestFile (Join-Path $source 'one.py') 'one'
        Write-TestFile (Join-Path $source 'sub\__pycache__\skip.pyc') 'cache'
        Write-TestFile (Join-Path $source "$lib\wizard\__init__.py") 'wizard'
        Write-TestFile (Join-Path $source "$lib\wizard\core.py") 'core'
        $record = @(
            "wizard/__init__.py,$(Get-Hash 'wizard'),6",
            "wizard/core.py,$(Get-Hash 'core'),4",
            'bain_wizard_interpreter-1.0.4.dist-info/RECORD,,',
            ''
        )
        New-Item -ItemType Directory -Force -Path (Join-Path $source "$lib\bain_wizard_interpreter-1.0.4.dist-info") | Out-Null
        [IO.File]::WriteAllLines((Join-Path $source "$lib\bain_wizard_interpreter-1.0.4.dist-info\RECORD"), $record)
        $script:overlaySource = $source
    }
    It 'copies the Python plugins and checks the BAIN wizard interpreter against its RECORD' {
        $destination = New-Stage 'overlay-ok'
        Copy-PythonPluginOverlay -DestinationRoot $destination
        Get-Files $destination | Should -Contain 'plugins\one.py'
        Get-Files $destination | Should -Not -Contain 'plugins\sub\__pycache__\skip.pyc'
        Get-Files $destination | Should -Contain 'plugins\installer_wizard\lib\wizard\core.py'
    }
    It 'refuses a wizard file that does not match its RECORD, and one it does not list' {
        Write-TestFile (Join-Path $script:overlaySource 'installer_wizard\lib\wizard\core.py') 'changed'
        { Copy-PythonPluginOverlay -DestinationRoot (New-Stage 'overlay-bad') } | Should -Throw '*core.py does not match its RECORD*'
        Write-TestFile (Join-Path $script:overlaySource 'installer_wizard\lib\wizard\core.py') 'core'
        Write-TestFile (Join-Path $script:overlaySource 'installer_wizard\lib\wizard\extra.py') 'extra'
        { Copy-PythonPluginOverlay -DestinationRoot (New-Stage 'overlay-extra') } | Should -Throw '*has a file its RECORD does not list*extra.py*'
        Remove-Item (Join-Path $script:overlaySource 'installer_wizard\lib\wizard\extra.py')
    }
}

Describe 'Copy-RevampedSources' {
    BeforeAll {
        $r = $script:repoRoot
        $plugins = Join-Path $r 'source\revamped\plugins'
        foreach ($file in 'a.py', 'basic_games\games\game_x.py', 'basic_games\games\eldenring_mo2_bridge.dll', 'basic_games\vendor\skip.py', 'basic_games\games\me3_compat\skip.dll',
            'other.dll', 'readme.txt', 'eldenring_mo2_save_isolation.py', 'eldenring_mo2_tools\save_isolation.py', 'Form43Checker.py', 'installer_wizard\dialog.py') {
            Write-TestFile (Join-Path $plugins $file) $file
        }
        Write-TestFile (Join-Path $r 'source\revamped\themes\stylesheets\MO2 Fluent v4 - Light.qss') 'light'
        Write-TestFile (Join-Path $r 'source\revamped\themes\stylesheets\MO2 Fluent v4 - Dark.qss') 'dark'
        Write-TestFile (Join-Path $r 'source\revamped\themes\stylesheets\icons\a.svg') 'svg'
        Write-TestFile (Join-Path $r 'source\revamped\themes\stylesheets\notes.txt') 'ignored'
        Write-TestFile (Join-Path $r 'source\revamped\translations\revamped_de.ts') '<TS/>'
        Write-TestFile (Join-Path $script:root 'bridge.dll') 'bridge'
        Write-TestFile (Join-Path $script:root 'me3.dll') 'me3'
        Write-TestFile (Join-Path $script:root 'organizer.exe') 'organizer'
        Write-TestFile (Join-Path $script:root 'nxm.exe') 'nxm'
        $script:organizerPath = Join-Path $script:root 'organizer.exe'
        $script:nxmHandlerPath = Join-Path $script:root 'nxm.exe'
        $script:lrelease = Join-Path $script:root 'tools\lrelease-r.exe'
        New-FakeTool $script:fake $script:lrelease @("write-after`t-qm")
        # the Complete stage already has the maintained files
        $script:stage = New-Stage 'revamped-stage'
        foreach ($file in 'eldenring_mo2_save_isolation.py', 'eldenring_mo2_tools\save_isolation.py', 'Form43Checker.py', 'installer_wizard\dialog.py') {
            Write-TestFile (Join-Path $script:stage "plugins\$file") $file
        }
        Write-TestFile (Join-Path $script:stage 'tutorials\old.txt') 'an older runtime still holds them'
        Write-TestFile (Join-Path $script:stage 'stylesheets\Light.qss') 'old'
    }
    It 'stages the plugins, themes, translations and the executables' {
        Copy-RevampedSources -DestinationRoot $script:stage -BridgePath (Join-Path $script:root 'bridge.dll') -Me3CompatPath (Join-Path $script:root 'me3.dll')
        $files = Get-Files $script:stage
        foreach ($file in 'plugins\a.py', 'plugins\basic_games\games\game_x.py', 'plugins\other.dll', 'plugins\basic_games\games\eldenring_mo2_bridge.dll', 'plugins\basic_games\games\eldenring_mo2_me3_compat.dll',
            'stylesheets\Light.qss', 'stylesheets\dark.qss', 'stylesheets\icons\a.svg', 'translations\revamped_de.qm', 'ModOrganizer.exe', 'nxmhandler.exe', 'MO2-Revamped.ini', 'MO2-Revamped.install') {
            $files | Should -Contain $file
        }
        foreach ($file in 'plugins\readme.txt', 'plugins\basic_games\vendor\skip.py', 'plugins\basic_games\games\me3_compat\skip.dll', 'stylesheets\notes.txt', 'tutorials\old.txt') {
            $files | Should -Not -Contain $file
        }
        (Get-Content (Join-Path $script:stage 'plugins\basic_games\games\eldenring_mo2_bridge.dll') -Raw) | Should -Be 'bridge'
        (Get-Content (Join-Path $script:stage 'stylesheets\Light.qss') -Raw) | Should -Be 'light'
        (Get-Content (Join-Path $script:stage 'MO2-Revamped.ini') -Raw) | Should -Be "[Settings]`r`nlanguage=en_US`r`n"
    }
    It 'refuses an unexpected theme stylesheet, missing translations and a failing lrelease' {
        $stage = New-Stage 'revamped-stage2'
        foreach ($file in 'eldenring_mo2_save_isolation.py', 'eldenring_mo2_tools\save_isolation.py', 'Form43Checker.py', 'installer_wizard\dialog.py') { Write-TestFile (Join-Path $stage "plugins\$file") $file }
        $themes = Join-Path $script:repoRoot 'source\revamped\themes\stylesheets'
        Write-TestFile (Join-Path $themes 'Surprise.qss') 'x'
        { Copy-RevampedSources -DestinationRoot $stage -BridgePath (Join-Path $script:root 'bridge.dll') -Me3CompatPath (Join-Path $script:root 'me3.dll') } | Should -Throw '*Unexpected Revamped theme stylesheet: Surprise.qss*'
        Remove-Item (Join-Path $themes 'Surprise.qss')
        $ts = Join-Path $script:repoRoot 'source\revamped\translations'
        Rename-Item (Join-Path $ts 'revamped_de.ts') 'moved.txt'
        { Copy-RevampedSources -DestinationRoot $stage -BridgePath (Join-Path $script:root 'bridge.dll') -Me3CompatPath (Join-Path $script:root 'me3.dll') } | Should -Throw '*No Revamped translation sources were found*'
        Rename-Item (Join-Path $ts 'moved.txt') 'revamped_de.ts'
        $failing = Join-Path $script:root 'tools\lrelease-r-fails.exe'
        New-FakeTool $script:fake $failing @("exit`t1")
        $saved = $script:lrelease
        $script:lrelease = $failing
        try { { Copy-RevampedSources -DestinationRoot $stage -BridgePath (Join-Path $script:root 'bridge.dll') -Me3CompatPath (Join-Path $script:root 'me3.dll') } | Should -Throw '*Compiling the Revamped translation failed: revamped_de.ts*' } finally { $script:lrelease = $saved }
    }
}

Describe 'Move-WebEngineProcessToDlls, Copy-OpenSslRuntime and Copy-PythonRuntime' {
    It 'moves the WebEngine helper into dlls\ and adds its qt.conf' {
        Write-TestFile (Join-Path $script:repoRoot 'source\modorganizer\src\dlls.qt.conf') '[Paths]'
        $stage = New-Stage 'web-ok'
        New-Item -ItemType Directory -Force -Path (Join-Path $stage 'dlls') | Out-Null
        Write-TestFile (Join-Path $stage 'QtWebEngineProcess.exe') 'helper'
        Move-WebEngineProcessToDlls -DestinationRoot $stage
        Get-Files $stage | Should -Be @('dlls\qt.conf', 'dlls\QtWebEngineProcess.exe')
        # already in dlls\: only the qt.conf is written
        Move-WebEngineProcessToDlls -DestinationRoot $stage
        { Move-WebEngineProcessToDlls -DestinationRoot (New-Stage 'web-none') } | Should -Throw '*does not contain QtWebEngineProcess.exe*'
    }
    It 'copies OpenSSL 3.5.9 to the root and dlls\, and refuses another version or missing files' {
        $openssl = New-Stage 'openssl'
        New-VersionedDll (Join-Path $openssl 'bin\libcrypto-3-x64.dll') '3.5.9.0'
        New-VersionedDll (Join-Path $openssl 'bin\libssl-3-x64.dll') '3.5.9.0'
        $stage = New-Stage 'openssl-stage'
        Copy-OpenSslRuntime -RuntimeSource $openssl -DestinationRoot $stage
        Get-Files $stage | Should -Be @('dlls\libcrypto-3-x64.dll', 'dlls\libssl-3-x64.dll', 'libcrypto-3-x64.dll', 'libssl-3-x64.dll')
        New-VersionedDll (Join-Path $openssl 'bin\libssl-3-x64.dll') '3.5.90.0'
        { Copy-OpenSslRuntime -RuntimeSource $openssl -DestinationRoot $stage } | Should -Throw "*OpenSSL 3.5.9 is required for this release; found '3.5.90.0'*"
        New-VersionedDll (Join-Path $openssl 'bin\libssl-3-x64.dll') '3.5.8.0'
        { Copy-OpenSslRuntime -RuntimeSource $openssl -DestinationRoot (New-Stage 'openssl-old') } | Should -Throw "*OpenSSL 3.5.9 is required for this release; found '3.5.8.0'*"
        Remove-Item (Join-Path $openssl 'bin\libssl-3-x64.dll')
        { Copy-OpenSslRuntime -RuntimeSource $openssl -DestinationRoot (New-Stage 'openssl-missing') } | Should -Throw '*The requested OpenSSL runtime is incomplete*'
    }
    It 'copies the Python runtime overlay its manifest lists and checks the hashes' {
        $overlay = New-Stage 'pyoverlay'
        New-VersionedDll (Join-Path $overlay 'dlls\python312.dll') '3.12.15.0'
        foreach ($file in 'libs\pythoncore.zip', 'libs\_ssl.pyd', 'libs\_hashlib.pyd', 'libs\_sqlite3.pyd', 'libs\sqlite3.dll') { Write-TestFile (Join-Path $overlay $file) $file }
        $files = [ordered]@{}
        foreach ($file in 'dlls/python312.dll', 'libs/pythoncore.zip', 'libs/_ssl.pyd', 'libs/_hashlib.pyd', 'libs/_sqlite3.pyd', 'libs/sqlite3.dll') {
            $files[$file] = (Get-FileHash -LiteralPath (Join-Path $overlay $file.Replace('/', '\')) -Algorithm SHA256).Hash.ToLowerInvariant()
        }
        $write = { param($manifest) [IO.File]::WriteAllText((Join-Path $overlay 'runtime-manifest.json'), ($manifest | ConvertTo-Json -Depth 4)) }
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $files })
        $stage = New-Stage 'pyruntime-stage'
        Write-TestFile (Join-Path $stage 'plugins\plugin_python\libs\mobase.cp312-win_amd64.pyd') 'mobase'
        Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage
        Get-Files $stage | Should -Contain 'plugins\plugin_python\dlls\python312.dll'
        Get-Files $stage | Should -Contain 'plugins\plugin_python\libs\_ssl.pyd'

        Get-Files $stage | Should -Contain 'plugins\plugin_python\libs\sqlite3.dll'
        $withoutSqlite = [ordered]@{}
        foreach ($k in $files.Keys) { if ($k -ne 'libs/sqlite3.dll') { $withoutSqlite[$k] = $files[$k] } }
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $withoutSqlite })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*required file: libs/sqlite3.dll*'

        # a manifest of another version, without a required file, with an unexpected one or a wrong hash
        & $write ([ordered]@{ format = 2; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $files })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*must identify Python 3.12.15 and OpenSSL 3.5.9*'
        $fewer = [ordered]@{ 'dlls/python312.dll' = $files['dlls/python312.dll'] }
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $fewer })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*is missing a required file: libs/pythoncore.zip*'
        $odd = [ordered]@{}; foreach ($k in $files.Keys) { $odd[$k] = $files[$k] }; $odd['libs/evil.exe'] = 'abc'
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $odd })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*Unexpected file in the Python runtime overlay manifest: libs\evil.exe*'
        $wrong = [ordered]@{}; foreach ($k in $files.Keys) { $wrong[$k] = $files[$k] }; $wrong['libs/_ssl.pyd'] = '00'
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $wrong })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*hash does not match its manifest: libs\_ssl.pyd*'
        $gone = [ordered]@{}; foreach ($k in $files.Keys) { $gone[$k] = $files[$k] }; Remove-Item (Join-Path $overlay 'libs\_hashlib.pyd')
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $gone })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*overlay file is missing*_hashlib.pyd*'
        # no manifest, no plugin_python folder, no mobase module
        { Copy-PythonRuntime -RuntimeSource (New-Stage 'pyoverlay-empty') -DestinationRoot $stage } | Should -Throw '*has no manifest*'
        Write-TestFile (Join-Path $overlay 'libs\_hashlib.pyd') 'libs\_hashlib.pyd'
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $files })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot (New-Stage 'pyruntime-nodir') } | Should -Throw '*Python plugin directory was not found*'
        $noModule = New-Stage 'pyruntime-nomodule'
        New-Item -ItemType Directory -Force -Path (Join-Path $noModule 'plugins\plugin_python') | Out-Null
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $noModule } | Should -Throw '*module was not found in the base runtime*'
        # a python312.dll of another version
        New-VersionedDll (Join-Path $overlay 'dlls\python312.dll') '3.12.14.0'
        $files['dlls/python312.dll'] = (Get-FileHash -LiteralPath (Join-Path $overlay 'dlls\python312.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $files })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*expected 3.12.15, found 3.12.14*'
        New-VersionedDll (Join-Path $overlay 'dlls\python312.dll') '3.12.150.0'
        $files['dlls/python312.dll'] = (Get-FileHash -LiteralPath (Join-Path $overlay 'dlls\python312.dll') -Algorithm SHA256).Hash.ToLowerInvariant()
        & $write ([ordered]@{ format = 1; python_version = '3.12.15'; openssl_version = '3.5.9'; files = $files })
        { Copy-PythonRuntime -RuntimeSource $overlay -DestinationRoot $stage } | Should -Throw '*expected 3.12.15, found 3.12.150.0*'
    }
}
