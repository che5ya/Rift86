param([ValidateSet('Y', 'N', 'S')][string] $PdfResult)

$ErrorActionPreference = 'Stop'
$kit = $PSScriptRoot
$checks = Get-Content -LiteralPath (Join-Path $kit 'usability-inputs.json') -Raw | ConvertFrom-Json
. (Join-Path $kit 'launcher_usability_history.ps1')

function Test-Digest([string] $relativePath, [string[]] $expected) {
    $path = Join-Path $kit $relativePath
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return 'MISSING' }
    $stream = [IO.File]::OpenRead($path)
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '')
        if ($expected -contains $digest) { return 'PASS' }
        return 'FAIL (content mismatch)'
    } finally {
        $sha.Dispose()
        $stream.Dispose()
    }
}

function Test-Archive {
    $path = Join-Path $kit '7zip\trial.7z'
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return 'MISSING' }
    $reader = New-Object IO.BinaryReader ([IO.File]::OpenRead($path))
    try {
        if ([BitConverter]::ToString($reader.ReadBytes(6)) -eq '37-7A-BC-AF-27-1C') { return 'PASS' }
        return 'FAIL (invalid 7z signature)'
    } finally { $reader.Dispose() }
}

if (!$PdfResult) {
    do {
        $answer = (Read-Host 'PDF: pages 1-3, 200% zoom, close and reopen all worked? Y=pass N=problem S=not tried').Trim()
    } until ($answer -in @('Y', 'N', 'S'))
    $PdfResult = $answer
}

$runs = @(Read-UsabilityRuns)
$visual = @{Y='PASS (user observation)'; N='FAIL (user observation)'; S='SKIPPED'}[$PdfResult.ToUpperInvariant()]
$report = @(
    Get-Content -LiteralPath (Join-Path $kit 'build-info.txt')
    'OS: ' + [Environment]::OSVersion.Version
    'Architecture: ' + $env:PROCESSOR_ARCHITECTURE
    '[7zip-launcher] ' + (Get-UsabilityRunStatus $kit '7zip\7za.exe' $runs)
    '[7zip-create] ' + (Test-Archive)
    '[7zip-extract-text] ' + (Test-Digest $checks.archiveText.path $checks.archiveText.sha256)
    '[7zip-extract-nested] ' + (Test-Digest $checks.archiveNested.path $checks.archiveNested.sha256)
    '[notepad2-launcher] ' + (Get-UsabilityRunStatus $kit 'Notepad2\Notepad2.exe' $runs)
    '[notepad2-save] ' + (Test-Digest 'Notepad2\sample.txt' @($checks.editorSaved, $checks.editorSavedAscii))
    '[sumatrapdf-launcher] ' + (Get-UsabilityRunStatus $kit 'SumatraPDF\SumatraPDF.exe' $runs)
    '[sumatrapdf-visual] ' + $visual
    Get-UsabilityDiagnostics $kit $runs
)
$report | Set-Content -LiteralPath (Join-Path $kit 'result.txt') -Encoding UTF8
$report | Write-Output
