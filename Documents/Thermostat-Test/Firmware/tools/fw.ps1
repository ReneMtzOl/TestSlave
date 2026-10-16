<#
.SYNOPSIS
  Build / flash / debug loader for the Thermostat firmware (nRF54L15 in BM15E)
  using a SEGGER J-Link EDU Mini V2 -- command line only, no J-Flash needed.

.EXAMPLE
  .\tools\fw.ps1 build              # compile with the NCS toolchain
  .\tools\fw.ps1 flash              # program build\...\zephyr.hex and reset
  .\tools\fw.ps1 all                # build + flash + open RTT console
  .\tools\fw.ps1 rtt                # RTT log + shell (type commands, e.g. "chirp help")
  .\tools\fw.ps1 recover            # mass erase + unlock (APPROTECT) via nrfutil
  .\tools\fw.ps1 reset | probe | erase | clean | pristine
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [ValidateSet('build', 'flash', 'all', 'rtt', 'log', 'recover', 'erase', 'reset', 'probe', 'clean', 'pristine', 'help')]
    [string]$Command = 'help',

    [string]$Hex,                         # override the .hex to flash
    [int]$Seconds = 15,                   # capture time for the 'log' command
    [int]$SpeedKHz = 4000,                # SWD clock
    [string]$NcsVersion = 'v3.4.1',
    [string]$Board = 'thermostat_bm15e/nrf54l15/cpuapp',
    [string]$Snr,                         # J-Link serial number if several probes are attached
    [ValidateSet('', 'quiet')]
    [string]$Variant = ''                 # 'quiet' = no RTT shell/log (no 100 Hz poll wake-ups); builds into build_quiet/
)

$ErrorActionPreference = 'Stop'
$FwDir    = Split-Path -Parent $PSScriptRoot
$BuildName = if ($Variant) { "build_$Variant" } else { 'build' }
$BuildDir = Join-Path $FwDir $BuildName
$VariantArgs = if ($Variant) { @('--', "-DFILE_SUFFIX=$Variant") } else { @() }
$Nrfutil  = Join-Path $env:USERPROFILE 'nrf-tools\nrfutil.exe'
$Device   = 'NRF54L15_M33'
$Scratch  = Join-Path $env:TEMP 'thermostat-fw'
New-Item -ItemType Directory -Force $Scratch | Out-Null

function Get-JLinkDir {
    $c = Get-ChildItem 'C:\Program Files\SEGGER', 'C:\Program Files (x86)\SEGGER' -Directory -Filter 'JLink*' -ErrorAction SilentlyContinue |
         Where-Object { Test-Path (Join-Path $_.FullName 'JLink.exe') } |
         Sort-Object Name -Descending | Select-Object -First 1
    if (-not $c) { throw 'SEGGER J-Link software not found. Install it from https://www.segger.com/downloads/jlink/' }
    $c.FullName
}
$JLinkDir = Get-JLinkDir
$JLink    = Join-Path $JLinkDir 'JLink.exe'

function Invoke-JLinkScript([string[]]$Lines, [switch]$Quiet) {
    $f = Join-Path $Scratch 'cmd.jlink'
    $Lines | Set-Content -Encoding ascii $f
    $a = @('-device', $Device, '-if', 'SWD', '-speed', $SpeedKHz, '-autoconnect', '1', '-NoGui', '1', '-ExitOnError', '1', '-CommanderScript', $f)
    if ($Snr) { $a = @('-SelectEmuBySN', $Snr) + $a }
    $out = & $JLink @a 2>&1
    if (-not $Quiet) { $out | ForEach-Object { Write-Host $_ } }
    if ($LASTEXITCODE -ne 0) { throw "J-Link Commander failed (exit $LASTEXITCODE)" }
    $out
}

function Find-Hex {
    if ($Hex) { return (Resolve-Path $Hex).Path }
    $h = Join-Path $BuildDir 'zephyr\zephyr.hex'
    if (-not (Test-Path $h)) { throw "No zephyr.hex found. Run:  .\tools\fw.ps1 build" }
    $h
}

function Invoke-West([string[]]$WestArgs) {
    $env:ZEPHYR_BASE = "C:\ncs\$NcsVersion\zephyr"   # lets west find the NCS workspace from outside it
    & $Nrfutil sdk-manager toolchain launch --ncs-version $NcsVersion --chdir $FwDir -- west @WestArgs
    if ($LASTEXITCODE -ne 0) { throw "west $($WestArgs -join ' ') failed" }
}

switch ($Command) {
    'build' {
        Invoke-West (@('build', '-b', $Board, '-d', $BuildName, '--no-sysbuild') + $VariantArgs)
    }
    'pristine' {
        Invoke-West (@('build', '-b', $Board, '-d', $BuildName, '--no-sysbuild', '-p', 'always') + $VariantArgs)
    }
    'clean' {
        if (Test-Path $BuildDir) { Remove-Item -Recurse -Force $BuildDir }
        Write-Host 'build/ removed'
    }
    'probe' {
        Invoke-JLinkScript @('connect', 'regs', 'exit') | Out-Null
    }
    'flash' {
        $h = Find-Hex
        Write-Host "Flashing $h"
        # loadfile writes + verifies RRAM; 'r' resets, 'g' runs.
        Invoke-JLinkScript @('connect', 'r', 'h', "loadfile `"$h`"", 'r', 'g', 'exit') | Out-Null
        Write-Host 'Done. Use  .\tools\fw.ps1 rtt  to see logs.'
    }
    'erase' {
        Invoke-JLinkScript @('connect', 'erase', 'exit') | Out-Null
    }
    'reset' {
        Invoke-JLinkScript @('connect', 'r', 'g', 'exit') | Out-Null
    }
    'recover' {
        # Mass erase + remove access port protection (needs nrfutil 'device').
        $a = @('device', 'recover', '--traits', 'jlink')
        if ($Snr) { $a += @('--serial-number', $Snr) }
        & $Nrfutil @a
    }
    'rtt' {
        # JLink.exe keeps the SWD link and serves RTT on telnet :19021.
        $args2 = @('-device', $Device, '-if', 'SWD', '-speed', $SpeedKHz, '-autoconnect', '1', '-NoGui', '1')
        if ($Snr) { $args2 = @('-SelectEmuBySN', $Snr) + $args2 }
        $p = Start-Process -FilePath $JLink -ArgumentList $args2 -WindowStyle Hidden -PassThru
        try {
            Start-Sleep -Seconds 2
            Write-Host 'RTT console (Ctrl+C to quit). Type "help" or "chirp help" at the prompt.'
            & (Join-Path $JLinkDir 'JLinkRTTClient.exe')
        } finally {
            if ($p -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        }
    }
    'log' {
        $out = Join-Path $Scratch 'rtt.log'
        Remove-Item $out -ErrorAction SilentlyContinue
        $a = @('-Device', $Device, '-If', 'SWD', '-Speed', $SpeedKHz, '-RTTChannel', '0', $out)
        $p = Start-Process -FilePath (Join-Path $JLinkDir 'JLinkRTTLogger.exe') -ArgumentList $a -PassThru -WindowStyle Hidden
        try { Start-Sleep -Seconds $Seconds } finally { if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force } }
        if (Test-Path $out) {
            # strip ANSI colour codes from the Zephyr shell
            (Get-Content $out -Raw) -replace '\x1b\[[0-9;]*[A-Za-z]', '' -replace 'rtt:~\$ ', ''
        }
    }
    'all' {
        Invoke-West @('build', '-b', $Board, '-d', 'build', '--no-sysbuild')
        & $PSCommandPath flash -SpeedKHz $SpeedKHz
        & $PSCommandPath rtt -SpeedKHz $SpeedKHz
    }
    default {
        Get-Help $PSCommandPath -Detailed
    }
}
