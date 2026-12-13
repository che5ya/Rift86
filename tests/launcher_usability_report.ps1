param(
    [ValidateSet('Y', 'N', 'S')][string] $PdfResult,
    [ValidateSet('Y', 'N', 'S')][string] $PdfFileOpenResult
)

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

function Read-ObservedResult([string] $question) {
    do {
        $answer = (Read-Host "$question Y=pass N=problem S=not tried").Trim()
    } until ($answer -in @('Y', 'N', 'S'))
    return $answer
}

if (!$PdfResult) {
    $PdfResult = Read-ObservedResult 'PDF: pages 1-3, 200% zoom, close and reopen all worked?'
    if (!$PdfFileOpenResult) {
        $PdfFileOpenResult = Read-ObservedResult 'PDF: opened a second PDF and returned to page 2 of the first?'
    }
}
if (!$PdfFileOpenResult) { $PdfFileOpenResult = 'S' }

$runs = @(Read-UsabilityRuns)
$archiveRuns = @(Find-UsabilityRuns $kit '7zip\7za.exe' $runs)
$editorRuns = @(Find-UsabilityRuns $kit 'Notepad2\Notepad2.exe' $runs)
$pdfRuns = @(Find-UsabilityRuns $kit 'SumatraPDF\SumatraPDF.exe' $runs)
$skip = 'SKIPPED (no launcher run)'
$observed = @{Y='PASS (user observation)'; N='FAIL (user observation)'; S='SKIPPED'}
$report = @(
    Get-Content -LiteralPath (Join-Path $kit 'build-info.txt')
    'OS: ' + [Environment]::OSVersion.Version
    'Architecture: ' + $env:PROCESSOR_ARCHITECTURE
    '[7zip-launcher] ' + (Format-UsabilityRunStatus $archiveRuns)
    '[7zip-create] ' + $(if ($archiveRuns.Count) { Test-Archive } else { $skip })
    '[7zip-extract-text] ' + $(if ($archiveRuns.Count) { Test-Digest $checks.archiveText.path $checks.archiveText.sha256 } else { $skip })
    '[7zip-extract-nested] ' + $(if ($archiveRuns.Count) { Test-Digest $checks.archiveNested.path $checks.archiveNested.sha256 } else { $skip })
    '[notepad2-launcher] ' + (Format-UsabilityRunStatus $editorRuns)
    '[notepad2-save] ' + $(if ($editorRuns.Count) { Test-Digest 'Notepad2\sample.txt' @($checks.editorSaved, $checks.editorSavedAscii) } else { $skip })
    '[sumatrapdf-launcher] ' + (Format-UsabilityRunStatus $pdfRuns)
    '[sumatrapdf-visual] ' + $observed[$PdfResult]
    '[sumatrapdf-file-open] ' + $observed[$PdfFileOpenResult]
    Get-UsabilityDiagnostics $kit $runs
)
$report | Set-Content -LiteralPath (Join-Path $kit 'result.txt') -Encoding UTF8
$report | Write-Output
