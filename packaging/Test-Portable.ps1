[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Folder,
    [Parameter(Mandatory)][string]$Bundle
)
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference = $false
$bin = Join-Path $PSScriptRoot '..\out\Portable'
$bundle = (Resolve-Path -LiteralPath $Bundle).Path
$expected = Get-Content -Raw -LiteralPath "$bin\layout\host.sha256"
Push-Location -LiteralPath $Folder
try {
    foreach ($f in 'GMV.AOT64.exe','GangstarMV.app','UserData','translated.obj') {
        if (Test-Path -LiteralPath $f) { throw "Unexpected $f before first launch" }
    }
    $absent = Join-Path $Folder 'Missing.app'
    & .\GangstarMV.exe --verify-menu $absent 2>&1 | Out-String | Out-Null
    if ($LASTEXITCODE -ne 2 -or (Test-Path -LiteralPath 'GMV.AOT64.exe')) {throw 'Missing bundle was not rejected'}
    & .\GangstarMV.exe --inspect $bundle | Out-String
    if ($LASTEXITCODE -or (Test-Path -LiteralPath 'GMV.AOT64.exe')) {throw 'Inspection failed'}

    # An old host must never be overwritten or started. Test only in this
    # fresh extraction, before the real first launch creates the host.
    $hostFile = Join-Path $Folder 'GMV.AOT64.exe'
    [IO.File]::Open($hostFile, [IO.FileMode]::CreateNew).Dispose()
    $rejected = & .\GangstarMV.exe --verify-menu $bundle 2>&1 | Out-String
    if ($LASTEXITCODE -ne 2 -or $rejected -notmatch 'different build' -or
        (Get-Item -LiteralPath $hostFile -ErrorAction Stop).Length -ne 0) {
        throw 'An incompatible host should be rejected and left untouched'
    }
    [IO.File]::Move($hostFile, (Join-Path $Folder 'rejected-host.fixture'))
    foreach ($run in 1,2) {
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $status = & .\GangstarMV.exe --verify-menu $bundle | Out-String
        if ($LASTEXITCODE -or $status -notmatch 'animated menu passed') {throw "Startup check $run failed $status"}
        $generated = Get-Item -LiteralPath 'GMV.AOT64.exe'
        if ((Get-FileHash -LiteralPath $generated.FullName).Hash -ne $expected) {throw 'Unexpected host content'}
        if ($run -eq 1) {
            if ($status -notmatch 'AOT ') {throw 'First launch did not translate'}
            $written = $generated.LastWriteTimeUtc
        } elseif ($generated.LastWriteTimeUtc -ne $written -or $status -match 'AOT ') {throw 'Host was rebuilt'}
        Write-Output "Menu check $run passed in $([math]::Round($timer.Elapsed.TotalSeconds,2)) s"
    }
    & .\GangstarMV.exe --self-test | Out-String
    if ($LASTEXITCODE) {throw 'IPC self-test failed'}
    if (Test-Path -LiteralPath UserData) {throw 'Unexpected profile data in headless check'}
} finally {Pop-Location}
