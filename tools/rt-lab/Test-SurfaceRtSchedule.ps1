# Exercise installer functions without registering a task or accessing a live SMB share.
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2
$source = Join-Path $PSScriptRoot 'Install-SurfaceRtSchedule.ps1'
$tokens = $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($Source, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
$definitions = $ast.FindAll({param($node) $node -is [System.Management.Automation.Language.FunctionDefinitionAst]}, $false)
. ([scriptblock]::Create(($definitions.Extent.Text -join "`n")))

$testRoot = Join-Path ([IO.Path]::GetTempPath()) ("rift86-schedule-" + [Guid]::NewGuid().ToString('N'))
$null = New-Item -ItemType Directory -Path $testRoot
try {
    $Share = '\\CHESYA-NAS\archives'
    $CheckId = '6ae7f0f0b70945f581300406fd5843ad'
    $taskName = 'Rift86 Surface RT'
    $folder = 'C:\Rift86 & Lab'
    $installer = "$folder\Install-SurfaceRtSchedule.ps1"
    [xml]$xml = New-TaskXml 'S-1-5-21-10-20-30-1001' 'C:\Program Files\PowerShell\7\pwsh.exe' $installer $folder
    $task = $xml.Task
    if ($task.Triggers.TimeTrigger.Repetition.Interval -ne 'PT2M' -or
        $task.Principals.Principal.LogonType -ne 'InteractiveToken' -or
        $task.Principals.Principal.RunLevel -ne 'LeastPrivilege' -or
        $task.Settings.MultipleInstancesPolicy -ne 'IgnoreNew' -or
        $task.Actions.Exec.WorkingDirectory -cne $folder -or
        $task.Actions.Exec.Arguments -cnotlike "*-File `"$installer`" -Scheduled -Share `"$Share`" -CheckId $CheckId") {
        throw 'Task definition was not preserved.'
    }

    $queue = Join-Path $TestRoot 'queue'
    $results = Join-Path $TestRoot 'results'
    $job = '49110527891-1'
    $approved = (New-Item -ItemType Directory -Path (Join-Path $queue $job) -Force).FullName
    $null = New-Item -ItemType Directory -Path $results -Force
    Set-Content -LiteralPath (Join-Path $approved 'job.json') -Value ('{"job":"' + $job + '"}')
    $Scheduled = $true
    $script:mockSmbCode = 0
    $net = { throw 'The scheduled task must never prompt for credentials.' }
    $smbCheck = { $global:LASTEXITCODE = $script:mockSmbCode }
    Confirm-TestConnection
    Write-ScheduledAccessProof
    $proofPath = Join-Path $results "scheduler-$CheckId.json"
    $proof = Get-Content -LiteralPath $proofPath -Raw | ConvertFrom-Json
    if ($proof.nas_account -ne 'rift86-rt' -or $proof.queue_job -ne $job -or -not $proof.queue_read -or $proof.check_id -ne $CheckId) {
        throw 'SMB access proof was incorrect.'
    }
    $original = Get-Content -LiteralPath $proofPath -Raw
    Set-Content -LiteralPath (Join-Path $approved 'job.json') -Value '{"job":"wrong"}'
    Write-ScheduledAccessProof
    if ((Get-Content -LiteralPath $proofPath -Raw) -cne $original) { throw 'Re-running rewrote the access proof.' }
    $CheckId = '85c96111357a4b82ae8bc3adcf5102dd'
    try {
        Write-ScheduledAccessProof
        throw 'Invalid manifest was accepted.'
    } catch {
        if ($_.Exception.Message -cnotmatch 'does not match') { throw }
    }
    foreach ($script:mockSmbCode in 1, 2) {
        try {
            Confirm-TestConnection
            throw 'Unverified SMB connection was accepted.'
        } catch {
            if ($_.Exception.Message -cnotmatch 'cannot verify|another account') { throw }
        }
    }
    Write-Output 'PASS: task settings, verified connection, proof write, retry, invalid manifest, missing or wrong account'
} finally {
    Remove-Item -LiteralPath $testRoot -Recurse
}
