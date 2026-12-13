#Requires -Version 4.0
[CmdletBinding(DefaultParameterSetName = 'Run')]
param(
    [Parameter(Mandatory = $true, ParameterSetName = 'Run')]
    [string]$Queue,
    [Parameter(Mandatory = $true, ParameterSetName = 'Run')]
    [string]$Results,
    [Parameter(Mandatory = $true, ParameterSetName = 'Run')]
    [string]$State,
    [Parameter(Mandatory = $true, ParameterSetName = 'Probe')]
    [switch]$Probe
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$fixture = 'ccb68799e279a5eff7ea39204c0d48914b23a477a0aa83ed63589191920cd083'
$reparsePoint = 1024  # FILE_ATTRIBUTE_REPARSE_POINT
$names = @('rift86-run.exe', 'x86_emu.dll', 'return42.exe')
$jobPattern = '\A[1-9][0-9]{0,18}-[1-9][0-9]{0,5}\z'
$hashPattern = '\A[0-9a-f]{64}\z'

function Get-Sha256($Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Get-BoundedText($Path, $Limit) {
    $file = Get-Item -LiteralPath $Path
    if ($file.PSIsContainer -or ($file.Attributes -band $reparsePoint) -or
        $file.Length -gt $Limit) {
        throw 'Invalid file type or size.'
    }
    [string](Get-Content -LiteralPath $Path -Raw -Encoding UTF8)
}

function Start-FixedProcess($File, $Arguments, $Directory) {
    $process = Start-Process -FilePath $File -ArgumentList $Arguments -WorkingDirectory $Directory `
        -RedirectStandardOutput (Join-Path $Directory 'stdout.txt') `
        -RedirectStandardError (Join-Path $Directory 'stderr.txt') -PassThru
    try {
        Wait-Process -InputObject $process -Timeout 20 -ErrorAction Stop
    } catch {
        if (!$process.HasExited) {
            Stop-Process -InputObject $process -Force -ErrorAction Stop
            Wait-Process -InputObject $process -Timeout 5 -ErrorAction Stop
            return 'timeout'
        }
    }
    if ($null -eq $process.ExitCode) { throw 'Process did not return an exit code.' }
    [int]$process.ExitCode
}

function Test-ApprovedJob($Folder) {
    if ($Folder.Attributes -band $reparsePoint) { throw 'Invalid queue directory.' }
    $job = Get-BoundedText (Join-Path $Folder.FullName 'job.json') 4096 | ConvertFrom-Json
    if ($job.schema -ne 1 -or $job.job -cne $Folder.Name -or $job.test -cne 'return42' -or
        $job.repo -cne 'che5ya/Rift86' -or $job.revision -cnotmatch '\A[0-9a-f]{40}\z' -or
        $job.artifact_sha256 -cnotmatch $hashPattern -or
        $job.files.'return42.exe' -cne $fixture -or $job.expires_epoch -notmatch '\A[0-9]{10}\z') {
        throw 'Invalid approved job.'
    }
    $epoch = (Get-Date -Date '1970-01-01T00:00:00Z').ToUniversalTime()
    $now = ((Get-Date).ToUniversalTime() - $epoch).TotalSeconds
    if ($job.expires_epoch -le $now) { return }
    foreach ($name in $names) {
        if ($job.files.$name -cnotmatch $hashPattern) { throw 'Invalid per-file digest.' }
    }
    $job
}

function Copy-VerifiedFiles($Folder, $Local, $Job) {
    foreach ($name in $names) {
        $source = Join-Path $Folder.FullName $name
        $file = Get-Item -LiteralPath $source
        if ($file.PSIsContainer -or ($file.Attributes -band $reparsePoint) -or
            $file.Length -le 0 -or $file.Length -gt 8388608) {
            throw 'Unexpected payload file.'
        }
        $destination = Join-Path $Local $name
        Copy-Item -LiteralPath $source -Destination $destination
        if ((Get-Sha256 $destination) -cne $Job.files.$name) {
            throw 'Payload SHA-256 did not match the approved job.'
        }
    }
}

function Publish-Result($Local, $JobId) {
    $source = Join-Path $Local 'result.json'
    $targetName = "$JobId.json"
    $target = Join-Path $Results $targetName
    if (Test-Path -LiteralPath $target) { return }
    $temp = Join-Path $Results ('.partial-' + $JobId)
    Copy-Item -LiteralPath $source -Destination $temp -Force
    Rename-Item -LiteralPath $temp -NewName $targetName
}

function Invoke-ApprovedJob($Folder, $Local, $Job, $Windows) {
    $report = @{
        schema = 1; job = $Job.job; test = 'return42'; revision = $Job.revision
        artifact_sha256 = $Job.artifact_sha256; status = 'blocked'; exit_code = $null
        device = 'Surface RT (operator configured)'; architecture = $env:PROCESSOR_ARCHITECTURE
        windows_version = $Windows.CurrentVersion; windows_build = $Windows.CurrentBuildNumber
        powershell = "$($PSVersionTable.PSVersion)"; language_mode = "$($ExecutionContext.SessionState.LanguageMode)"
        stdout = ''; stderr = ''; detail = 'Payload could not be verified'
    }
    try {
        Copy-VerifiedFiles $Folder $Local $Job
        $report.detail = 'Process or output unavailable'
        $exit = Start-FixedProcess (Join-Path $Local 'rift86-run.exe') 'return42.exe' $Local
        if ($exit -eq 'timeout') {
            $report.status = 'timeout'
            $report.detail = 'Process exceeded 20 seconds'
        } else {
            $report.exit_code = $exit
            $report.status = 'failed'
            $report.detail = 'Unexpected exit code or output'
        }
        $report.stdout = Get-BoundedText (Join-Path $Local 'stdout.txt') 1000
        $report.stderr = Get-BoundedText (Join-Path $Local 'stderr.txt') 1000
        if ($exit -eq 0 -and $report.stdout.Trim() -ceq '42' -and $report.stderr -ceq '') {
            $report.status = 'passed'
            $report.detail = 'Printed 42 and exited with code 0'
        }
    } catch {
        Write-Warning $report.detail
    }
    $report.finished_utc = (Get-Date).ToUniversalTime().ToString("yyyy-MM-dd'T'HH:mm:ss'Z'")
    $partial = Join-Path $Local 'result.partial'
    $report | ConvertTo-Json -Compress | Set-Content -LiteralPath $partial -Encoding UTF8
    Rename-Item -LiteralPath $partial -NewName 'result.json'
    Publish-Result $Local $Job.job
    Write-Output "$($Job.job) $($report.status)"
}

$windows = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
if ($Probe) {
    $temp = Join-Path $env:TEMP ('rift86-rt-probe-' + (Get-Random))
    New-Item -Path $temp -ItemType Directory | Out-Null
    try {
        $sample = Join-Path $temp 'sample.json'
        '{"test":"return42"}' | Set-Content -LiteralPath $sample -Encoding UTF8
        $parsed = Get-BoundedText $sample 4096 | ConvertFrom-Json
        $exit = Start-FixedProcess (Join-Path $env:SystemRoot 'System32\where.exe') '/?' $temp
        if ($parsed.test -cne 'return42' -or (Get-Sha256 $sample) -cnotmatch $hashPattern -or $exit -ne 0) {
            throw 'PowerShell capability probe failed.'
        }
        [ordered]@{
            powershell = "$($PSVersionTable.PSVersion)"
            language_mode = "$($ExecutionContext.SessionState.LanguageMode)"
            architecture = $env:PROCESSOR_ARCHITECTURE
            windows_product = $windows.ProductName
            windows_version = $windows.CurrentVersion
            windows_build = $windows.CurrentBuildNumber
            capabilities = 'JSON, SHA-256, redirected process, bounded wait'
        } | ConvertTo-Json
    } finally {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
    return
}

if ($env:PROCESSOR_ARCHITECTURE -cne 'ARM' -or $windows.CurrentVersion -ne '6.3' -or
    $windows.CurrentBuildNumber -ne '9600') { throw 'The runner requires Windows RT 8.1 ARM32.' }
if ($Queue -notmatch '^\\\\[^\\]+\\[^\\]+' -or $Results -notmatch '^\\\\[^\\]+\\[^\\]+' -or
    $State -notmatch '^[a-zA-Z]:\\') { throw 'Use UNC shares and a local runner state directory.' }
if (-not (Test-Path -LiteralPath $State -PathType Container)) { throw 'Create the private state directory first.' }

$lock = Join-Path $State 'active'
New-Item -Path $lock -ItemType Directory | Out-Null
try {
    foreach ($folder in (Get-ChildItem -LiteralPath $Queue -Directory | Sort-Object Name)) {
        if ($folder.Name -cnotmatch $jobPattern) { continue }
        $local = Join-Path $State $folder.Name
        if (Test-Path -LiteralPath $local) {
            if (Test-Path -LiteralPath (Join-Path $local 'result.json')) { Publish-Result $local $folder.Name }
            continue
        }
        try { $job = Test-ApprovedJob $folder } catch {
            Write-Warning "Rejected queue entry $($folder.Name)."
            continue
        }
        if ($null -eq $job) { continue }
        New-Item -Path $local -ItemType Directory | Out-Null
        Invoke-ApprovedJob $folder $local $job $windows
        break
    }
} finally {
    Remove-Item -LiteralPath $lock
}
