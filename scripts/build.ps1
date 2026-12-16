<#
.SYNOPSIS
    Configure, build, test and (optionally) package Apron Dispatch on Windows.

.DESCRIPTION
    Uses the MSYS2 MinGW-w64 toolchain with Qt 6 (the configuration the project is developed with).
    Install the prerequisites once from an MSYS2 shell:
        pacman -S --needed mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja mingw-w64-x86_64-qt6-base mingw-w64-x86_64-openjpeg2

.EXAMPLE
    .\scripts\build.ps1                       # Release build + unit tests
.EXAMPLE
    .\scripts\build.ps1 -Package              # ... and dist\ApronDispatch-<version>-win64.zip
.EXAMPLE
    .\scripts\build.ps1 -Config Debug -SkipTests -BuildDir build-debug
#>
param(
    [ValidateSet('Release', 'Debug', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$BuildDir = 'build',
    [string]$Msys2Root = $(if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }),
    [string]$VersionSuffix = '',
    [switch]$SkipTests,
    [switch]$Package,
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$mingw = Join-Path $Msys2Root 'mingw64\bin'

function Invoke-Step {
    param([string]$Title, [scriptblock]$Command)
    Write-Host "==> $Title" -ForegroundColor Cyan
    # Native tools print warnings on stderr; judge them by exit code only
    # (Windows PowerShell 5.1 would otherwise turn stderr into a terminating error).
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & $Command 2>&1 | ForEach-Object { "$_" }
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previous
    }
    if ($code -ne 0) { throw "$Title failed (exit code $code)" }
}

if (-not (Test-Path (Join-Path $mingw 'g++.exe'))) {
    throw "MinGW-w64 toolchain not found in '$mingw'. Install MSYS2 (https://www.msys2.org) and the packages listed in this script's help, or pass -Msys2Root."
}
$env:PATH = "$mingw;$env:PATH"

$buildPath = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $root $BuildDir }
if ($Clean -and (Test-Path $buildPath)) {
    Write-Host "==> Removing $buildPath" -ForegroundColor Cyan
    Remove-Item -Recurse -Force $buildPath
}

Invoke-Step 'Configure' { cmake -S $root -B $buildPath -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DCMAKE_PREFIX_PATH=$($Msys2Root)\mingw64" "-DAPRON_VERSION_SUFFIX=$VersionSuffix" }
Invoke-Step 'Build' { cmake --build $buildPath --parallel }

if (-not $SkipTests) {
    $env:QT_QPA_PLATFORM = 'offscreen'
    Invoke-Step 'Unit tests' { ctest --test-dir $buildPath --output-on-failure }
    Remove-Item Env:\QT_QPA_PLATFORM
}

if ($Package) {
    $match = Select-String -Path (Join-Path $root 'CMakeLists.txt') -Pattern 'project\(ApronDispatch VERSION ([0-9.]+)'
    $version = $match.Matches[0].Groups[1].Value + $VersionSuffix
    $name = "ApronDispatch-$version-win64"
    $dist = Join-Path $root 'dist'
    $stage = Join-Path $dist $name
    if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
    New-Item -ItemType Directory -Force $stage | Out-Null

    Copy-Item (Join-Path $buildPath 'ApronDispatch.exe') $stage
    Invoke-Step 'windeployqt' {
        windeployqt6 --no-translations --no-system-d3d-compiler --no-opengl-sw --compiler-runtime (Join-Path $stage 'ApronDispatch.exe')
    }

    # windeployqt copies Qt itself; copy the other MinGW DLLs Qt depends on (ICU, zstd, freetype...).
    Write-Host '==> Collecting MinGW runtime dependencies' -ForegroundColor Cyan
    $queue = New-Object System.Collections.Generic.Queue[string]
    Get-ChildItem $stage -Recurse -Include *.exe, *.dll | ForEach-Object { $queue.Enqueue($_.FullName) }
    $seen = @{}
    while ($queue.Count -gt 0) {
        $file = $queue.Dequeue()
        $imports = & objdump -p $file | Select-String 'DLL Name: (.+)$' | ForEach-Object { $_.Matches[0].Groups[1].Value.Trim() }
        foreach ($dll in $imports) {
            $key = $dll.ToLowerInvariant()
            if ($seen.ContainsKey($key)) { continue }
            $seen[$key] = $true
            if (Test-Path (Join-Path $stage $dll)) { continue }
            $src = Join-Path $mingw $dll
            if (Test-Path $src) {
                Copy-Item $src $stage
                $queue.Enqueue((Join-Path $stage $dll))
            }
        }
    }

    Copy-Item (Join-Path $root 'README.md') $stage
    Copy-Item (Join-Path $root 'CHANGELOG.md') $stage -ErrorAction SilentlyContinue
    Copy-Item (Join-Path $root 'licenses') $stage -Recurse
    Copy-Item (Join-Path $root 'profiles') $stage -Recurse
    Copy-Item (Join-Path $root 'aircraft-types') $stage -Recurse

    # Smoke test the packaged build: start it, render every tab to PNG, exit.
    $smokeDir = Join-Path $dist 'smoke'
    if (Test-Path $smokeDir) { Remove-Item -Recurse -Force $smokeDir }
    $env:PATH = ($env:PATH -split ';' | Where-Object { $_ -ne $mingw }) -join ';'  # prove the zip is self-contained
    # Uses the shipped Windows platform plugin; the window shows for about a second.
    $proc = Start-Process -FilePath (Join-Path $stage 'ApronDispatch.exe') -PassThru `
        -ArgumentList @('--data-file', "`"$(Join-Path $smokeDir 'data.json')`"", '--screenshots', "`"$smokeDir`"")
    $env:PATH = "$mingw;$env:PATH"
    if (-not $proc.WaitForExit(120000)) {
        Stop-Process -Id $proc.Id -Force
        throw 'Packaged application smoke test timed out (missing DLL or plugin dialog?)'
    }
    if ($proc.ExitCode -ne 0) { throw "Packaged application smoke test failed (exit code $($proc.ExitCode))" }
    $shots = @(Get-ChildItem $smokeDir -Filter *.png)
    if ($shots.Count -lt 7) { throw "Packaged application smoke test rendered only $($shots.Count) tabs" }
    Remove-Item -Recurse -Force $smokeDir

    $zip = Join-Path $dist "$name.zip"
    if (Test-Path $zip) { Remove-Item -Force $zip }
    Compress-Archive -Path $stage -DestinationPath $zip
    Write-Host "==> Package: $zip" -ForegroundColor Green
}
