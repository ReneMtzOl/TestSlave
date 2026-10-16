<#
.SYNOPSIS
  Copy the freshly built images into .\release so flash.ps1 can program them on any PC with the J-Link software.
  Build first:   .\tools\fw.ps1 pristine -Variant quiet    (production image, no RTT shell)
                 .\tools\fw.ps1 pristine                   (diagnostic image with RTT shell)
#>
$ErrorActionPreference = 'Stop'
$Fw  = Split-Path -Parent $PSScriptRoot
$Out = Join-Path $Fw 'release'
New-Item -ItemType Directory -Force $Out | Out-Null

$pairs = @(
    @{ Src = Join-Path $Fw 'build_quiet\zephyr\zephyr.hex'; Dst = 'thermostat_fw.hex';       Label = 'quiet (production, no RTT shell)' },
    @{ Src = Join-Path $Fw 'build\zephyr\zephyr.hex';       Dst = 'thermostat_fw_shell.hex'; Label = 'shell (diagnostic, RTT shell + chirp commands)' }
)

Push-Location $Fw
try {
    $commit = (git rev-parse --short HEAD 2>$null)
    # release/ itself and the flash logs do not count as "uncommitted changes" of the firmware
    $dirty  = if ((git status --porcelain -- . ':(exclude)release' ':(exclude)flash_log.txt' ':(exclude)flash_last.txt' 2>$null) | Select-Object -First 1) { ' + uncommitted changes' } else { '' }
} finally { Pop-Location }

$lines = @("built: $(Get-Date -Format 'yyyy-MM-dd HH:mm')", "git  : $commit$dirty")
foreach ($p in $pairs) {
    if (Test-Path $p.Src) {
        Copy-Item $p.Src (Join-Path $Out $p.Dst) -Force
        $sha = (Get-FileHash (Join-Path $Out $p.Dst) -Algorithm SHA256).Hash.Substring(0, 12)
        $lines += ("{0,-24} {1}  sha256 {2}" -f $p.Dst, $p.Label, $sha)
        Write-Host "packaged $($p.Dst)  ($sha)"
    } else {
        Write-Warning "missing $($p.Src) - build it first"
    }
}
$lines | Set-Content -Encoding ascii (Join-Path $Out 'VERSION.txt')
Write-Host "release/VERSION.txt written."
