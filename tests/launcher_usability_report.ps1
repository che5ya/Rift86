param([ValidateSet('Y', 'N', 'S')][string] $PdfResult)

$ErrorActionPreference = 'Stop'
$kit = $PSScriptRoot
$checks = Get-Content -LiteralPath (Join-Path $kit 'usability-inputs.json') -Raw | ConvertFrom-Json

function Test-Digest([string] $relativePath, [string] $expected) {
    $path = Join-Path $kit $relativePath
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) { return 'MISSING' }
    $stream = [IO.File]::OpenRead($path)
    $sha = [Security.Cryptography.SHA256]::Create()
    try {
        $digest = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-', '')
        if ($digest -ieq $expected) { return 'PASS' }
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

function Get-RunStatus([string] $relativePath, $runs) {
    $path = Join-Path $kit $relativePath
    $matching = @($runs | Where-Object { $_ -and $_.Options.Executable -ieq $path })
    if ($matching.Count -eq 0) { return 'no launcher run recorded' }
    $latest = $matching[0]
    $code = $latest.SelectSingleNode('ExitCode').InnerText
    if (!$code) { $code = 'unknown' }
    return "runs=$($matching.Count) last=$($latest.State) exit=$code"
}

if (!$PdfResult) {
    do {
        $answer = (Read-Host 'PDF: pages 1, 2, 3 visible and page 2 zoomable? Y=pass N=problem S=not tried').Trim()
    } until ($answer -in @('Y', 'N', 'S'))
    $PdfResult = $answer
}

$profilePath = Join-Path $env:LOCALAPPDATA 'Rift86\history.xml'
$runs = @()
if (Test-Path -LiteralPath $profilePath -PathType Leaf) {
    [xml] $history = Get-Content -LiteralPath $profilePath -Raw -Encoding UTF8
    $runs = $history.ArrayOfRunRecord.RunRecord
}
$visual = @{Y='PASS (user observation)'; N='FAIL (user observation)'; S='SKIPPED'}[$PdfResult.ToUpperInvariant()]
$report = @(
    Get-Content -LiteralPath (Join-Path $kit 'build-info.txt')
    'OS: ' + [Environment]::OSVersion.Version
    'Architecture: ' + $env:PROCESSOR_ARCHITECTURE
    '[7zip-launcher] ' + (Get-RunStatus '7zip\7za.exe' $runs)
    '[7zip-create] ' + (Test-Archive)
    '[7zip-extract-text] ' + (Test-Digest $checks.archiveText.path $checks.archiveText.sha256)
    '[7zip-extract-nested] ' + (Test-Digest $checks.archiveNested.path $checks.archiveNested.sha256)
    '[notepad2-launcher] ' + (Get-RunStatus 'Notepad2\Notepad2.exe' $runs)
    '[notepad2-save] ' + (Test-Digest 'Notepad2\sample.txt' $checks.editorSaved)
    '[sumatrapdf-launcher] ' + (Get-RunStatus 'SumatraPDF\SumatraPDF.exe' $runs)
    '[sumatrapdf-visual] ' + $visual
)
$report | Set-Content -LiteralPath (Join-Path $kit 'result.txt') -Encoding UTF8
$report | Write-Output
