<#
.SYNOPSIS
    Configure, build, test and (optionally) package Apron Dispatch on Windows.

.DESCRIPTION
    Uses the MSYS2 UCRT64 toolchain (MinGW-w64 GCC) with Qt 6 (the configuration the project is developed with).
    Install the prerequisites once from an MSYS2 shell:
        pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-openjpeg2
    Packaging also needs mingw-w64-ucrt-x86_64-nsis, for the setup file.

.EXAMPLE
    .\scripts\build.ps1                       # Release build + unit tests
.EXAMPLE
    .\scripts\build.ps1 -Package              # ... and dist\ApronDispatch-<version>-win64.zip and -setup.exe
.EXAMPLE
    .\scripts\build.ps1 -Config Debug -SkipTests -BuildDir build-debug
.EXAMPLE
    .\scripts\build.ps1 -PluginDev -SkipTests    # X-Plane plugin with its developer-only tools; never packaged
#>
param(
    [ValidateSet('Release', 'Debug', 'RelWithDebInfo')]
    [string]$Config = 'Release',
    [string]$BuildDir = 'build',
    [string]$Msys2Root = $(if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' }),
    [string]$VersionSuffix = '',
    [switch]$SkipTests,
    [switch]$Package,
    [switch]$Clean,
    [switch]$PluginDev
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$mingw = Join-Path $Msys2Root 'ucrt64\bin'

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
    throw "UCRT64 toolchain not found in '$mingw'. Install MSYS2 (https://www.msys2.org) and the packages listed in this script's help, or pass -Msys2Root."
}
if ($Package -and $PluginDev) {
    throw "-PluginDev builds the X-Plane plugin with its developer-only tools; it is never packaged. Drop -PluginDev to package."
}
if ($Package -and -not (Test-Path (Join-Path $mingw 'makensis.exe'))) {
    throw "NSIS not found, it makes the setup file. Install it with: pacman -S mingw-w64-ucrt-x86_64-nsis"
}
$env:PATH = "$mingw;$env:PATH"

$buildPath = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $root $BuildDir }
if ($Clean -and (Test-Path $buildPath)) {
    Write-Host "==> Removing $buildPath" -ForegroundColor Cyan
    Remove-Item -Recurse -Force $buildPath
}

# A folder configured with another compiler, for example before the move from MINGW64 to UCRT64, is configured again.
$fresh = @()
$cache = Join-Path $buildPath 'CMakeCache.txt'
if (Test-Path $cache) {
    $compiler = (Select-String -Path $cache -Pattern '^CMAKE_CXX_COMPILER:[A-Z]+=(.+)$' | Select-Object -First 1).Matches.Groups[1].Value
    if ($compiler -and -not $compiler.Replace('/', '\').StartsWith($mingw, [StringComparison]::OrdinalIgnoreCase)) {
        Write-Host "==> $buildPath was made with $compiler, configuring it again" -ForegroundColor Cyan
        $fresh = @('--fresh')
    }
}

Invoke-Step 'Configure' { cmake @fresh -S $root -B $buildPath -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DCMAKE_PREFIX_PATH=$($Msys2Root)\ucrt64" "-DAPRON_VERSION_SUFFIX=$VersionSuffix" "-DAPRON_PLUGIN_DEV=$(if ($PluginDev) { 'ON' } else { 'OFF' })" }
Invoke-Step 'Build' { cmake --build $buildPath --parallel }

if (-not $SkipTests) {
    $env:QT_QPA_PLATFORM = 'offscreen'
    try {
        Invoke-Step 'Unit tests' { ctest --test-dir $buildPath --output-on-failure }
    } catch {
        # A Qt test does not always reach the console on Windows: run the failed ones again and write to a file
        $failed = Join-Path $buildPath 'Testing\Temporary\LastTestsFailed.log'
        foreach ($line in @(Get-Content $failed -ErrorAction SilentlyContinue)) {
            $test = ($line -split ':', 2)[1]
            $exe = Join-Path $buildPath "$test.exe"
            if (-not $test -or -not (Test-Path $exe)) { continue }
            $report = Join-Path $buildPath "$test-failures.txt"
            Start-Process -FilePath $exe -ArgumentList '-o', "`"$report,txt`"" -WorkingDirectory $buildPath -NoNewWindow -Wait
            Write-Host "==> $test" -ForegroundColor Cyan
            Select-String -Path $report -Pattern '^FAIL!|^QFATAL|^Totals' -Context 0, 4 | ForEach-Object { Write-Host $_.ToString() }
        }
        throw
    }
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

    # The line numbers go into a file of their own, to read crash reports with (scripts\read-crash.ps1).
    $program = Join-Path $stage 'ApronDispatch.exe'
    $debug = Join-Path $buildPath 'ApronDispatch.debug'
    Copy-Item (Join-Path $buildPath 'ApronDispatch.exe') $stage
    Invoke-Step 'Split off the symbols' { objcopy --only-keep-debug $program $debug }
    Invoke-Step 'Strip the program' { strip --strip-all $program }
    $symbols = Join-Path $dist "ApronDispatch-$version-symbols.zip"
    if (Test-Path $symbols) { Remove-Item -Force $symbols }
    Compress-Archive -Path $debug -DestinationPath $symbols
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
    Copy-Item (Join-Path $root 'LICENSE') $stage
    Copy-Item (Join-Path $root 'licenses') $stage -Recurse

    # The licence of every library in the package, from the MSYS2 package it belongs to.
    Write-Host '==> Collecting licences of the libraries' -ForegroundColor Cyan
    $pacman = Join-Path $Msys2Root 'usr\bin\pacman.exe'
    $packages = @{}
    foreach ($dll in Get-ChildItem $stage -Recurse -Filter *.dll) {
        $plugin = "share/qt6/plugins/$($dll.Directory.Name)/$($dll.Name)"
        $inside = if (Test-Path (Join-Path $mingw $dll.Name)) { "bin/$($dll.Name)" } else { $plugin }
        $owner = & $pacman -Qqo "/ucrt64/$inside" | Select-Object -First 1
        if (-not $owner) { throw "No MSYS2 package owns $($dll.Name); its licence is unknown" }
        $packages[$owner] = @($packages[$owner]) + $dll.Name | Where-Object { $_ }
    }
    $packages['mingw-w64-ucrt-x86_64-nsis'] = @('the setup program itself')
    $list = @(
        'Libraries in this package, from MSYS2 (https://www.msys2.org). The texts are in the folders next to this file.',
        'Source code: https://repo.msys2.org/mingw/sources/ (recipes: https://github.com/msys2/MINGW-packages)', '')
    foreach ($owner in $packages.Keys | Sort-Object) {
        $short = $owner -replace '^mingw-w64-ucrt-x86_64-', ''
        $info = & $pacman -Qi $owner
        $licence = ($info | Select-String '^Licenses\s*: (.+)$').Matches[0].Groups[1].Value -replace 'spdx:', ''
        $files = @(& $pacman -Qlq $owner | Where-Object { $_ -match '/share/licenses/.*[^/]$' -or $_ -match '/share/icu/[^/]+/LICENSE$' })
        if ($files.Count -eq 0) { throw "Package $owner has no licence text" }
        $target = Join-Path $stage "licenses\$short"
        New-Item -ItemType Directory -Force $target | Out-Null
        foreach ($file in $files) {
            $textName = ($file -replace '^.*/share/(licenses|icu)/[^/]+/', '') -replace '/', '-'
            Copy-Item (Join-Path $Msys2Root $file.TrimStart('/')) (Join-Path $target $textName)
        }
        $ownerVersion = (& $pacman -Q $owner).Split(' ')[1]
        $list += "$short $ownerVersion", "    Licence: $licence", "    Files: $(($packages[$owner] | Sort-Object) -join ', ')", ''
    }
    $list | Set-Content -Encoding UTF8 (Join-Path $stage 'licenses\LIBRARIES.txt')
    Copy-Item (Join-Path $root 'aircraft-types') $stage -Recurse

    $pluginBuild = Join-Path $buildPath 'Resources\plugins\ApronDispatch'
    $pluginVersionFile = Join-Path $pluginBuild 'version.txt'
    if ((Test-Path $pluginVersionFile) -and ((Get-Content -Raw $pluginVersionFile) -match '-dev')) {
        throw "The X-Plane plugin in $pluginBuild is a dev build; it is never packaged."
    }
    if (Test-Path $pluginBuild) {
        $pluginStage = Join-Path $stage 'Resources\plugins\ApronDispatch'
        New-Item -ItemType Directory -Force (Join-Path $pluginStage 'win_x64') | Out-Null
        # Copy only the shipped files: test leftovers (scenario-dev.json etc.) stay behind.
        foreach ($file in @('version.txt', 'win_x64\ApronDispatch.xpl')) {
            $source = Join-Path $pluginBuild $file
            if (-not (Test-Path $source)) { throw "Plugin build is missing $file" }
            Copy-Item $source (Join-Path $pluginStage $file)
        }
    }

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

    # The setup file. Its uninstaller deletes these files one by one, never a whole folder: someone may have chosen a
    # folder with other things in it.
    $fileList = Join-Path $buildPath 'setup-files.nsh'
    $stageLength = (Get-Item $stage).FullName.Length
    $inside = { param($item) '$INSTDIR' + $item.FullName.Substring($stageLength).Replace('$', '$$') }
    $files = @(Get-ChildItem $stage -Recurse -File)
    $folders = @(Get-ChildItem $stage -Recurse -Directory | Sort-Object { $_.FullName.Length } -Descending)
    @($files | ForEach-Object { "Delete `"$(& $inside $_)`"" }) + @($folders | ForEach-Object { "RMDir `"$(& $inside $_)`"" }) |
        Set-Content -Encoding UTF8 $fileList
    $setup = Join-Path $dist "ApronDispatch-$version-setup.exe"
    if (Test-Path $setup) { Remove-Item -Force $setup }
    $sizeKb = [int](($files | Measure-Object Length -Sum).Sum / 1KB)
    Invoke-Step 'Setup file' {
        makensis -V2 -WX -INPUTCHARSET UTF8 "-DVERSION=$version" "-DFILE_VERSION=$($match.Matches[0].Groups[1].Value).0" "-DSTAGE=$stage" `
            "-DFILE_LIST=$fileList" "-DOUT=$setup" "-DSIZE_KB=$sizeKb" (Join-Path $root 'resources\setup.nsi')
    }
    Write-Host "==> Package: $zip" -ForegroundColor Green
    Write-Host "==> Setup file: $setup" -ForegroundColor Green
}
