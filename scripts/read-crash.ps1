<#
.SYNOPSIS
    Shows a crash report with the function and the line of every call in Apron Dispatch.

.DESCRIPTION
    Needs the symbols of exactly the version that crashed: ApronDispatch.debug from ApronDispatch-<version>-symbols.zip
    on its Releases page, or an ApronDispatch.exe from your own build. Calls in other libraries stay as they are.

.EXAMPLE
    .\scripts\read-crash.ps1 crash-20261216-184015.txt ApronDispatch.debug
#>
param(
    [Parameter(Mandatory)][string]$Report,
    [Parameter(Mandatory)][string]$Symbols,
    [string]$Msys2Root = $(if ($env:MSYS2_ROOT) { $env:MSYS2_ROOT } else { 'C:\msys64' })
)
$ErrorActionPreference = 'Stop'
$bin = Join-Path $Msys2Root 'mingw64\bin'
$header = & (Join-Path $bin 'objdump.exe') -p $Symbols | Select-String '^ImageBase\s+([0-9a-fA-F]+)'
if (-not $header) { throw "$Symbols is not a program or a symbols file" }
$base = [Convert]::ToInt64($header.Matches[0].Groups[1].Value, 16)
$first = $true
foreach ($line in Get-Content -Encoding UTF8 $Report) {
    $line
    if ($line -notmatch '^\s+\S+ \+ 0x[0-9A-F]+$') { continue }
    if ($line -match '^\s+ApronDispatch\.exe \+ 0x([0-9A-F]+)$') {
        # All but the first are where the call returns to, which can already be the next line.
        $address = $base + [Convert]::ToInt64($Matches[1], 16) - [int](-not $first)
        & (Join-Path $bin 'addr2line.exe') -e $Symbols -f -C -i -p ('0x{0:X}' -f $address) | ForEach-Object { "        $_" }
    }
    $first = $false
}
