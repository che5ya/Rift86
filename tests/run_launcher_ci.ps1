param([string]$Mode)

$stdout = Join-Path $env:RUNNER_TEMP 'launcher-check-output.txt'
$stderr = Join-Path $env:RUNNER_TEMP 'launcher-check-errors.txt'
$process = Start-Process -FilePath 'build/launcher/Rift86.Launcher.Tests.exe' `
    -ArgumentList @('build', $Mode) -NoNewWindow -PassThru `
    -RedirectStandardOutput $stdout -RedirectStandardError $stderr
$finished = $process.WaitForExit(40000)
if (!$finished) { Stop-Process -Id $process.Id -Force }
$lines = @(Get-Content -LiteralPath $stdout, $stderr)
$lines | Write-Output
$summary = ($lines | Select-Object -Last 10) -join ' | '
if (!$finished) { throw "Launcher check timed out ($Mode). $summary" }
if ($process.ExitCode -ne 0) { throw "Launcher check failed ($Mode). $summary" }
