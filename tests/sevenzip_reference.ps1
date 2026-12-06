# Run the pinned Windows i386 7za.exe on the Windows host.
param(
    [Parameter(Mandatory, Position=0)]
    [string] $SevenZipPath,
    [Parameter(Mandatory, Position=1)]
    [ValidatePattern('^[0-9a-fA-F]{64}$')]
    [string] $ExpectedSha256
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
if ([Environment]::OSVersion.Platform -ne [PlatformID]::Win32NT) {
    throw 'This reference test requires Windows and native i386 execution.'
}

$exe = (Get-Item -LiteralPath $SevenZipPath).FullName
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $exe).Hash
if ($sha -ne $ExpectedSha256) { throw "Unexpected 7za.exe SHA256: $sha" }

$reader = [IO.BinaryReader]::new([IO.File]::OpenRead($exe))
try {
    if ($reader.ReadUInt16() -ne 0x5a4d) { throw 'Missing DOS signature.' }
    $reader.BaseStream.Position = 60
    $reader.BaseStream.Position = $reader.ReadUInt32()
    if ($reader.ReadUInt32() -ne 0x4550 -or $reader.ReadUInt16() -ne 0x14c) {
        throw 'Expected an i386 PE executable.'
    }
} finally {
    $reader.Dispose()
}

$version = [Diagnostics.FileVersionInfo]::GetVersionInfo($exe).FileVersion
Write-Host "7za.exe version=$version machine=i386 sha256=$sha"
# U+D55C U+AE00 is the filename stem "Hangul", encoded without dependence
# on the script file's code page. The path separator in the expected list is '/'.
$korean = (-join [char[]](0xd55c, 0xae00)) + '.txt'
$nested = 'nested/payload.bin'
$inputs = [ordered]@{}
$inputs[$korean] = [Text.Encoding]::UTF8.GetBytes("Rift86 archive reference`r`n")
$inputs[$nested] = [byte[]](0..255)

$temp = Join-Path ([IO.Path]::GetTempPath()) ("rift86-7za-" + [guid]::NewGuid())
$source = Join-Path $temp 'input'
$output = Join-Path $source 'restored'
$null = New-Item -ItemType Directory -Path $temp
try {
    $null = [IO.Directory]::CreateDirectory((Join-Path $source 'nested'))
    $null = [IO.Directory]::CreateDirectory($output)
    $hashes = @{}
    foreach ($path in $inputs.Keys) {
        $src = Join-Path $source $path
        [IO.File]::WriteAllBytes($src, $inputs[$path])
        $hashes[$path] = (Get-FileHash -Algorithm SHA256 -LiteralPath $src).Hash
    }

    Push-Location -LiteralPath $source
    try {
        $info = @(& $exe i)
        if ($LASTEXITCODE -ne 0 -or -not ($info -match '25\.01') -or $info -notcontains 'Formats:') {
            throw '7za i did not report the expected format information.'
        }
        & $exe a -t7z -y -bd -mmt=1 -mx=1 corpus.7z $korean nested
        $addExit = $LASTEXITCODE
        Write-Host "Archive exit=$addExit"
        if ($addExit -ne 0) { throw "7za a failed with exit $addExit" }
        & $exe l -slt -sccUTF-8 corpus.7z
        if ($LASTEXITCODE -ne 0) { throw "7za l failed with exit $LASTEXITCODE" }
        & $exe t -bd corpus.7z
        if ($LASTEXITCODE -ne 0) { throw "7za t failed with exit $LASTEXITCODE" }
        & $exe x -y -bd -orestored corpus.7z
        $extractExit = $LASTEXITCODE
    } finally {
        Pop-Location
    }
    Write-Host "Extract exit=$extractExit"
    if ($extractExit -ne 0) { throw "7za x failed with exit $extractExit" }

    $missing = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    foreach ($path in @($korean, 'nested/', $nested)) { $null = $missing.Add($path) }
    foreach ($item in Get-ChildItem -LiteralPath $output -Recurse -Force) {
        $relative = $item.FullName.Substring($output.Length + 1).Replace('\', '/')
        if ($item.PSIsContainer) { $relative += '/' }
        if (!$missing.Remove($relative)) { throw "Unexpected extracted path: $relative" }
        if (!$item.PSIsContainer) {
            $actual = (Get-FileHash -Algorithm SHA256 -LiteralPath $item.FullName).Hash
            if ($actual -ne $hashes[$relative]) { throw "SHA256 mismatch: $relative ($actual)" }
            Write-Host "$relative SHA256=$actual"
        }
    }
    if ($missing.Count) { throw ("Missing extracted paths: " + ($missing -join ', ')) }
    $osBuild = [Environment]::OSVersion.Version
    $summary = "PASS 7za $version i386 on Windows $osBuild. Guest SHA256=$sha. Archive exit=$addExit, extract exit=$extractExit. Matched $korean SHA256=$($hashes[$korean]) and $nested SHA256=$($hashes[$nested])."
    Write-Host $summary
    if ($env:GITHUB_ACTIONS -eq 'true') { Write-Host "::notice title=7-Zip reference::$summary" }
} finally {
    Remove-Item -LiteralPath $temp -Recurse -Force
}
