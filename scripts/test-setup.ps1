<#
.SYNOPSIS
    Installs, starts, updates and removes a setup file made by build.ps1 -Package, and checks what is left.

.DESCRIPTION
    Works in a temporary folder with a data file of its own. Stops when Apron Dispatch is already installed for this
    user, because the test would replace it.

.EXAMPLE
    .\scripts\test-setup.ps1 dist\ApronDispatch-0.1.0-setup.exe
#>
param([Parameter(Mandatory)][string]$Setup)

$ErrorActionPreference = 'Stop'
$setupPath = (Resolve-Path $Setup).Path
$key = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\ApronDispatch'
$planKey = 'HKCU:\Software\Classes\ApronDispatch.FlightPlan\shell\open\command'
$openWith = 'HKCU:\Software\Classes\.lnmpln\OpenWithProgids'
$languageKey = 'HKCU:\Software\ApronDispatch\ApronDispatch\ui'
$shortcut = Join-Path ([Environment]::GetFolderPath('Programs')) 'Apron Dispatch.lnk'
if ((Test-Path $key) -or (Test-Path $shortcut)) { throw 'Apron Dispatch is installed for this user. Remove it first.' }

$work = Join-Path ([System.IO.Path]::GetTempPath()) "apron setup test $PID"
$target = Join-Path $work 'Apron Dispatch'
$exe = Join-Path $target 'ApronDispatch.exe'
$own = Join-Path $target 'my notes.txt'
New-Item -ItemType Directory -Force $target | Out-Null
'mine' | Set-Content $own

function Assert([bool]$Ok, [string]$What) {
    if (-not $Ok) { throw "FAILED: $What" }
    Write-Host "ok  $What"
}
function Install { (Start-Process $setupPath -ArgumentList "/S /D=$target" -Wait -PassThru).ExitCode }
function Uninstall {
    Start-Process (Join-Path $target 'uninstall.exe') -ArgumentList '/S' -Wait
    for ($i = 0; $i -lt 60 -and (Test-Path $key); ++$i) { Start-Sleep -Milliseconds 500 } # it goes on as a copy of itself
}
function Language { (Get-ItemProperty $languageKey -ErrorAction SilentlyContinue).language }
$data = "--data-file `"$(Join-Path $work 'data.json')`""

$language = Language
try {
    Assert ((Install) -eq 0) 'installs'
    Assert ((Test-Path $exe) -and (Test-Path (Join-Path $target 'platforms\qwindows.dll'))) 'the files are there'
    Assert ((Get-ItemProperty $key).InstallLocation -eq $target) 'it is in the list of installed apps'
    Assert (Test-Path $shortcut) 'it is in the Start menu'
    Assert ((Get-ItemProperty $planKey).'(default)' -eq "`"$exe`" `"%1`"") 'it can open flight plans'
    Assert ((Get-Item $openWith).Property -contains 'ApronDispatch.FlightPlan') 'and is offered for them'

    $run = Start-Process $exe -ArgumentList "$data --screenshots `"$(Join-Path $work 'shots')`"" -Wait -PassThru
    Assert ($run.ExitCode -eq 0) 'the installed program starts and draws every tab'

    $open = Start-Process $exe -ArgumentList $data -PassThru
    Start-Sleep -Seconds 3
    $code = Install
    $alive = -not $open.HasExited
    if ($alive) { Stop-Process -Id $open.Id -Force; $open.WaitForExit() }
    Assert ($alive -and $code -ne 0) 'it does not replace a program that is running'
    Assert ((Test-Path $key) -and (Test-Path (Join-Path $target 'Qt6Core.dll'))) 'and leaves that one complete'

    Assert ((Install) -eq 0) 'installs over an earlier one'
    Assert ((Test-Path $exe) -and (Test-Path $shortcut) -and (Test-Path $own)) 'the update is complete, other files are kept'
    Assert ((Language) -eq $language) 'the language stays as chosen when the setup asks nothing'

    Uninstall
    Assert (-not (Test-Path $key) -and -not (Test-Path $shortcut)) 'removes itself from Windows'
    Assert (-not (Test-Path $planKey) -and (Get-Item $openWith).Property -notcontains 'ApronDispatch.FlightPlan') 'and from the flight plans'
    $left = @(Get-ChildItem $target -Recurse -File | ForEach-Object Name)
    Assert (($left.Count -eq 1) -and ($left[0] -eq 'my notes.txt')) "deletes its own files only (left: $($left -join ', '))"
    Assert (Test-Path (Join-Path $work 'data.json')) 'the data file stays'
} finally {
    if ((Test-Path $key) -and (Test-Path (Join-Path $target 'uninstall.exe'))) { Uninstall }
    Remove-Item -Recurse -Force $work -ErrorAction SilentlyContinue
}
Write-Host 'The setup file works.' -ForegroundColor Green
