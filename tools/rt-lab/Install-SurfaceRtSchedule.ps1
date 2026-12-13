#Requires -Version 7.1
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('\A\\\\[A-Za-z0-9][A-Za-z0-9.-]*\\archives\z')]
    [string]$Share,
    [Parameter(Mandatory = $true)]
    [ValidatePattern('\A[0-9a-f]{32}\z')]
    [string]$CheckId,
    [switch]$Scheduled
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$taskName = 'Rift86 Surface RT'
$lab = "$Share\rift86\rt-lab"
$queue = "$lab\queue"
$results = "$lab\results"
$state = Join-Path $env:LOCALAPPDATA 'Rift86LabState'
$tools = Join-Path $env:LOCALAPPDATA 'Rift86Lab'
$runner = Join-Path $tools 'Run-SurfaceRtSmoke.ps1'
$smbCheck = Join-Path $PSScriptRoot 'Rift86RtSmbCheck.exe'
$system = Join-Path $env:SystemRoot 'System32'
$net = Join-Path $system 'net.exe'
$schtasks = Join-Path $system 'schtasks.exe'

function Confirm-TestConnection {
    # Touch attributes to allow Windows to restore a saved connection, then verify the SMB identity.
    $null = Get-Item -LiteralPath $queue -ErrorAction SilentlyContinue
    $null = & $smbCheck $Share
    if ($LASTEXITCODE -eq 0) { return }
    if ($LASTEXITCODE -eq 2) {
        throw 'This NAS address is connected with another account. Use a different verified NAS address or a separate Windows sign-in for the test account.'
    }
    if ($Scheduled) { throw 'The scheduled task cannot verify an SMB connection as rift86-rt.' }

    Write-Host 'Enter the NAS password for rift86-rt at the Windows prompt.'
    & $net use $Share '*' '/user:rift86-rt' '/persistent:no'
    if ($LASTEXITCODE -ne 0) { throw 'Windows could not connect to the NAS as rift86-rt.' }
    & $smbCheck $Share
    if ($LASTEXITCODE -ne 0) { throw 'Windows did not confirm the NAS connection as rift86-rt.' }
}

function Write-ScheduledAccessProof {
    $name = "scheduler-$CheckId.json"
    if (Test-Path -LiteralPath (Join-Path $results $name)) { return }

    $jobs = @(Get-ChildItem -LiteralPath $queue -Directory | Where-Object Name -Match '\A[0-9]{1,19}-[0-9]{1,4}\z')
    $jobId = $null
    if ($jobs.Count -gt 0) {
        $manifest = Get-Item -LiteralPath (Join-Path $jobs[0].FullName 'job.json')
        if ($manifest.Length -gt 4096 -or ($manifest.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Invalid approval manifest during the scheduled access check.'
        }
        $jobId = (Get-Content -LiteralPath $manifest.FullName -Raw | ConvertFrom-Json).job
        if ($jobId -cne $jobs[0].Name) { throw 'The queue approval does not match its directory.' }
    }

    $proof = [ordered]@{
        schema = 1
        check_id = $CheckId
        task = $taskName
        nas_account = 'rift86-rt'
        queue_read = $true
        queue_job = $jobId
        powershell = "$($PSVersionTable.PSVersion)"
        finished_utc = [DateTime]::UtcNow.ToString("yyyy-MM-dd'T'HH:mm:ss'Z'")
    } | ConvertTo-Json -Compress
    $partial = Join-Path $results ".partial-scheduler-$CheckId"
    Set-Content -LiteralPath $partial -Value $proof -Encoding utf8
    Rename-Item -LiteralPath $partial -NewName $name
}

function New-TaskXml($UserSid, $PowerShellPath, $InstallerPath, $WorkingDirectory) {
    $pwsh = [Security.SecurityElement]::Escape($PowerShellPath)
    $arguments = '-NoLogo -NoProfile -NonInteractive -WindowStyle Hidden -File "{0}" -Scheduled -Share "{1}" -CheckId {2}' -f $InstallerPath, $Share, $CheckId
    $arguments = [Security.SecurityElement]::Escape($arguments)
    $directory = [Security.SecurityElement]::Escape($WorkingDirectory)
    $start = (Get-Date).AddMinutes(2).ToString('yyyy-MM-ddTHH:mm:ss', [Globalization.CultureInfo]::InvariantCulture)
    @"
<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo><Description>Run approved Rift86 tests while this Surface RT user is signed in.</Description></RegistrationInfo>
  <Triggers><TimeTrigger><StartBoundary>$start</StartBoundary><Repetition><Interval>PT2M</Interval></Repetition></TimeTrigger></Triggers>
  <Principals><Principal id="Runner"><UserId>$UserSid</UserId><LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>
  <Settings>
    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <StartWhenAvailable>true</StartWhenAvailable>
    <ExecutionTimeLimit>PT10M</ExecutionTimeLimit>
  </Settings>
  <Actions Context="Runner"><Exec><Command>$pwsh</Command><Arguments>$arguments</Arguments><WorkingDirectory>$directory</WorkingDirectory></Exec></Actions>
</Task>
"@
}

$windows = Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
if ($env:PROCESSOR_ARCHITECTURE -cne 'ARM' -or $windows.CurrentVersion -ne '6.3' -or
    $windows.CurrentBuildNumber -ne '9600') { throw 'This installer requires Windows RT 8.1 ARM32.' }
if (-not (Test-Path -LiteralPath $runner -PathType Leaf) -or
    -not (Test-Path -LiteralPath $smbCheck -PathType Leaf)) { throw 'Install the Rift86 runner and SMB verifier locally first.' }

if ($Scheduled) {
    try {
        Confirm-TestConnection
        Write-ScheduledAccessProof
        & $runner -Queue $queue -Results $results -State $state
    } catch {
        Set-Content -LiteralPath (Join-Path $state 'scheduler-error.txt') -Value $_.Exception.Message
        throw
    }
    return
}

Confirm-TestConnection
$null = New-Item -ItemType Directory -Path $state -Force
$taskFile = Join-Path $state "scheduler-$CheckId.xml"
try {
    $sid = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    New-TaskXml $sid (Join-Path $PSHOME 'pwsh.exe') $PSCommandPath $PSScriptRoot |
        Set-Content -LiteralPath $taskFile -Encoding Unicode
    & $schtasks /Create /TN $taskName /XML $taskFile /F
    if ($LASTEXITCODE -ne 0) { throw 'Task Scheduler did not register the Rift86 task.' }
    & $schtasks /Run /TN $taskName
    if ($LASTEXITCODE -ne 0) { throw 'The task was registered but Task Scheduler could not start it immediately.' }
    Write-Output "Waiting for NAS proof scheduler-$CheckId.json"
} finally {
    Remove-Item -LiteralPath $taskFile -ErrorAction SilentlyContinue
}
