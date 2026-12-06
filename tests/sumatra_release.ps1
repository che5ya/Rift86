# Obtain and authenticate the original x86 portable ZIP, then extract its single EXE.
$ErrorActionPreference = 'Stop'

function Get-Sha256([string] $path) {
    $file = [IO.File]::OpenRead($path)
    try {
        $sha = [Security.Cryptography.SHA256]::Create()
        try {
            return [BitConverter]::ToString($sha.ComputeHash($file)).Replace('-', '').ToLowerInvariant()
        } finally {
            $sha.Dispose()
        }
    } finally {
        $file.Dispose()
    }
}

try {
    $expected = '4cac356d04f999c7134d32122c3a031f8e7d1f1d09424a00b9f19b8c05b652f1'
    $zip = Join-Path $PWD.Path '..\SumatraPDF-3.1.2.zip'
    if (!(Test-Path -LiteralPath $zip -PathType Leaf)) {
        $zip = Join-Path $PWD.Path 'SumatraPDF-3.1.2.zip'
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        foreach ($url in @(
            'https://www.sumatrapdfreader.org/dl/rel/3.1.2/SumatraPDF-3.1.2.zip',
            'https://kjkpub.s3.amazonaws.com/sumatrapdf/rel/SumatraPDF-3.1.2.zip'
        )) {
            try {
                Write-Output "Download: $url"
                Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip -TimeoutSec 25
                $actual = Get-Sha256 $zip
                if ($actual -eq $expected) { break }
                Write-Output "Download SHA-256 mismatch: $actual"
            } catch {
                Write-Output "Download failed: $($_.Exception.Message)"
            }
            if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
        }
    }
    if (!(Test-Path -LiteralPath $zip -PathType Leaf)) { throw 'Could not download the official x86 ZIP.' }
    $digest = Get-Sha256 $zip
    if ($digest -ne $expected) { throw "SumatraPDF x86 ZIP SHA-256 mismatch ($digest)." }
    Write-Output "Guest archive SHA-256: $digest"
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($zip)
    try {
        $entry = @($archive.Entries | Where-Object { $_.Name -ieq 'SumatraPDF.exe' })
        if ($entry.Count -ne 1) { throw 'Expected one SumatraPDF.exe in the verified archive.' }
        $exe = Join-Path $PWD.Path 'SumatraPDF.exe'
        [IO.Compression.ZipFileExtensions]::ExtractToFile($entry[0], $exe, $false)
    } finally {
        $archive.Dispose()
    }
    $digest = Get-Sha256 $exe
    Write-Output "Guest executable SHA-256: $digest"
} catch {
    Write-Output "Guest setup: BLOCKED ($($_.Exception.Message))"
    exit 1
}
