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
$summary = ($lines | Select-Object -First 25) -join ' | '
if (!$finished -or $process.ExitCode -ne 0) {
    Write-Output "::error title=Launcher check ${Mode}::$summary"
    exit 1
}
