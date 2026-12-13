param([string] $Collector = (Join-Path $PSScriptRoot 'launcher_usability_history.ps1'))

$ErrorActionPreference = 'Stop'
$trial = Join-Path ([IO.Path]::GetTempPath()) ('rift86-diagnostics-' + [Guid]::NewGuid().ToString('N'))
$previousProfile = $env:LOCALAPPDATA
$env:LOCALAPPDATA = Join-Path $trial 'profile'
$historical = Join-Path $trial 'Renamed first kit'
$removedKit = Join-Path $trial 'Rift86-SurfaceRT-Usability-ee37bab'
$fresh = Join-Path $trial 'Rift86-SurfaceRT-Usability-0067e23'
$standalone = Join-Path $trial 'Diagnostics only'
$oldRuntime = 'Rift86 284057b48851088aa0cd7670a2eebf66bd22f81e'
$freshRuntime = 'Rift86 0067e23a5195d04494fa9de8be83a82949a9c048'
$launcher = 'Launcher 7043baad98e012e14594300ef8e5081737d014e9'
$marker = 'Manual trial: 7-Zip 25.01, Notepad2 4.2.25, SumatraPDF 3.1.2'

function Add-XmlValue($parent, [string] $name, [string] $value) {
    $node = $parent.OwnerDocument.CreateElement($name)
    $node.InnerText = $value
    [void] $parent.AppendChild($node)
    return $node
}

function Add-RecordedRun([string] $kit, [string] $app, [string] $runtime, [string] $reason,
                         [string] $executable = "$app.exe") {
    $options = Add-XmlValue (Add-XmlValue $history.DocumentElement 'RunRecord' '') 'Options' ''
    $exe = Join-Path $kit "$app/$executable"
    [void] (Add-XmlValue $options 'Executable' $exe)
    [void] (Add-XmlValue $options 'WorkingFolder' (Split-Path -Parent $exe))
    [void] (Add-XmlValue $options 'StepLimit' '20000000')
    [void] (Add-XmlValue $options 'Trace' 'true')
    [void] (Add-XmlValue $options.ParentNode 'Runtime' $runtime)
    [void] (Add-XmlValue $options.ParentNode 'State' 'Failed')
    [void] (Add-XmlValue $options.ParentNode 'ExitCode' '1')
    [void] (Add-XmlValue $options.ParentNode 'Error' $reason)
}

try {
    $historyRoot = Join-Path $env:LOCALAPPDATA 'Rift86'
    $historical, $fresh, $standalone, $historyRoot | ForEach-Object { [void] (New-Item -ItemType Directory -Path $_ -Force) }
    @($oldRuntime, $launcher, $marker) | Set-Content -LiteralPath (Join-Path $historical 'build-info.txt')
    @($freshRuntime, $launcher, $marker) | Set-Content -LiteralPath (Join-Path $fresh 'build-info.txt')
    [xml] $history = '<ArrayOfRunRecord />'
    Add-RecordedRun (Join-Path $trial 'Personal application') 'SumatraPDF' $oldRuntime 'Guest execution: private history marker'
    Add-RecordedRun $historical 'Notepad2' $oldRuntime 'Guest execution: unsupported call KERNEL32.dll!SearchPathW'
    Add-RecordedRun $removedKit 'SumatraPDF' $oldRuntime 'Guest execution: instruction limit reached'
    Add-RecordedRun $removedKit '7zip' $oldRuntime 'Guest execution: archive test marker' '7za.exe'
    $history.Save((Join-Path $historyRoot 'history.xml'))

    foreach ($location in @($fresh, $standalone)) {
        $script = Join-Path $location 'launcher_usability_history.ps1'
        Copy-Item -LiteralPath $Collector -Destination $script
        & $script -DiagnosticsOnly | Out-Null
        $report = Get-Content -LiteralPath (Join-Path $location 'diagnostics.txt') -Raw
        if ($report -cnotmatch 'unsupported call KERNEL32.dll!SearchPathW' -or
            $report -cnotmatch 'instruction limit reached' -or $report -cnotmatch 'runtime=284057b' -or
            $report -cnotmatch '(?s)\[7-Zip-diagnostic 1\].*archive test marker') {
            throw 'Missing earlier trial diagnostics when collecting from a new folder.'
        }
        if ($report -match 'private history marker|Personal application|Renamed first kit') {
            throw 'The report exposes an unrelated record or a local path.'
        }
    }

    . $Collector
    $current = Get-UsabilityDiagnostics $fresh @(Read-UsabilityRuns)
    if (@($current | Where-Object { $_ -match 'no run in this folder' }).Count -ne 3) {
        throw 'The regular usability report must keep its current-kit scope.'
    }
    Write-Output 'PASS: prior trial history from a new or standalone folder, current-kit scope, and path privacy'

    $reportScript = Join-Path $fresh 'launcher_usability_report.ps1'
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'launcher_usability_report.ps1') -Destination $reportScript
    '{}' | Set-Content -LiteralPath (Join-Path $fresh 'usability-inputs.json')
    $editorFolder = Join-Path $fresh 'Notepad2'
    [void] (New-Item -ItemType Directory -Path $editorFolder)
    'An unedited sample' | Set-Content -LiteralPath (Join-Path $editorFolder 'sample.txt')
    $results = @(& $reportScript -PdfResult S)
    if ('[notepad2-save] SKIPPED (no launcher run)' -cnotin $results -or
        '[7zip-create] SKIPPED (no launcher run)' -cnotin $results -or
        '[sumatrapdf-file-open] SKIPPED' -cnotin $results) {
        throw 'The collector must mark untested workflows as skipped.'
    }
    @{editorSaved = 'valid synthetic digest'; editorSavedAscii = 'alternate synthetic digest'} |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $fresh 'usability-inputs.json')
    Add-RecordedRun $fresh 'Notepad2' $freshRuntime 'Guest execution: test marker'
    $history.Save((Join-Path $historyRoot 'history.xml'))
    $results = @(& $reportScript -PdfResult y -PdfFileOpenResult n)
    if ('[notepad2-save] FAIL (content mismatch)' -cnotin $results) {
        throw 'A recorded editor run must still report unsaved content.'
    }
    if ('[sumatrapdf-visual] PASS (user observation)' -cnotin $results -or
        '[sumatrapdf-file-open] FAIL (user observation)' -cnotin $results) {
        throw 'PDF viewing and file opening must report separate user observations.'
    }
    Write-Output 'PASS: skipped workflows, editor output mismatch, and independent PDF observations'
} finally {
    $env:LOCALAPPDATA = $previousProfile
    if (Test-Path -LiteralPath $trial) { Remove-Item -LiteralPath $trial -Recurse -Force }
}
