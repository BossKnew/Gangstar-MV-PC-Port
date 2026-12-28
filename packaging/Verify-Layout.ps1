# Only the link timestamps may differ outside the two placeholder regions.
# Normalize the reference in memory. No bytes are copied from it into the ZIP.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Reference,
    [Parameter(Mandatory)][string]$LayoutDir
)
$ErrorActionPreference = 'Stop'
$ref = [IO.File]::ReadAllBytes($Reference)
$clock = [BitConverter]::ToUInt32($ref,60) + 8
$layout = [IO.File]::ReadAllBytes((Join-Path $LayoutDir 'layout.exe'))
if ($layout.Length -ne $ref.Length -or [BitConverter]::ToUInt32($layout,60)+8 -ne $clock) {throw 'Different host layout'}
# Compare with the ordinary build in memory. LINK records the same build time
# in the COFF header and the debug directory. Neither disk file is changed.
$image = [System.Reflection.PortableExecutable.PEReader]::new([IO.MemoryStream]::new($ref,$false))
try {
    $headers = $image.PEHeaders
    $debug = $headers.PEHeader.DebugTableDirectory
    [int]$start = 0
    if (!$headers.TryGetDirectoryOffset($debug,[ref]$start)) { throw 'No debug directory' }
    for ($at=$start+4; $at -lt $start+$debug.Size; $at+=28) {
        if ([BitConverter]::ToUInt32($ref,$at) -eq [BitConverter]::ToUInt32($ref,$clock) -and
            [BitConverter]::ToUInt32($layout,$at) -eq [BitConverter]::ToUInt32($layout,$clock)) {
            [Array]::Copy($layout,$at,$ref,$at,4)
        }
    }
} finally {$image.Dispose()}
[Array]::Copy($layout,$clock,$ref,$clock,4)
$parts = 'prefix.dat','middle.dat','suffix.dat'
$offset = 0
$textSize = [BitConverter]::ToUInt32([IO.File]::ReadAllBytes((Join-Path $LayoutDir 'text-size.dat')),0)
$skip = @($textSize,24887296,0)
for ($i=0; $i -lt $parts.Count; ++$i) {
    $part = [IO.File]::ReadAllBytes((Join-Path $LayoutDir $parts[$i]))
    $piece = [Security.Cryptography.SHA256]::HashData($part)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $original = $sha.ComputeHash($ref,$offset,$part.Length) } finally { $sha.Dispose() }
    if ([Convert]::ToHexString($piece) -ne [Convert]::ToHexString($original)) { throw "Inconsistent layout at $offset" }
    $offset += $part.Length + $skip[$i]
}
if ($offset -ne $ref.Length) { throw 'Invalid guest dimensions' }
$digest = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($ref)).ToLowerInvariant()
[IO.File]::WriteAllText((Join-Path $LayoutDir 'host.sha256'),$digest)
Write-Output "Verified the portable host layout against the local build."
