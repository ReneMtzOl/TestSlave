# Informe: chirrido audible al refrescar la pantalla (alimentación por batería)

Fecha de las pruebas: 2026-10-07. Placa: Main Board con BM15E (nRF54L15), nPM2100, e-ink ET042EP02-YR 4.26" (800x480, SSD1677).
Firmware: este repositorio (`Firmware/`), herramientas `chirp ...` por consola RTT.

## Resumen

El chirrido aparece **solo cuando el boost del nPM2100 está conmutando** y la placa hace un refresco de pantalla.
No depende de la fuente de laboratorio, ni del PIR, ni de las lecturas I²C.

## Qué se probó y qué resultó

| Prueba | Resultado |
|---|---|
| PIR tapado, 3 rondas × (reposo / refrescos / sensores / reposo), `chirp ab 20 3` | **0 flancos** del PIR en todas las fases: el PIR no se perturba por pantalla ni sensores |
| Alimentación 24 V (buck AP63201) | sin chirrido |
| 2 baterías en serie (≈3.1–3.2 V, boost en pass-through) | sin chirrido |
| Fuente conmutada a 1.5 V | chirrido fuerte durante el refresco |
| **Una celda real de 1.5 V** | chirrido durante el refresco (descarta que sea la fuente conmutada) |
| Barrido de la fuente 3.0 → 1.9 V con `chirp pmic log` | el chirrido se oye **durante todo el barrido**, mientras el boost conmuta (modo LP de 3.0 a 2.3 V, HP de 2.2 V hacia abajo) |

### Telemetría del nPM2100 durante el barrido (VBAT medida por el propio PMIC)

| VBAT | Modo del boost | VOUT |
|---|---|---|
| 3.0 → 2.3 V | LP | estable ≈3.05–3.09 V |
| 2.2 V (piso `VBATMIN` programado en 2.2 V) | HP | cae a 2.7 → 2.4 V |
| 2.1 – 1.9 V | HP | **oscila** entre ≈2.0 y 2.7 V (ciclo ≈3 s) |

- Con el piso de batería programado el boost no corta de forma limpia: se comporta como limitador de corriente y la salida oscila.
  Se retiró del firmware (por defecto `NPM_VBATMIN_MV = 0`); `chirp pmic restore` devuelve el PMIC a sus valores de hardware.
- Con VOUT programado en 2.8 V el PMIC pasó a pass-through a VBAT = 3.0 V (VOUT 3.0 V, boost inactivo), como era de esperar.

### Lo que está descartado

- La fuente de laboratorio (la celda real también chirría).
- El PIR y las lecturas de sensores (0 flancos del PIR con la lente tapada; sensores solos no producen el sonido).
- La electrónica del propio panel como origen único: con el boost en pass-through el mismo refresco no suena.

### Lo que **no** está confirmado

- Qué componente vibra (L5, los cerámicos de VBAT/VOUT/VINT o el layout).
- Si el modo HP forzado elimina el sonido a cualquier voltaje (a 2.2 V y menos se oyó igual).
- Un refresco del e-ink dio timeouts de 12 s en un momento de las pruebas con VOUT reprogramado; con los ajustes de fábrica el refresco completo dura 3.6 s. Causa no aislada.

## Hallazgos de BOM y diseño

- **L5 (inductor del boost del nPM2100):** Murata LQM18PN2R2MFRL, 2.2 µH ±20 %, 0603, 750 mA nominales, 300 mΩ.
  Nordic pide 2.2 µH, DCR < 150 mΩ e Isat > 0.55 A, y su BOM de referencia ofrece una variante 0603 (DCR < 300 mΩ) y otra **0806 (DCR < 150 mΩ)**.
  L5 cumple la variante 0603 justo en el límite, sin margen. La Isat real de esta pieza no se pudo confirmar.
- **L2** (6.8 µH, TDK VLS4012CX-6R8M-1) es el inductor del buck de 24 V (AP63201): no interviene con baterías.
- **BOM inconsistente:** `BOM_LCSC_Battery_Stat_Main_Updated.xlsx` tiene dos filas para L2 (3.9 µH PIO54-3R9MT `C5343976` y 6.8 µH VLS4012CX `C2997593` "New"). El esquemático usa 6.8 µH. Limpiar la fila vieja.
- **Capacitores:** 3 × 22 µF 16 V X5R 0805 en VBAT (Nordic pide ≥ 10 µF X5R), 10 µF en VOUT (pide 2.2 µF), 10 µF en VINT (pide 10–120 µF), 2.2 µF en VOUTLDO. Cumplen. Los cerámicos grandes pueden vibrar con corriente pulsada.
- **Rango del PMIC:** entrada 0.7–3.4 V, soporta hasta dos alcalinas en serie. Con VSET abierto la salida es 3.0 V, por lo que con 2S el boost conmuta en cuanto VBAT < 3.0 V (la mayor parte de la descarga útil).
- **Otras notas de hardware:** ver `HARDWARE_NOTES.md` (BUSY en P2.08 sin GPIOTE, pines NFC P1.02/P1.03, divisor R19/R20 del PIR, pin VDD del módulo).

## Opciones de inductor para sustituir L5 (todas 2.2 µH, tamaño 0806 / 2016)

Criterio de Nordic: 2.2 µH, **DCR < 150 mΩ**, **Isat > 0.55 A**. Los datos de la tabla salen de los listados de distribuidores; verificar contra la hoja del fabricante antes de comprar.

| Pieza | DCR máx. | Corriente | Nota |
|---|---|---|---|
| Murata **DFE201612E-2R2M=P2** | 116 mΩ | Isat 2.1 A (Itemp 1.8 A) | Mayor margen en DCR y saturación; primera opción |
| Murata **DFE201610E-2R2M=P2** | 140 mΩ | ≈1.7–1.9 A (según distribuidor) | Cumple, margen de DCR menor |
| TDK **MLP2016H2R2MT0S1** | por confirmar | por confirmar | Citado por Nordic como opción del nPM2100 EK |
| Samsung **CIGT201610EH2R2MNE** | por confirmar | por confirmar | Citado por Nordic como opción del nPM2100 EK |

Cambiar de 0603 a 0806 implica ajustar la huella de L5 en el PCB (la pieza es más grande).

## Experimentos propuestos

1. **Intercambiar L5** por una de las piezas de la tabla en una tarjeta que chirría. Si baja o desaparece, el inductor era el límite.
2. **Tocar con un palito de plástico** L5 y los cerámicos (C54, C58, C59, C19, C17) durante el refresco: la pieza que calla al apretarla es la que vibra.
3. **Osciloscopio** con acople AC en VBAT y VOUT (TP43) durante el refresco, para medir la frecuencia del rizado.
4. **Cambiar o poner en paralelo** los 22 µF de VBAT por otros de menor valor o de otro fabricante.
5. Si nada de lo anterior funciona: arquitectura sin boost audible (2S directo, tolerable salvo la flash W25Q128 que pide 2.7 V) con un supervisor de voltaje en hardware para el apagado limpio.

## Herramientas del firmware usadas (consola RTT: `.\tools\fw.ps1 rtt`)

`chirp tour`, `chirp ab`, `chirp burst`, `chirp pmic` (lee VBAT/VOUT/modo, `hp|lp|pass|nohp|auto`, `vout <mV>`, `vbatmin <mV>`, `watch <s>`, `log <s>`, `dump`, `restore`), `chirp log`.
