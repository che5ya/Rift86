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

function Test-UsabilityOrigin([string] $kit, [string] $runtime) {
    if ($runtime -cnotmatch '^Rift86 [0-9a-f]{40}$' -or $kit -match '^(\\\\|//)') { return $false }
    $info = Join-Path $kit 'build-info.txt'
    if (Test-Path -LiteralPath $info -PathType Leaf) {
        $header = @(Get-Content -LiteralPath $info -TotalCount 3 -ErrorAction SilentlyContinue)
        return $header.Count -eq 3 -and $header[0] -ceq $runtime -and
            $header[1] -cmatch '^Launcher [0-9a-f]{40}$' -and $header[2] -cmatch '^Manual trial: 7-Zip '
    }
    # The old archive's name can still identify the trial if its folder was removed.
    return (Split-Path -Leaf $kit) -match '^Rift86-SurfaceRT-Usability-[0-9a-f]{7}$'
}

function Find-HistoricalUsabilityRuns([string] $relativePath, $runs) {
    $leaf = Split-Path -Leaf $relativePath
    $appFolder = Split-Path -Parent $relativePath
    foreach ($run in $runs) {
        $exe = [string] $run.Options.Executable
        if (!$exe -or (Split-Path -Leaf $exe) -ine $leaf) { continue }
        $folder = Split-Path -Parent $exe
        if (!$folder -or (Split-Path -Leaf $folder) -ine $appFolder) { continue }
        $kit = Split-Path -Parent $folder
        if ($kit -and (Test-UsabilityOrigin $kit $run.Runtime)) { $run }
    }
}

function Format-UsabilityExit($record) {
    $node = $record.SelectSingleNode('ExitCode')
    if ($node -and $node.InnerText) { return $node.InnerText }
    return 'unknown'
}

function Format-UsabilityRunStatus($matching) {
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

function Get-UsabilityDiagnostics([string] $kit, $runs, [switch] $AcrossPackages) {
    $archiveText = [string][char]0xd55c + [char]0xae00 + '.txt'
    $trials = @(
        @{Name='7-Zip'; Exe='7zip\7za.exe'; Arguments=@(
            ('a -t7z -y -bd -mmt=1 -mx=1 trial.7z "{0}" nested' -f $archiveText),
            'x -y -bd -oextracted trial.7z')}
        @{Name='Notepad2'; Exe='Notepad2\Notepad2.exe'; Arguments=@('sample.txt', '"sample.txt"')}
        @{Name='SumatraPDF'; Exe='SumatraPDF\SumatraPDF.exe'; Arguments=@('-appdata settings -lang en -page 1 -view "single page" -zoom 100 "Rift86-pages.pdf"', '-restrict -appdata settings -lang en -page 1 -view "single page" -zoom 100 "Rift86-pages.pdf"')}
    )
    foreach ($app in $trials) {
        $matching = if ($AcrossPackages) {
            @(Find-HistoricalUsabilityRuns $app.Exe $runs | Select-Object -First 3)
        } else {
            @(Find-UsabilityRuns $kit $app.Exe $runs | Select-Object -First 3)
        }
        if ($matching.Count -eq 0) {
            $scope = if ($AcrossPackages) { 'in the usability trial history' } else { 'in this folder' }
            "[$($app.Name)-diagnostic] no run $scope"
            continue
        }
        $index = 0
        foreach ($run in $matching) {
            ++$index
            $options = $run.Options
            $folder = Split-Path -Parent ([string] $options.Executable)
            $runKit = Split-Path -Parent $folder
            $arguments = ([string] $options.Arguments).Trim()
            $argumentMode = if (!$arguments) { 'missing' } elseif ($arguments -cin $app.Arguments) { 'guide' } else { 'different' }
            $work = if ($options.WorkingFolder -ieq $folder) { 'app-folder' } elseif ($options.WorkingFolder -ieq $runKit) { 'kit-root' } else { 'other' }
            $steps = if (!$options.StepLimit -or $options.StepLimit -eq '0') { 'default' } else { $options.StepLimit }
            $revision = if ($run.Runtime -cmatch '^Rift86 ([0-9a-f]{40})$') { $Matches[1] } else { 'unknown' }
            "[$($app.Name)-diagnostic $index] state=$($run.State) exit=$(Format-UsabilityExit $run) cwd=$work args=$argumentMode max-steps=$steps trace=$($options.Trace) runtime=$revision"
            if ($run.State -eq 'Failed') { '  ' + (Get-UsabilityError $run) }
        }
    }
}

if ($DiagnosticsOnly) {
    $ErrorActionPreference = 'Stop'
    $kit = $PSScriptRoot
    $report = @(
        'Rift86 diagnostics from saved usability trial history'
        'OS: ' + [Environment]::OSVersion.Version
        'Architecture: ' + $env:PROCESSOR_ARCHITECTURE
        Get-UsabilityDiagnostics $kit @(Read-UsabilityRuns) -AcrossPackages
    )
    $report | Set-Content -LiteralPath (Join-Path $kit 'diagnostics.txt') -Encoding UTF8
    $report | Write-Output
}
