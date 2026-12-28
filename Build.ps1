[CmdletBinding()]
param(
    [string]$Bundle,
    [string]$SdkRoot = (Join-Path $PSScriptRoot 'sdk'),
    [ValidateSet('Release', 'Debug')][string]$Configuration = 'Release',
    [switch]$Test
)

$ErrorActionPreference = 'Stop'
if (!$Bundle) {
    $Bundle = Join-Path $PSScriptRoot 'GangstarMV.app'
    if (!(Test-Path -LiteralPath $Bundle)) {
        $Bundle = Join-Path $PSScriptRoot '..\GangstarMV.app'
    }
}
if (!(Test-Path -LiteralPath (Join-Path $Bundle 'Contents\MacOS\GangstarMV') -PathType Leaf)) {
    throw 'Use -Bundle to select your Mac 1.0.0 GangstarMV.app folder.'
}
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'Install the Visual Studio C++ x64 build tools.' }
$dev = Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
$build = "out\$Configuration"
$tests = if ($Test) { 'ON' } else { 'OFF' }
$previous = $env:GMV_BUNDLE, $env:GMV_SDK_ROOT
$env:GMV_BUNDLE = (Get-Item -LiteralPath $Bundle).FullName
$env:GMV_SDK_ROOT = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($SdkRoot)
Push-Location -LiteralPath $PSScriptRoot
try {
    $command = 'call "' + $dev + '" -no_logo -host_arch=x64 -arch=x64' +
        ' && set "VSLANG=1033" && cmake -S . -G Ninja -B ' + $build +
        ' -DCMAKE_BUILD_TYPE=' + $Configuration + ' -DBUILD_TESTING=' + $tests +
        ' "-DGMV_BUNDLE:PATH=%GMV_BUNDLE%" "-DGMV_SDK_ROOT:PATH=%GMV_SDK_ROOT%"' +
        ' && cmake --build ' + $build
    if ($Test) { $command += ' && ctest --test-dir ' + $build + ' --output-on-failure' }
    & $env:ComSpec /d /v:off /c $command
    if ($LASTEXITCODE) { throw "Build or tests failed ($LASTEXITCODE)" }
    Write-Output "Ready to play: $PSScriptRoot\$build\GangstarMV.exe"
} finally {
    Pop-Location
    $env:GMV_BUNDLE, $env:GMV_SDK_ROOT = $previous
}
