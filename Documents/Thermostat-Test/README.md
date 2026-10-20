# Thermostat (battery-powered, BM15E / nRF54L15)

| Folder | What it is |
|---|---|
| `Firmware/` | Zephyr / nRF Connect SDK firmware, drivers, J-Link flasher, test tools, reports. **Start with `Firmware/README.md`.** |
| `Project/Main Board` | KiCad project: BM15E (nRF54L15), nPM2100 PMIC, TPS2116 mux, AP63201 buck, e-ink FPC, SX1262, flash |
| `Project/Sensors Board` | KiCad project: TMP119, SHT4x, DPS368, VEML6035, PIR |
| `Project/Top Board` | KiCad project: TMP119, two push buttons |
| `Project/Encoder` | KiCad project: rotary encoder |
| `Project/BOM` | Bills of materials (xlsx) |

Each board folder also has `production/` (Gerbers, BOM, positions, netlist) as sent for manufacturing.
Generated KiCad history, backups and lock files are not versioned (see `.gitignore`).

## Where the work stands (2026-10)

* Firmware drivers are done and verified on hardware: e-ink SSD1677 800x480, TMP119 x2, SHT4x, DPS368, VEML6035,
  TCA9534 buttons, PIR, nPM2100 readout.
* **Open issue:** an audible chirp while the nPM2100 boost is switching and the e-ink refreshes.
  Everything measured, ruled out and still open is in `Firmware/docs/CHIRP_REPORT.md`
  (latest lead: too much capacitance on the PMIC VOUT net; datasheet allows 0.7-15 uF effective).
* Pin map and schematic findings: `Firmware/docs/HARDWARE_NOTES.md`.
