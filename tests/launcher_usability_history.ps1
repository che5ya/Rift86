param([switch] $DiagnosticsOnly)

function Read-UsabilityRuns {
    $path = Join-Path $env:LOCALAPPDATA 'Rift86\history.xml'
    if (Test-Path -LiteralPath $path -PathType Leaf) {
        [xml] $history = Get-Content -LiteralPath $path -Raw -Encoding UTF8
        $history.ArrayOfRunRecord.RunRecord
    }
}

function Find-UsabilityRuns([string] $kit, [string] $relativePath, $runs) {
    $path = Join-Path $kit $relativePath
    $runs | Where-Object { $_ -and $_.Options.Executable -ieq $path }
}

function Format-UsabilityExit($record) {
    $node = $record.SelectSingleNode('ExitCode')
    if ($node -and $node.InnerText) { return $node.InnerText }
    return 'unknown'
}

function Get-UsabilityRunStatus([string] $kit, [string] $relativePath, $runs) {
    $matching = @(Find-UsabilityRuns $kit $relativePath $runs)
    if ($matching.Count -eq 0) { return 'no launcher run recorded' }
    $latest = $matching[0]
    return "runs=$($matching.Count) last=$($latest.State) exit=$(Format-UsabilityExit $latest)"
}

function Get-UsabilityError($record) {
    $text = ([string] $record.Error -split '[\r\n]', 2)[0]
    # The recognized runtime errors contain guest instructions or import names.
    # A host exception or a file-I/O error can include a private system path.
    if ($text -cmatch '^(Guest execution: |PE32 load: |Windows loader error 0x[0-9A-F]{8}$)') { return $text }
    if ($text -cmatch '^Cannot ([^:]+)') { return 'Cannot ' + $Matches[1] }
    if ($text -cmatch '^Usage: rift86-run ') { return 'Rift86 rejected the runner arguments' }
    if ($text) { return 'Other error (original message kept in local launcher history)' }
    return 'No diagnostic recorded'
}

function Get-UsabilityDiagnostics([string] $kit, $runs) {
    $trials = @(
        @{Name='Notepad2'; Exe='Notepad2\Notepad2.exe'; Arguments=@('sample.txt', '"sample.txt"')}
        @{Name='SumatraPDF'; Exe='SumatraPDF\SumatraPDF.exe'; Arguments=@('-restrict -appdata settings -lang en -page 1 -view "single page" -zoom 100 "Rift86-pages.pdf"')}
    )
    foreach ($app in $trials) {
        $matching = @(Find-UsabilityRuns $kit $app.Exe $runs)
        if ($matching.Count -eq 0) {
            "[$($app.Name)-diagnostic] no run in this folder"
            continue
        }
        $folder = Split-Path -Parent (Join-Path $kit $app.Exe)
        $index = 0
        foreach ($run in ($matching | Select-Object -First 3)) {
            ++$index
            $options = $run.Options
            $arguments = ([string] $options.Arguments).Trim()
            $argumentMode = if (!$arguments) { 'missing' } elseif ($arguments -cin $app.Arguments) { 'guide' } else { 'different' }
            $work = if ($options.WorkingFolder -ieq $folder) { 'app-folder' } elseif ($options.WorkingFolder -ieq $kit) { 'kit-root' } else { 'other' }
            $steps = if (!$options.StepLimit -or $options.StepLimit -eq '0') { 'default' } else { $options.StepLimit }
            "[$($app.Name)-diagnostic $index] state=$($run.State) exit=$(Format-UsabilityExit $run) cwd=$work args=$argumentMode max-steps=$steps trace=$($options.Trace)"
            if ($run.State -eq 'Failed') { '  ' + (Get-UsabilityError $run) }
        }
    }
}

if ($DiagnosticsOnly) {
    $ErrorActionPreference = 'Stop'
    $kit = $PSScriptRoot
    $report = @(
        Get-Content -LiteralPath (Join-Path $kit 'build-info.txt')
        'OS: ' + [Environment]::OSVersion.Version
        'Architecture: ' + $env:PROCESSOR_ARCHITECTURE
        Get-UsabilityDiagnostics $kit @(Read-UsabilityRuns)
    )
    $report | Set-Content -LiteralPath (Join-Path $kit 'diagnostics.txt') -Encoding UTF8
    $report | Write-Output
}
