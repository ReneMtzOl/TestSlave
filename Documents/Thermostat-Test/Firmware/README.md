# Thermostat firmware (BM15E / nRF54L15)

Zephyr app on nRF Connect SDK **v3.4.1** (installed in `C:\ncs`, `nrfutil` in `%USERPROFILE%\nrf-tools`).

* E-ink: **ET042EP02-YR 4.26" 800x480, SSD1677** (own driver `src/drivers/ssd168x.c`, full + partial refresh, deep sleep)
* Sensors (own drivers): TMP119 x2 (0x48 / 0x49), SHT4x (0x44), DPS368 (0x77), VEML6035 (0x29), TCA9534 (0x20)
* PIR on P0.01 with 20 ms debounce, warm-up gate and µs time-stamped event log
* UI laid out inside the visible enclosure circle (default 440 px, `UI_CIRCLE_DIAMETER`), proportional Montserrat fonts
* Top Board buttons: SW2 / SW4 start a 10-refresh burst (SW2 holds the PMIC boost in HP, SW4 in pass-through, for noise tests)
* nPM2100 boost held in HP during each active period to avoid the audible chirp (see `docs/CHIRP_REPORT.md`)
* Two builds: **quiet** (`-Variant quiet`, production: no shell/log/RTT) and **shell** (default build: RTT shell + `chirp` commands)
* Console + shell over **SEGGER RTT** (no UART on the board)

## Set up a new PC

1. Install the **SEGGER J-Link Software and Documentation Pack** (segger.com). A J-Link EDU Mini is enough; J-Flash is not used.
2. Install **Git** and (optional, for the helper scripts) **Python 3** with `pip install pillow`.
3. Get the Nordic tools and SDK (about 4 GB download, about 10 GB on disk), in PowerShell:
   ```powershell
   New-Item -ItemType Directory -Force "$env:USERPROFILE\nrf-tools" | Out-Null
   Invoke-WebRequest -UseBasicParsing -OutFile "$env:USERPROFILE\nrf-tools\nrfutil.exe" `
     -Uri "https://files.nordicsemi.com/artifactory/swtools/external/nrfutil/executables/x86_64-pc-windows-msvc/nrfutil.exe"
   & "$env:USERPROFILE\nrf-tools\nrfutil.exe" install sdk-manager device
   & "$env:USERPROFILE\nrf-tools\nrfutil.exe" sdk-manager install v3.4.1 --install-dir C:\ncs
   ```
   `tools\fw.ps1` expects exactly these two locations (`C:\ncs\v3.4.1` and `%USERPROFILE%\nrf-tools\nrfutil.exe`).
   If the install ends with "Acceso denegado / Failed to move unpacked SDK bundle", run the last command again (it reuses the downloads).
   The "Unable to create symlinks" warning is harmless (only example/test folders are affected).
4. Clone this repository and work from `Documents\Thermostat-Test\Firmware`:
   ```powershell
   git clone https://github.com/ReneMtzOl/TestSlave.git
   ```
5. Build and flash:
   ```powershell
   .\tools\fw.ps1 pristine -Variant quiet     # production image  -> build_quiet\zephyr\zephyr.hex
   .\tools\fw.ps1 pristine                    # shell image       -> build\zephyr\zephyr.hex
   .\flash.ps1                                # flash release\thermostat_fw.hex (no SDK needed for this step)
   ```
   If PowerShell blocks scripts, use `powershell -ExecutionPolicy Bypass -File .\flash.ps1` or the `flash.cmd` wrapper.
6. Open the boards in **KiCad 10** (`Project\<board>\<board>.kicad_pro`). Netlists for firmware work are exported with
   `kicad-cli sch export netlist --format kicadxml`.

Gotchas learned while building this (details in the docs): after editing `Kconfig` or `prj*.conf` use `pristine`;
keep the J-Link cable's pin 1 on J1 pin 1 (VTref must read about 3 V in `.\tools\fw.ps1 probe`);
P1.02/P1.03 are NFC pins (cleared at boot in `src/drivers/buttons.c`); BUSY on P2.08 can only be polled.

## Commands (J-Link EDU Mini, no J-Flash needed)

```powershell
.\tools\fw.ps1 build      # compile
.\tools\fw.ps1 flash      # program + verify + reset (J-Link Commander, device NRF54L15_M33)
.\tools\fw.ps1 all        # build + flash + RTT console
.\tools\fw.ps1 rtt        # interactive console (type: chirp help)
.\tools\fw.ps1 log -Seconds 20   # capture RTT output non-interactively
.\tools\fw.ps1 recover    # mass erase + unlock (nrfutil), if the chip is protected
.\tools\fw.ps1 pristine   # clean rebuild (use it after editing prj.conf / Kconfig)
python tools\rtt_cmd.py "chirp status" "chirp draw" --wait 6   # scripted shell commands
```

## Chasing the audible squeal (PIR + refresh)

All activities are time-stamped in `evlog` (PIR edges, refresh begin/end, sensor reads).
Run one thing at a time and listen:

| Command | What it exercises |
|---|---|
| `chirp eink part 20 2000` / `chirp eink full 5 6000` | display refreshes only |
| `chirp sens 100 100` | I2C sensor reads only |
| `chirp combo 20 3000 0` | sensors then refresh (the reported scenario) |
| `chirp overlap 10 3000` | sensor reads *while* the panel is BUSY |
| `chirp busy poll 1` / `chirp busy lazy` | BUSY polled at 1 kHz vs. sleeping through the refresh |
| `chirp sleep off` | keep the panel awake between refreshes |
| `chirp pir off` | disable the PIR interrupt |
| `chirp log` | timeline + how many PIR edges fall inside a refresh window |

Display helpers: `chirp panel [w h]`, `chirp frame` (edge frame to verify geometry),
`chirp rot <0..3>`, `chirp guide on|off` (draws the visible-circle outline), `chirp draw`.

BUSY is on **P2.08, which has no GPIOTE on the nRF54L15**, so it can only be polled.
Moving BUSY to a P0/P1 pin in the next board revision would allow a true interrupt wait.

PMIC / boost tools: `chirp pmic` (VBAT, VOUT, boost mode), `chirp pmic hp|lp|pass|auto`, `vout <mV>`, `vbatmin <mV>`,
`watch <s>`, `log <s>`, `dump`, `restore`. The bottom row of the screen shows `VBAT` and the boost mode.
Findings and tests: `docs/CHIRP_REPORT.md`.

See `docs/HARDWARE_NOTES.md` for the pin map and schematic findings.

## Flash one or more boards (J-Link EDU Mini, no J-Flash)

Double-click `flash.cmd` (or run `.\flash.ps1 -Count 3`). It uses the prebuilt images in `release/`
(`thermostat_fw.hex` = quiet production image, `thermostat_fw_shell.hex` = diagnostic, use `-Shell`),
checks the target voltage, programs, verifies and resets each board, then prints a summary and appends to `flash_log.txt`.
Options: `-Check` (dry run), `-Recover` (mass erase first), `-Serial <n>`, `-Hex <file>`.
After changing the firmware: `.\tools\fw.ps1 pristine -Variant quiet`, `.\tools\fw.ps1 pristine`, `.\tools\make_release.ps1`.
Note: SEGGER licenses the EDU/EDU Mini for non-commercial use; check this before using it on production units.
