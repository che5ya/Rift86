# Verify the publisher's portable x86 release before running its executable.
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

function Get-GuestArchive([string] $expected) {
    $local = Join-Path $PWD.Path '..\SumatraPDF-3.1.2.zip'
    if (Test-Path -LiteralPath $local -PathType Leaf) { return $local }

    $zip = Join-Path $PWD.Path 'SumatraPDF-3.1.2.zip'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    foreach ($url in @(
        'https://www.sumatrapdfreader.org/dl/rel/3.1.2/SumatraPDF-3.1.2.zip',
        'https://kjkpub.s3.amazonaws.com/sumatrapdf/rel/SumatraPDF-3.1.2.zip'
    )) {
        try {
            Write-Host "Download: $url"
            Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $zip -TimeoutSec 25
            $actual = Get-Sha256 $zip
            if ($actual -eq $expected) { return $zip }
            Write-Host "Download SHA-256 mismatch: $actual"
        } catch {
            Write-Host "Download failed: $($_.Exception.Message)"
        }
        if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip }
    }
    throw 'Could not verify a download of the official x86 ZIP.'
}

# Read the authenticated release's regular ZIP directory. The central entry
# gives the compressed length even when the local header uses a descriptor.
function Get-GuestZipEntry([byte[]] $zip) {
    $end = $zip.Length - 22
    $lowest = [Math]::Max(0, $end - 65535)
    for (; $end -ge $lowest; --$end) {
        if ([BitConverter]::ToUInt32($zip, $end) -eq 0x06054b50 -and
            $end + 22 + [BitConverter]::ToUInt16($zip, $end + 20) -eq $zip.Length) { break }
    }
    if ($end -lt $lowest) { throw 'ZIP central directory was not found.' }
    [long] $position = [BitConverter]::ToUInt32($zip, $end + 16)
    $count = [BitConverter]::ToUInt16($zip, $end + 10)
    for ($i = 0; $i -lt $count; ++$i) {
        if ($position + 46 -gt $end -or [BitConverter]::ToUInt32($zip, $position) -ne 0x02014b50) {
            throw 'Invalid ZIP central entry.'
        }
        $nameSize = [BitConverter]::ToUInt16($zip, $position + 28)
        $extraSize = [BitConverter]::ToUInt16($zip, $position + 30)
        $commentSize = [BitConverter]::ToUInt16($zip, $position + 32)
        $next = $position + 46 + $nameSize + $extraSize + $commentSize
        if ($next -gt $end) { throw 'Truncated ZIP central entry.' }
        $name = [Text.Encoding]::UTF8.GetString($zip, $position + 46, $nameSize)
        if (($name -split '/')[-1] -ieq 'SumatraPDF.exe') { return $position }
        $position = $next
    }
    throw 'Verified archive lacks SumatraPDF.exe.'
}

function Expand-VerifiedGuest([string] $path, [string] $destination) {
    # DeflateStream is supplied by System.dll on Windows RT. No ZIP helper
    # assembly is required. This path receives only the SHA-256-pinned archive.
    $zip = [IO.File]::ReadAllBytes($path)
    $entry = Get-GuestZipEntry $zip
    [long] $local = [BitConverter]::ToUInt32($zip, $entry + 42)
    $method = [BitConverter]::ToUInt16($zip, $entry + 10)
    [long] $size = [BitConverter]::ToUInt32($zip, $entry + 20)
    if ($local + 30 -gt $entry -or [BitConverter]::ToUInt32($zip, $local) -ne 0x04034b50) {
        throw 'Invalid ZIP local header.'
    }
    $offset = ($local + 30 + [BitConverter]::ToUInt16($zip, $local + 26) +
               [BitConverter]::ToUInt16($zip, $local + 28))
    if ($method -ne 8 -or $size -eq 0 -or $offset + $size -gt $entry) {
        throw 'Expected a bounded DEFLATE member for SumatraPDF.exe.'
    }
    $source = New-Object IO.MemoryStream -ArgumentList @($zip, [int] $offset, [int] $size)
    try {
        $deflate = New-Object IO.Compression.DeflateStream -ArgumentList @($source, [IO.Compression.CompressionMode]::Decompress)
        try {
            $out = [IO.File]::Open($destination, [IO.FileMode]::CreateNew)
            try { $deflate.CopyTo($out) } finally { $out.Dispose() }
        } finally {
            $deflate.Dispose()
        }
    } finally {
        $source.Dispose()
    }
}

$phase = 'locating guest input'
try {
    $archiveSha = '4cac356d04f999c7134d32122c3a031f8e7d1f1d09424a00b9f19b8c05b652f1'
    $guestSha = '91808c30b4759fe95b5333ef19ed1657268eb4579850492133fa71c04a1deeb4'
    $localExe = Join-Path $PWD.Path '..\SumatraPDF.exe'
    $exe = Join-Path $PWD.Path 'SumatraPDF.exe'
    if (Test-Path -LiteralPath $exe -PathType Leaf) {
        Write-Output 'Guest source: previously prepared SumatraPDF.exe'
    } elseif (Test-Path -LiteralPath $localExe -PathType Leaf) {
        $phase = 'verifying pre-extracted guest'
        Write-Output 'Guest source: local SumatraPDF.exe'
        if ((Get-Sha256 $localExe) -ne $guestSha) { throw 'Local SumatraPDF.exe SHA-256 mismatch.' }
        [IO.File]::Copy($localExe, $exe)
    } else {
        $zip = Get-GuestArchive $archiveSha
        $phase = 'verifying archive'
        $digest = Get-Sha256 $zip
        if ($digest -ne $archiveSha) { throw "SumatraPDF x86 ZIP SHA-256 mismatch ($digest)." }
        Write-Output "Guest archive SHA-256: $digest"
        $phase = 'extracting the verified archive'
        Expand-VerifiedGuest $zip $exe
    }
    $phase = 'verifying executable'
    $digest = Get-Sha256 $exe
    if ($digest -ne $guestSha) { throw "SumatraPDF executable SHA-256 mismatch ($digest)." }
    Write-Output "Guest executable SHA-256: $digest"
} catch {
    Write-Output "Guest setup: BLOCKED ($phase; $($_.Exception.Message))"
    exit 1
}
