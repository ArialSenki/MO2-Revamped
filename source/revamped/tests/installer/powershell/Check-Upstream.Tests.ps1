# Check-Upstream.ps1 run whole, with GitHub, PyPI and the GitHub CLI answered by stand-ins (no network).
BeforeAll {
    . (Join-Path $PSScriptRoot 'harness.ps1')
    $script:script = Join-Path $script:InstallerDir 'Check-Upstream.ps1'
    $script:root = New-TestFolder 'upstream'
    $script:fake = New-FakeToolSource $script:root

    $script:commit = {
        param($sha, $message, $date)
        [pscustomobject]@{ sha = $sha; commit = [pscustomobject]@{ message = $message; committer = [pscustomobject]@{ date = $date } } }
    }
    $global:Mo2rNewer = & $script:commit 'bbbbbbbbbbbbbbbb' "Fix a crash`nwith a longer description" '2026-02-01T10:00:00Z'
    $global:Mo2rOlder = & $script:commit 'aaaaaaaaaaaaaaaa' 'Support a new game version' '2025-12-01T10:00:00Z'

    # the answers of GitHub's and PyPI's REST APIs
    function Use-FakeWeb {
        Mock Get-Command { $null } -ParameterFilter { $Name -eq 'gh' }
        Mock Start-Sleep { }
        Mock Invoke-RestMethod {
            $u = [string]$Uri
            if ($u -match 'pypi\.org/pypi/(?<name>[^/]+)/json') {
                if ($Matches.name -eq 'PyQt6-sip') { throw 'no answer from PyPI' }
                return [pscustomobject]@{ info = [pscustomobject]@{ version = '6.99.0' } }
            }
            if ($u -match 'modorganizer-nxmhandler') { throw 'rate limited' }
            if ($u -match 'modorganizer-basic_games/commits') { throw 'rate limited' }
            if ($u -match '/releases/latest') {
                if ($u -match 'libloot') { throw 'no release' }
                return [pscustomobject]@{ tag_name = 'v9.9'; published_at = '2026-01-02T00:00:00Z' }
            }
            if ($u -match '/compare/') {
                if ($u -match 'ModOrganizer2/usvfs/') { return [pscustomobject]@{ commits = @(); ahead_by = 0; files = @() } }
                return [pscustomobject]@{ commits = @($global:Mo2rOlder, $global:Mo2rNewer); ahead_by = 120; files = @(1, 2, 3) }
            }
            if ($u -match '/commits\?') { return @($global:Mo2rNewer, $global:Mo2rOlder) }
            return [pscustomobject]@{ default_branch = 'trunk'; archived = ($u -match 'game_gamebryo|modorganizer-installer_wizard') }
        }
    }
}

AfterAll {
    Remove-Item -LiteralPath $script:root -Recurse -Force -ErrorAction SilentlyContinue
}

Describe 'Check-Upstream.ps1 without the GitHub CLI' {
    BeforeAll {
        Use-FakeWeb
        $script:report = Join-Path $script:root 'report.md'
        $script:output = & $script:script -Report $script:report *>&1 | ForEach-Object { "$_" }
        $script:text = [IO.File]::ReadAllText($script:report)
    }

    It 'lists the sources that moved, newest summary first, with their commits' {
        $script:text | Should -Match '(?m)^# Upstream changes since the sources in this repository'
        $script:text | Should -Match '\| organizer \| 120 \| 3 \| trunk \|'
        $script:text | Should -Match '(?m)^## organizer \(ModOrganizer2/modorganizer, trunk\)'
        $script:text | Should -Match '- 2026-02-01 `bbbbbbb` Fix a crash'
        $script:text | Should -Not -Match 'with a longer description'
        $script:text | Should -Match 'commits after `v2\.5\.2`, 3 files changed\. Compare: https://github\.com/ModOrganizer2/modorganizer/compare/v2\.5\.2\.\.\.trunk'
        $script:text | Should -Match 'GitHub lists the first 2; see the compare link for the rest'
    }

    It 'lists the repositories without a common commit by date and marks the archived ones' {
        $script:text | Should -Match '2 commits since the 2\.5\.2 release \(2024-08-04\)\. History: https://github\.com/ModOrganizer2/modorganizer-game_bethesda/commits/trunk'
        $script:text | Should -Match '\| installer_wizard \| 2 \| - \| trunk \(archived\) \|'
        # oldest first inside one repository
        $first = $script:text.IndexOf('2025-12-01 `aaaaaaa`')
        $second = $script:text.IndexOf('2026-02-01 `bbbbbbb`', $first)
        $first | Should -BeGreaterThan 0
        $second | Should -BeGreaterThan $first
    }

    It 'drops a source with no commits from the details and names the ones it could not read' {
        $script:text | Should -Match '\| usvfs \| 0 \|'
        $script:text | Should -Not -Match '## usvfs'
        $script:text | Should -Match 'Could not be read: nxmhandler, basic_games\.'
    }

    It 'compares the third-party components with their latest releases and PyPI' {
        $script:text | Should -Match '\| 7-Zip \| 26\.06 \| v9\.9 \(2026-01-02\) \|'
        $script:text | Should -Match '\| libloot \| 0\.29\.7 \| not found \|'
        $script:text | Should -Match '\| PyQt6 \| 6\.12\.0 \| 6\.99\.0 \|'
        $script:text | Should -Match '\| PyQt6-sip \| 13\.13\.0 \| not found \|'
    }

    It 'tells where the report went and how many sources have commits after ours' {
        ($script:output -join "`n") | Should -Match "Report written to $([regex]::Escape($script:report))"
        ($script:output -join "`n") | Should -Match '\d+ of \d+ sources have commits after ours; 2 could not be read\.'
        Should -Invoke Start-Sleep -Times 1 -Exactly:$false -Scope Describe
    }

    It 'lists only the commits after -Since' {
        $report = Join-Path $script:root 'since.md'
        $null = & $script:script -Report $report -Since '2026-01-15' *>&1
        $text = [IO.File]::ReadAllText($report)
        $text | Should -Match 'commits after 2026-01-15\.'
        $text | Should -Match '`bbbbbbb`'
        $text | Should -Not -Match '`aaaaaaa`'
        $text | Should -Not -Match 'see the compare link for the rest'
        $report2 = Join-Path $script:root 'since2.md'
        $null = & $script:script -Report $report2 -Since '2099-01-01' *>&1
        [IO.File]::ReadAllText($report2) | Should -Not -Match '(?m)^## (?!Third-party)'
    }

    It 'prints the report when no file is asked for' {
        $lines = & $script:script *>&1 | ForEach-Object { "$_" }
        ($lines -join "`n") | Should -Match 'Upstream changes since the sources in this repository'
        ($lines -join "`n") | Should -Not -Match 'Report written to'
    }
}

Describe 'Check-Upstream.ps1 with the GitHub CLI' {
    BeforeAll {
        Use-FakeWeb
        $global:Mo2rGh = Join-Path $script:root 'gh\gh.exe'
        $json = '{"default_branch":"main","archived":false,"commits":[{"sha":"cccccccccccc","commit":{"message":"From gh","committer":{"date":"2026-03-01T00:00:00Z"}}}],"ahead_by":1,"files":[{}],"commit":{"message":"From gh","committer":{"date":"2026-03-01T00:00:00Z"}},"sha":"cccccccccccc","tag_name":"v1","published_at":"2026-03-01T00:00:00Z"}'
        New-FakeTool $script:fake $global:Mo2rGh @("*`t$json")
        Mock Get-Command { [pscustomobject]@{ Source = $global:Mo2rGh } } -ParameterFilter { $Name -eq 'gh' }
    }

    It 'reads GitHub through gh when it is signed in' {
        $report = Join-Path $script:root 'gh.md'
        $null = & $script:script -Report $report *>&1
        [IO.File]::ReadAllText($report) | Should -Match 'From gh'
        $calls = Get-FakeToolCalls $global:Mo2rGh
        $calls[0] | Should -Match '^auth status'
        $calls | Where-Object { $_ -match '^api -H Accept: application/vnd\.github\+json repos/' } | Should -Not -BeNullOrEmpty
        Should -Invoke Invoke-RestMethod -ParameterFilter { $Uri -match 'api\.github\.com' } -Times 0 -Exactly
    }

    It 'treats a failing gh call like a failed read' {
        New-FakeTool $script:fake $global:Mo2rGh @("exit`t1", "exit:status`t0")
        $report = Join-Path $script:root 'gh-fails.md'
        $output = & $script:script -Report $report *>&1 | ForEach-Object { "$_" }
        ($output -join "`n") | Should -Match '0 of 0 sources have commits after ours; \d+ could not be read\.'
    }

    It 'goes back to the public API when gh is not signed in' {
        New-FakeTool $script:fake $global:Mo2rGh @("exit`t1")
        $report = Join-Path $script:root 'gh-out.md'
        $null = & $script:script -Report $report *>&1
        [IO.File]::ReadAllText($report) | Should -Match 'Fix a crash'
        Should -Invoke Invoke-RestMethod -ParameterFilter { $Uri -match 'api\.github\.com' } -Times 1 -Exactly:$false
    }
}
