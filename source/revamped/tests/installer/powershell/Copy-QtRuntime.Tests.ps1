# Copy-QtRuntime.ps1 run whole over a made-up Qt installation and MO2 folder, with a stand-in for dumpbin.
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    $script:script = Join-Path $script:InstallerDir 'Copy-QtRuntime.ps1'
    $script:root = New-TestFolder 'qtruntime'
    $script:fake = New-FakeToolSource $script:root

    $script:pluginFiles = @('platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll', 'tls\qcertonlybackend.dll', 'tls\qschannelbackend.dll',
        'imageformats\qgif.dll', 'imageformats\qicns.dll', 'imageformats\qico.dll', 'imageformats\qjpeg.dll', 'imageformats\qsvg.dll',
        'imageformats\qtga.dll', 'imageformats\qtiff.dll', 'imageformats\qwbmp.dll', 'imageformats\qwebp.dll')
    $script:qmlFiles = @('QtQml\qmldir', 'QtQml\qmlplugin.dll', 'QtQml\Models\qmldir', 'QtQml\Models\modelsplugin.dll',
        'QtQml\WorkerScript\qmldir', 'QtQml\WorkerScript\workerscriptplugin.dll', 'QtQuick\qmldir', 'QtQuick\qtquick2plugin.dll')

    # a Qt installation: the libraries, the plugins, the QML modules and the data
    function New-Qt {
        param([string]$Name, [string]$Version = '6.12.0')
        $qt = Join-Path $script:root $Name
        New-VersionedDll (Join-Path $qt 'bin\Qt6Core.dll') '6.12.0.0' $Version
        foreach ($lib in 'Qt6Gui', 'Qt6Widgets', 'Qt6Network', 'Qt6Unused') { Write-TestFile (Join-Path $qt "bin\$lib.dll") $lib }
        foreach ($file in 'QtWebEngineProcess.exe', 'd3dcompiler_47.dll', 'opengl32sw.dll') { Write-TestFile (Join-Path $qt "bin\$file") $file }
        foreach ($file in $script:pluginFiles) { Write-TestFile (Join-Path $qt "plugins\$file") $file }
        Write-TestFile (Join-Path $qt 'plugins\tls\qopensslbackend.dll') 'private TLS plugin'
        foreach ($file in $script:qmlFiles) { Write-TestFile (Join-Path $qt "qml\$file") $file }
        Write-TestFile (Join-Path $qt 'qml\QtQml\Other\ignored.qml') 'not a listed module'
        foreach ($file in 'qtwebengine_resources.pak', 'icudtl.dat', 'qtwebengine_devtools_resources.debug.pak', 'v8.debug.bin') { Write-TestFile (Join-Path $qt "resources\$file") $file }
        foreach ($file in 'qtwebengine_locales\en-US.pak', 'qtwebengine_locales\de.pak', 'qt_de.qm', 'qt_kk.qm', 'qtbase_es.qm', 'qtmultimedia_pt_BR.qm', 'qt_help_de.qm', 'qtdeclarative_de.qm', 'other.txt') {
            Write-TestFile (Join-Path $qt "translations\$file") $file
        }
        return $qt
    }

    # an MO2 folder: its executable imports Qt6Core and Qt6Gui, which imports Qt6Core; the platform plugin Qt6Widgets
    function New-Mo2 {
        param([string]$Name)
        $dest = Join-Path $script:root $Name
        Write-TestFile (Join-Path $dest 'ModOrganizer.exe') 'exe'
        Write-TestFile (Join-Path $dest 'uibase.dll') 'dll'
        Write-TestFile (Join-Path $dest 'plugins\thing.pyd') 'pyd'
        Write-TestFile (Join-Path $dest 'mods\skip\excluded.dll') 'a user mod, never a root'
        Write-TestFile (Join-Path $dest 'dlls\Qt6Old.dll') 'an earlier Qt'
        Write-TestFile (Join-Path $dest 'dlls\Qt6Unused.dll') 'nothing imports it now'
        Write-TestFile (Join-Path $dest 'dlls\imageformats\qold.dll') 'an old plugin'
        Write-TestFile (Join-Path $dest 'platforms\qold.dll') 'an old plugin'
        Write-TestFile (Join-Path $dest 'qml\old\qmldir') 'old'
        Write-TestFile (Join-Path $dest 'resources\old.debug.pak') 'left by an earlier copy'
        return $dest
    }

    function New-Dumpbin {
        param([string]$Name, [string[]]$Extra = @())
        $path = Join-Path $script:root "$Name\dumpbin.exe"
        $config = @(
            "/dependents ModOrganizer.exe`t    Qt6Core.dll\n    Qt6Gui.dll\n    KERNEL32.dll\n    Qt6Missing.dll",
            "/dependents uibase.dll`t    Qt6Core.dll",
            "/dependents Qt6Gui.dll`t    Qt6Core.dll\n    USER32.dll",
            "/dependents qwindows.dll`t    Qt6Widgets.dll\n    Qt6Gui.dll",
            "/dependents excluded.dll`t    Qt6Excluded.dll"
        ) + $Extra
        New-FakeTool $script:fake $path $config
        return $path
    }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Copy-QtRuntime.ps1' {
    It 'copies the libraries MO2 imports, followed through their own imports, and nothing else' {
        $qt = New-Qt 'qt-ok'
        $dest = New-Mo2 'mo2-ok'
        $dumpbin = New-Dumpbin 'tools-ok'
        $result = & $script:script -QtDirectory $qt -Destination $dest -Dumpbin $dumpbin 6>&1 | ForEach-Object { "$_" }

        foreach ($lib in 'Qt6Core', 'Qt6Gui', 'Qt6Widgets') { Join-Path $dest "dlls\$lib.dll" | Should -Exist }
        # imported by nothing, imported only from a user's mod, or not in this Qt
        foreach ($lib in 'Qt6Network', 'Qt6Unused', 'Qt6Excluded', 'Qt6Old', 'Qt6Missing') { Join-Path $dest "dlls\$lib.dll" | Should -Not -Exist }
        $result | Should -Contain 'removed dlls\Qt6Old.dll'
        $result | Should -Contain 'removed dlls\Qt6Unused.dll'
        ($result -join "`n") | Should -Match 'Qt 6\.12\.0: 3 libraries in dlls\\, 5 files in its manifest'
        $result[-1] | Should -Be 'Qt6Core.dll, Qt6Gui.dll, Qt6Widgets.dll'
        # software OpenGL, the shader compiler and the WebEngine helper
        foreach ($file in 'd3dcompiler_47.dll', 'opengl32sw.dll', 'QtWebEngineProcess.exe') { Join-Path $dest "dlls\$file" | Should -Exist }
    }

    It 'lays the plugins out the way MO2 loads them and drops the old ones' {
        $dest = Join-Path $script:root 'mo2-ok'
        foreach ($file in 'platforms\qwindows.dll', 'styles\qmodernwindowsstyle.dll', 'dlls\tls\qschannelbackend.dll', 'dlls\imageformats\qwebp.dll') {
            Join-Path $dest $file | Should -Exist
        }
        foreach ($file in 'dlls\imageformats\qold.dll', 'platforms\qold.dll', 'qml\old\qmldir', 'dlls\platforms', 'dlls\tls\qopensslbackend.dll', 'tls\qopensslbackend.dll') {
            Join-Path $dest $file | Should -Not -Exist
        }
        # the qml folder is made again, only with the listed modules
        Join-Path $dest 'qml\QtQuick\qtquick2plugin.dll' | Should -Exist
        Join-Path $dest 'qml\QtQml\Other\ignored.qml' | Should -Not -Exist
    }

    It 'copies the WebEngine resources, the English locale and Qt''s own translations' {
        $dest = Join-Path $script:root 'mo2-ok'
        # A future or patched SDK must retain its own version of the Kazakh index.
        [IO.File]::ReadAllText((Join-Path $dest 'translations\qt_kk.qm')).Trim() | Should -Be 'qt_kk.qm'
        foreach ($file in 'resources\qtwebengine_resources.pak', 'resources\icudtl.dat', 'translations\qtwebengine_locales\en-US.pak', 'translations\qt_de.qm', 'translations\qtbase_es.qm', 'translations\qtmultimedia_pt_BR.qm') {
            Join-Path $dest $file | Should -Exist
        }
        foreach ($file in 'resources\qtwebengine_devtools_resources.debug.pak', 'resources\v8.debug.bin', 'resources\old.debug.pak', 'translations\qtwebengine_locales\de.pak',
            'translations\qt_help_de.qm', 'translations\qtdeclarative_de.qm', 'translations\other.txt') {
            Join-Path $dest $file | Should -Not -Exist
        }
    }

    It 'writes the private assembly manifest of dlls\ naming exactly what is there' {
        $dest = Join-Path $script:root 'mo2-ok'
        $manifest = [IO.File]::ReadAllText((Join-Path $dest 'dlls\dlls.manifest'))
        $manifest | Should -Match '<assemblyIdentity type="win32" name="dlls"'
        $names = @([regex]::Matches($manifest, '<file name="([^"]+)" />') | ForEach-Object { $_.Groups[1].Value })
        $names | Should -Be @(Get-ChildItem (Join-Path $dest 'dlls') -Filter '*.dll' -File | ForEach-Object Name | Sort-Object { $_.ToLowerInvariant() })
        $names | Should -Contain 'Qt6Core.dll'
        $bytes = [IO.File]::ReadAllBytes((Join-Path $dest 'dlls\dlls.manifest'))
        ($bytes[0] -eq 0xEF) | Should -BeFalse -Because 'no BOM'
    }

    It 'refuses a Qt that is not the expected version' {
        $qt = New-Qt 'qt-old' '6.11.0'
        $dumpbin = New-Dumpbin 'tools-old'
        { & $script:script -QtDirectory $qt -Destination (New-Mo2 'mo2-old') -Dumpbin $dumpbin } | Should -Throw '*is Qt 6.11.0, not 6.12.0*'
        # the expected version can be changed
        $dest = New-Mo2 'mo2-old2'
        { & $script:script -QtDirectory $qt -Destination $dest -Dumpbin $dumpbin -ExpectedVersion '6.11.0' 6>$null | Out-Null } | Should -Not -Throw
    }

    It 'refuses a Qt folder without its main files' {
        $qt = New-Qt 'qt-partial'
        Remove-Item (Join-Path $qt 'plugins\platforms\qwindows.dll')
        { & $script:script -QtDirectory $qt -Destination (New-Mo2 'mo2-partial') -Dumpbin (New-Dumpbin 'tools-partial') } | Should -Throw '*has no plugins\platforms\qwindows.dll*'
    }

    It 'stops when dumpbin fails' {
        $qt = New-Qt 'qt-dumpbin'
        $dumpbin = New-Dumpbin 'tools-dumpbin' @("exit`t1")
        { & $script:script -QtDirectory $qt -Destination (New-Mo2 'mo2-dumpbin') -Dumpbin $dumpbin } | Should -Throw '*dumpbin failed on*'
    }
}
