# Archive only the files required on a player's machine. In particular, the
# regular host and the translated object in out/Portable must stay local.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Bundle,
    [switch]$Test
)
$ErrorActionPreference = 'Stop'
$src = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $src 'out\Portable'
$dist = Join-Path $src 'dist'
$work = Join-Path $bin ([guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $work | Out-Null
$filename = 'GangstarMV-PC-1.0.0-Windows-x64.zip'
$zip = Join-Path $work $filename
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$crt = Get-ChildItem -Directory -Path "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" |
    Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
if (!$crt) {throw 'Missing Visual C++ redistributables'}

$files = [ordered]@{
    'GangstarMV.exe' = "$bin\portable\GangstarMV.exe"
    'README.txt' = "$PSScriptRoot\README.txt"
    'LICENSE' = "$src\LICENSE"
    'licenses/Adriansyah101.txt' = "$src\third_party\Adriansyah101-LICENSE.txt"
    'licenses/SMAA.txt' = "$src\third_party\smaa\SMAA-LICENSE.txt"
    'licenses/Credits.txt' = "$PSScriptRoot\Credits.txt"
}
foreach ($f in 'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll') { $files[$f]="$crt\$f" }
foreach ($f in 'amd_fidelityfx_loader_dx12.dll','amd_fidelityfx_upscaler_dx12.dll',
        'amd_fidelityfx_framegeneration_dx12.dll','libxess.dll','libxess_fg.dll','libxell.dll') {
    $files[$f]="$bin\$f"
}
foreach ($f in 'FidelityFX-LICENSE.md','FidelityFX-NOTICES.md','AntiLag2-LICENSE.txt',
        'XeSS-LICENSE.txt','XeSS-NOTICES.txt') { $files["licenses/$f"]="$bin\$f" }

$launcher = [IO.File]::ReadAllBytes($files['GangstarMV.exe'])
foreach ($enc in [Text.Encoding]::Latin1,[Text.Encoding]::Unicode) {
    $raw = $enc.GetString($launcher)
    foreach ($path in $HOME,$src) {
        if ($raw.Contains($path) -or $raw.Contains($path.Replace('\','/'))) {throw 'Local path in launcher'}
    }
}
if ($launcher.Length -gt 10MB) {throw 'Unexpected launcher size'}

$archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
try {
    foreach ($pair in $files.GetEnumerator()) {
        [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive,$pair.Value,$pair.Key)
    }
} finally { $archive.Dispose() }

if ($Test) {
    $unpacked = Join-Path $work 'unpacked'
    [IO.Compression.ZipFile]::ExtractToDirectory($zip,$unpacked)
    if (@(Get-ChildItem -LiteralPath $unpacked -Recurse -File -Force).Count -ne $files.Count) {
        throw 'Unexpected ZIP entry'
    }
    foreach ($pair in $files.GetEnumerator()) {
        $copy = Join-Path $unpacked $pair.Key
        if ((Get-FileHash -LiteralPath $pair.Value).Hash -ne (Get-FileHash -LiteralPath $copy).Hash) {
            throw "Mismatch in $($pair.Key)"
        }
    }
    Write-Output "$($files.Count) files checked after extraction"
    & "$PSScriptRoot\Test-Portable.ps1" -Folder $unpacked -Bundle $Bundle
}
New-Item -ItemType Directory -Path $dist -Force | Out-Null
$destination = Join-Path $dist $filename
Move-Item -LiteralPath $zip -Destination $destination -Force
Get-FileHash -LiteralPath $destination | Format-List Path,Hash
