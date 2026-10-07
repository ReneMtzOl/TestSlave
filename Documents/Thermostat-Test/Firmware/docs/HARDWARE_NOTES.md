# Hardware notes (derived from the KiCad projects in `../Project`)

Netlists were exported with `kicad-cli sch export netlist` and cross-checked against the
Fanstel BM15C/E datasheet pin table.

> **Net labels in the Main Board schematic are stale.** Labels such as `P1.02/eink/BUSY`
> do not match the pin the net is really attached to (that net lands on module pad K6 =
> **P2.08**). The firmware follows the **physical module pin names** (they match the
> datasheet: K6 = P2.08, D9 = P1.02, ...). Consider fixing the labels in KiCad.

## BM15E (nRF54L15) pin map used by the firmware

| Function | Net | Module pad | nRF54L15 pin |
|---|---|---|---|
| E-ink SCLK | FPC1.12 | E9 | P1.04 |
| E-ink MOSI (SDI) | FPC1.11 | F8 | P1.05 |
| E-ink D/C | FPC1.14 | F9 | P1.06 |
| E-ink CS | FPC1.13 | G9 | P1.07 |
| E-ink RST | FPC1.15 | G8 | P1.08 |
| E-ink BUSY | FPC1.16 | K6 | P2.08 |
| I2C SDA | all boards | B2 | P1.10 |
| I2C SCL | all boards | B3 | P1.11 |
| PIR_OUT | J4.8 -> Sensors J9.8 | K4 | P0.01 |
| TEMP_INT (TMP119 ALERT x2 + VEML6035 INT) | J4.10 / J7.4 | K2 | P0.02 |
| TCA9534 INT | U8.13 | D9 | P1.02 |
| nPM2100 GPIO1 | U1.D1 | E8 | P1.03 |
| Encoder A / B | J6.2 / J6.4 | J2 / H2 | P0.03 / P0.04 |
| SX1262 SCK/MOSI/MISO/CS | U3 | B4/B5/B6/A3 | P1.12/P1.13/P1.14/P1.09 |
| SX1262 RST/BUSY/DIO1/RF_SW | U3 | J5/K7/J4/K5 | P2.09/P2.06/P0.00/P2.10 |
| QSPI-ish flash W25Q128 | U9 | H9,J9,J8,J7,K9,K8 | P2.00..P2.05 |
| LFXO crystal Y1 | | D8 / C9 | P1.00 / P1.01 |
| SWD | J1 (1.27 mm, 2x5) | J3 / K3 / G2 | SWDIO / SWDCLK / nRESET |

The unused SX1262 / flash pins are left untouched by this firmware.

## I2C devices (one bus, 4.7 k pull-ups R10/R11)

| Part | Board | Address | Notes |
|---|---|---|---|
| TCA9534 | Main | 0x20 | A0..A2 = GND. P0/P1 LEDs, P2 USR_BTN_2, P3 USR_BTN_1, P4 RST_BTN, P5 ENC_BTN, P6 WALL_POWERED |
| TMP119 (U4) | Sensors | 0x48 | ADD0 = GND |
| TMP119 (U10) | Top | 0x49 | ADD0 = VDD_IO |
| SHT4x (U5) | Sensors | 0x44 | ordering code `SHT41-P-NF`? The driver probes 0x44..0x46 |
| DPS368 (IC1) | Sensors | 0x77 / 0x76 | see issue 2 below, driver probes both |
| VEML6035 (IC2) | Sensors | 0x29 | INT shares TEMP_INT |
| nPM2100 (U1) | Main | 0x74 | not used yet |

## Things to double check on the hardware

1. **PIR output level (R19/R20).** `J5.3 -> R19 (100 k) -> PIR_OUT`, and `R20 (200 k)`
   from PIR_OUT to GND: the MCU sees only **2/3 of the PIR output**. With VDD_IO = 3.3 V that
   is 2.2 V, below the nRF54L15 V_IH (0.7 x VDD = 2.31 V); on battery (about 3.0 V) it is
   2.0 V vs 2.1 V. If the PIR swings to VDD the input can read a *marginal* high. If the
   MCU never sees `ACTIVE`, check this first (use `chirp pir` to read the raw level).
2. **DPS368 SDO** is only routed to test point TP26 (`PDS368_INT`); in I2C mode this pin
   selects the address LSB, so a floating SDO gives an undefined address. The driver tries both.
3. **TEMP_INT** is shared by three open-drain interrupt outputs; make sure a pull-up exists
   (the firmware does not rely on it; the pin is unused for now).
4. **LFXO**: Y1 is on P1.00/P1.01 (correct XL1/XL2 pins). The firmware uses the internal RC
   low-frequency clock by default (see board defconfig) so it works even if Y1 is not fitted.
5. **P1.02 / P1.03 are the NFC pins** of the nRF54L15 (datasheet table marks D9/P1.02 "NFC pin").
   At reset `NFCT.PADCONFIG.ENABLE = 1`, which disconnects the pads from the GPIO block: they read 0
   whatever the bias and never raise interrupts (measured on this board: `chirp pin 1 2`). They carry the
   TCA9534 INT (buttons) and nPM2100 GPIO1 signals, so `src/drivers/buttons.c` clears the bit at boot
   (`NRF_NFCT->PADCONFIG = 0`). Needed in every firmware that uses these pins; NFC itself can't be used.
   For a future board revision, prefer non-NFC pins for interrupt signals.
6. **Module VDD supply pin (B8).** The (draft v0.53, BM15C) datasheet table lists pad B8 `VDD` with
   a 1.7-2.7 V range and C8 `VDDM` as the 1.8-3.6 V main supply. The design ties both to VDD_IO
   (3.0-3.3 V). The text of that table is garbled in the PDF, so verify against the current
   BM15E datasheet before building more boards.
