<#
.SYNOPSIS
  Flash the thermostat firmware onto one or several boards with a SEGGER J-Link (EDU Mini works,
  no J-Flash needed). Just run it and follow the prompts.

.DESCRIPTION
  * Uses the prebuilt image in .\release (no SDK / toolchain needed on this PC, only the SEGGER J-Link software).
  * For each board: asks you to connect + power it, checks the target voltage, programs, VERIFIES, resets.
  * Prints OK / FAIL per board, a summary at the end, and appends to flash_log.txt.

.EXAMPLE
  .\flash.ps1                # normal use: flash board after board until you answer q
  .\flash.ps1 -Count 3       # exactly 3 boards, then stop
  .\flash.ps1 -Shell         # diagnostic image (RTT shell, logs) instead of the quiet production image
  .\flash.ps1 -Check         # only look for the probe, the image and the target voltage (flashes nothing)
  .\flash.ps1 -Recover       # first mass-erase / unlock each board (needs nrfutil), for protected chips
#>
[CmdletBinding()]
param(
    [int]$Count = 0,             # 0 = keep asking until you answer q
    [switch]$Shell,              # diagnostic image with RTT shell
    [string]$Hex,                # flash this .hex instead of the one in .\release
    [string]$Serial,             # J-Link serial number, if several probes are plugged in
    [int]$SpeedKHz = 4000,       # SWD clock
    [switch]$Recover,            # mass erase + unlock first (nrfutil device recover)
    [switch]$Check               # dry run: nothing is programmed
)

$ErrorActionPreference = 'Stop'
$Root    = $PSScriptRoot
$Device  = 'NRF54L15_M33'
$Scratch = Join-Path $env:TEMP 'thermostat-flash'
$LogFile = Join-Path $Root 'flash_log.txt'
$Nrfutil = Join-Path $env:USERPROFILE 'nrf-tools\nrfutil.exe'
New-Item -ItemType Directory -Force $Scratch | Out-Null

function Write-Info($m)  { Write-Host $m }
function Write-Good($m)  { Write-Host $m -ForegroundColor Green }
function Write-Bad($m)   { Write-Host $m -ForegroundColor Red }
function Write-Warn2($m) { Write-Host $m -ForegroundColor Yellow }

# ---- locate the J-Link software ------------------------------------------------------------
$jl = Get-ChildItem 'C:\Program Files\SEGGER', 'C:\Program Files (x86)\SEGGER' -Directory -Filter 'JLink*' -ErrorAction SilentlyContinue |
      Where-Object { Test-Path (Join-Path $_.FullName 'JLink.exe') } |
      Sort-Object Name -Descending | Select-Object -First 1
if (-not $jl) {
    Write-Bad 'SEGGER J-Link software not found. Install "J-Link Software and Documentation Pack" from segger.com.'
    exit 2
}
$JLink = Join-Path $jl.FullName 'JLink.exe'

# ---- pick the image --------------------------------------------------------------------------
if (-not $Hex) {
    $name = if ($Shell) { 'thermostat_fw_shell.hex' } else { 'thermostat_fw.hex' }
    $Hex = Join-Path $Root "release\$name"
}
if (-not (Test-Path $Hex)) {
    Write-Bad "Firmware image not found: $Hex"
    Write-Bad 'Build + package it with:  .\tools\fw.ps1 pristine -Variant quiet ; .\tools\make_release.ps1'
    exit 2
}
$Hex = (Resolve-Path $Hex).Path
$sha = (Get-FileHash $Hex -Algorithm SHA256).Hash.Substring(0, 12)

Write-Info '=============================================================='
Write-Info ' Thermostat firmware flasher (J-Link, no J-Flash)'
Write-Info "  image : $Hex"
Write-Info "  sha256: $sha...   size: $((Get-Item $Hex).Length) bytes"
$ver = Join-Path $Root 'release\VERSION.txt'
if (Test-Path $ver) { Get-Content $ver | ForEach-Object { Write-Info "  $_" } }
Write-Info '=============================================================='

# ---- helper: run J-Link Commander with a script ----------------------------------------------
function Invoke-JLink([string[]]$Lines) {
    $f = Join-Path $Scratch 'cmd.jlink'
    $Lines | Set-Content -Encoding ascii $f
    $a = @('-device', $Device, '-if', 'SWD', '-speed', $SpeedKHz, '-autoconnect', '1',
           '-NoGui', '1', '-ExitOnError', '1', '-CommanderScript', $f)
    if ($Serial) { $a = @('-SelectEmuBySN', $Serial) + $a }
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'      # J-Link may write progress to stderr; that is not a failure
    try { $out = & $JLink @a 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
    [pscustomobject]@{ Exit = $LASTEXITCODE; Text = ($out -join "`n") }
}

function Get-VTref([string]$text) {
    if ($text -match 'VTref=([0-9.]+)\s*V') { return [double]$Matches[1] }
    return $null
}

function Test-Target {
    # returns @{ Ok; VTref; Why }
    $r = Invoke-JLink @('connect', 'exit')
    $v = Get-VTref $r.Text
    if ($r.Text -match 'Could not find emulator|No J-Link found|Cannot connect to J-Link|not found') {
        return @{ Ok = $false; VTref = $v; Why = 'J-Link probe not found (USB cable?)' }
    }
    if ($null -ne $v -and $v -lt 1.7) {
        return @{ Ok = $false; VTref = $v; Why = ('target voltage {0:N2} V is too low: power the board (>= 2.5 V) and check the ribbon cable orientation (pin 1)' -f $v) }
    }
    $connected = ($r.Text -match 'Found Cortex-M33|CPUID register|Found SW-DP')
    if (-not $connected) {
        return @{ Ok = $false; VTref = $v; Why = 'could not connect to the nRF54L15 (cable, power, or the chip is protected: try -Recover)' }
    }
    return @{ Ok = $true; VTref = $v; Why = '' }
}

if ($Check) {
    $t = Test-Target
    if ($t.Ok) { Write-Good ("Probe OK, target voltage {0:N2} V, core reachable." -f $t.VTref); exit 0 }
    Write-Bad "Check failed: $($t.Why)"; exit 1
}

# ---- main loop -------------------------------------------------------------------------------
$results = @()
$n = 0
while ($true) {
    if ($Count -gt 0 -and $n -ge $Count) { break }
    $next = $n + 1
    $prompt = if ($Count -gt 0) { "Board $next of ${Count}" } else { "Board $next" }
    Write-Info ''
    $ans = Read-Host "$prompt : connect the J-Link, power the board, then press ENTER (q = finish)"
    if ($ans -match '^(q|quit|salir)$') { break }
    $n = $next

    $done = $false
    $why = ''
    $note = ''
    $vt = $null
    for ($try = 1; $try -le 3 -and -not $done; $try++) {
        $t = Test-Target
        $vt = $t.VTref
        if (-not $t.Ok) {
            Write-Warn2 "  [$try/3] $($t.Why)"
            if ($try -lt 3) {
                $a2 = Read-Host '  fix it and press ENTER to retry (s = skip this board)'
                if ($a2 -match '^(s|skip)$') { $why = 'skipped'; break }
            } else { $why = $t.Why }
            continue
        }

        if ($Recover) {
            if (Test-Path $Nrfutil) {
                Write-Info '  recovering (mass erase + unlock)...'
                $ra = @('device', 'recover', '--traits', 'jlink')
                if ($Serial) { $ra += @('--serial-number', $Serial) }
                & $Nrfutil @ra | Out-Null
            } else { Write-Warn2 '  -Recover needs nrfutil (not found); continuing without it.' }
        }

        Write-Info ("  programming (target {0:N2} V)..." -f $vt)
        # loadfile erases only what it needs, writes, and verifies; then reset + run.
        $r = Invoke-JLink @('connect', 'r', 'h', "loadfile `"$Hex`"", 'r', 'g', 'exit')
        $r.Text | Set-Content -Encoding ascii (Join-Path $Root 'flash_last.txt')   # raw J-Link output, for troubleshooting
        $verified = ($r.Text -match 'Verifying flash[^\n]*Done')    # written and read back
        $upToDate = ($r.Text -match 'Contents already match')       # compared: the board already had this exact image
        $okProg = ($r.Exit -eq 0) -and ($verified -or $upToDate) -and
                  ($r.Text -cnotmatch 'Error occurred|ERROR|Failed to|Cannot connect')
        if ($okProg) {
            $done = $true
            if ($upToDate -and -not $verified) { $note = ' (already had this image; verified by compare)' }
        } else {
            $why = 'programming/verify failed'
            Write-Warn2 "  [$try/3] $why"
            $r.Text -split "`n" | Where-Object { $_.Trim() } | Select-Object -Last 6 |
                ForEach-Object { Write-Warn2 ('      ' + ($_ -replace '\[\d+%\]', '')) }
            Write-Warn2 ('      (full output: ' + (Join-Path $Root 'flash_last.txt') + ')')
        }
    }

    $stamp = Get-Date -Format 'yyyy-MM-dd HH:mm:ss'
    if ($done) {
        Write-Good ("  Board $n : OK  (programmed and verified)$note")
        $results += [pscustomobject]@{ Board = $n; Result = 'OK'; Note = $note.Trim() }
        Add-Content -Path $LogFile -Value ("{0}  board {1}  OK    {2}  sha256 {3}  VTref {4}" -f $stamp, $n, (Split-Path $Hex -Leaf), $sha, $vt)
    } else {
        Write-Bad ("  Board $n : FAIL  ($why)")
        $results += [pscustomobject]@{ Board = $n; Result = 'FAIL'; Note = $why }
        Add-Content -Path $LogFile -Value ("{0}  board {1}  FAIL  {2}  sha256 {3}  {4}" -f $stamp, $n, (Split-Path $Hex -Leaf), $sha, $why)
    }
}

Write-Info ''
Write-Info '================ summary ================'
if ($results.Count -eq 0) { Write-Info 'No boards flashed.' }
else {
    $results | Format-Table -AutoSize | Out-String | Write-Host
    $bad = @($results | Where-Object { $_.Result -ne 'OK' }).Count
    if ($bad -eq 0) { Write-Good "All $($results.Count) board(s) flashed and verified." }
    else { Write-Bad "$bad of $($results.Count) board(s) FAILED. Log: $LogFile" }
}
Write-Info "Log: $LogFile"
