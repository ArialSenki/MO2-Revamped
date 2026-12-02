# Build-PythonRuntimeOverlay.ps1 run whole, with a stand-in for python.exe (the helper script it calls is not run).
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    $script:script = Join-Path $script:InstallerDir 'Build-PythonRuntimeOverlay.ps1'
    $script:root = New-TestFolder 'overlay'
    $script:fake = New-FakeToolSource $script:root

    function New-Inputs {
        param([string]$Name, [string[]]$Config = @())
        $base = Join-Path $script:root $Name
        New-FakeTool $script:fake (Join-Path $base 'build\python.exe') $Config
        Write-TestFile (Join-Path $base 'build\python312.dll')
        foreach ($folder in 'source', 'plugin', 'ssl') { New-Item -ItemType Directory -Force -Path (Join-Path $base $folder) | Out-Null }
        return $base
    }
    function Invoke-Overlay {
        param([string]$Base, [string]$Output = (Join-Path $Base 'out'), [hashtable]$Extra = @{})
        & $script:script -PythonSourceDirectory "$Base\source\" -PythonBuildDirectory "$Base\build" -BasePluginPythonDirectory "$Base\plugin" `
            -OpenSslExtensionDirectory "$Base\ssl" -OutputDirectory $Output @Extra
    }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Build-PythonRuntimeOverlay.ps1' {
    It 'runs the helper with every folder and the OpenSSL version, with PYTHONHOME of the source, and restores the environment' {
        $base = New-Inputs 'ok'
        $env:PYTHONHOME = 'before-home'
        $env:PYTHONPATH = 'before-path'
        try {
            Invoke-Overlay $base
            $call = (Get-FakeToolCalls (Join-Path $base 'build\python.exe'))[0]
            $call | Should -Match 'build_python_runtime_overlay\.py --python-source .*\\source --python-build .*\\build --base-plugin-python .*\\plugin --openssl-extension-directory .*\\ssl --output .*\\out --openssl-version 3\.5\.9'
            $call | Should -Match 'PYTHONHOME=.*\\source PYTHONPATH=.*\\source\\Lib'
            $env:PYTHONHOME | Should -Be 'before-home'
            $env:PYTHONPATH | Should -Be 'before-path'
        } finally {
            Remove-Item Env:PYTHONHOME, Env:PYTHONPATH -ErrorAction SilentlyContinue
        }
        Join-Path $base 'out' | Should -Exist
    }

    It 'passes another OpenSSL version on and takes an empty output folder' {
        $base = New-Inputs 'empty'
        New-Item -ItemType Directory -Force -Path (Join-Path $base 'out') | Out-Null
        Invoke-Overlay $base -Extra @{ OpenSslVersion = '3.6.0' }
        (Get-FakeToolCalls (Join-Path $base 'build\python.exe'))[0] | Should -Match '--openssl-version 3\.6\.0'
    }

    It 'reports the helper''s failure and still restores the environment' {
        $base = New-Inputs 'fails' @("exit`t3")
        { Invoke-Overlay $base } | Should -Throw '*failed with exit code 3*'
        $env:PYTHONHOME | Should -BeNullOrEmpty
    }

    It 'refuses a missing input file or folder' {
        $base = New-Inputs 'nopython'
        Remove-Item (Join-Path $base 'build\python312.dll')
        { Invoke-Overlay $base } | Should -Throw '*Required Python overlay input was not found*python312.dll*'
        $base = New-Inputs 'nofolder'
        Remove-Item (Join-Path $base 'ssl')
        { Invoke-Overlay $base } | Should -Throw '*Required Python overlay directory was not found*'
    }

    It 'refuses an output folder that already has something in it' {
        $base = New-Inputs 'busy'
        Write-TestFile (Join-Path $base 'out\old.txt')
        { Invoke-Overlay $base } | Should -Throw '*must be new or empty*'
        (Get-FakeToolCalls (Join-Path $base 'build\python.exe')).Count | Should -Be 0
    }
}
