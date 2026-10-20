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

- **Capacitores C58, C59 (VBAT) y C19 (VOUT):** quitados, y con L5 de 6.8 µH además: el chirrido sigue igual (pruebas del usuario).
- **El inductor L5 como causa:** al sustituirlo por uno de 2.2 µH con 1.4 A de saturación (prueba del usuario) el chirrido es idéntico. La saturación del inductor no es el origen.
- La fuente de laboratorio (la celda real también chirría).
- El PIR y las lecturas de sensores (0 flancos del PIR con la lente tapada; sensores solos no producen el sonido).
- La electrónica del propio panel como origen único: con el boost en pass-through el mismo refresco no suena.

### Lo que **no** está confirmado

- Qué componente vibra (tras descartar L5: los cerámicos de VBAT/VOUT/VINT, o el comportamiento del propio PMIC bajo la carga pulsada del refresco).
- Si el modo **HP forzado con VBAT estable** (p. ej. 2.8 V, sin piso `VBATMIN`) elimina el sonido: el único HP probado fue mezclado con la oscilación a 2.2 V.
- Si el modo HP forzado elimina el sonido a cualquier voltaje (a 2.2 V y menos se oyó igual).
- Un refresco del e-ink dio timeouts de 12 s en un momento de las pruebas con VOUT reprogramado; con los ajustes de fábrica el refresco completo dura 3.6 s. Causa no aislada.

## Pruebas adicionales (sin debugger, solo fuente + firmware de pruebas)

- **Pass-through = silencio** (VOUT reprogramado a 2.8 V con la fuente a 3.0 V): mismo voltaje, misma carga, mismos componentes; solo cambia que el boost no conmuta. El sonido lo produce la conmutación del boost.
- **Quitar C58/C59/C19 y L5 de 6.8 µH, a 2.4 V:** sigue sonando, **también en reposo**.
- **Datos de la hoja de Nordic (v0.7):** corriente de reposo de la batería por modo: pass-through 170 nA, ULP 300 nA, LP 2.7 µA, **HP 7.2 mA**.
  El modo HP no es viable en un producto a pilas; ULP/LP regulan por ráfagas y a carga muy baja esas ráfagas pueden caer en banda audible. En LP/HP forzado el boost aún puede entrar en pass-through si VBAT > VTARGET + 100 mV.
- **Sondeo de la consola RTT:** el firmware de pruebas tiene `SHELL_RTT_RX_POLL_PERIOD = 10 ms`: la CPU despierta a 100 Hz aunque no haya debugger. Eso puede contribuir al sonido en reposo.
  Se añadió la variante **quiet** (`prj_quiet.conf`, sin shell, sin logs, sin RTT) para medir el ruido real:
  `.\tools\fw.ps1 pristine -Variant quiet` y `.\tools\fw.ps1 flash -Variant quiet` (compila en `build_quiet/`).
- **Restricción del producto:** la flash W25Q128 se usará para guardar datos periódicamente con baterías. Su mínimo es **2.7 V**, así que `NPM_VOUT_MV` no puede bajar de ~2.8 V si se escribe en la flash; el pass-through como mitigación solo cubre VBAT > ~2.8 V. Las escrituras/borrados a flash además son cargas pulsadas de decenas de mA sobre el boost.


## Mitigacion por firmware: HP durante el ciclo activo (resultados del usuario)

El firmware mantiene el boost en HP (2 MHz) durante cada ciclo activo (lectura de sensores + dibujo + refresco + deep-sleep del panel)
y lo devuelve a automatico despues (`NPM_REFRESH_MODE = 1`, `NPM_HP_HEAD_MS = 20`, `NPM_HP_TAIL_MS = 100`).
Variante silenciosa (`-Variant quiet`, sin consola RTT), DP832A con limite de 50 mA:

| Fuente | Prueba | Resultado |
|---|---|---|
| 3.2 V | mano frente al PIR | silencio total (pass-through) |
| 3.0 / 2.9 / 2.8 / 2.5 V | mano frente al PIR | suena poco |
| 2.5 V | solo refrescos | casi silencioso, rafagas muy pequenas |
| 2.5 V, tras HP durante todo el ciclo y sin sondeo rapido en sensores | PIR / refrescos | residuo "mucho menor, casi no se oye" |

Sin modo forzado el refresco suena "muy feo". Con HP o pass-through forzados durante el refresco queda casi silencioso.
**Pendiente:** el requisito del producto es silencio absoluto; con esta mitigacion queda un residuo casi inaudible. Siguientes pasos en
`docs/` y en el prompt de pruebas de cambio dinamico LP/HP.

## Pruebas con capacitores de tantalio (usuario, 2026-10-16)

Tantalio usado: T58MM226M6R3C0300 (22 uF, 6.3 V). Nivel medido de oído; cambios de uno en uno.

| Prueba | Cambio | Resultado |
|---|---|---|
| 1 | Tantalio **encima** de C19 (VOUT del nPM2100, cerámico 10 uF se queda) | suena **peor** |
| 2 | Quitar C59, **C54 (VBAT) sustituido por tantalio**, dejar C58 | sigue sonando |
| 3 | **Solo C19 (VOUT) sustituido** por tantalio | suena poco, pero se oye |

Lectura: el nodo que importa es **VOUT**, no la entrada (VBAT). Sumar capacidad a VOUT empeora.
La hoja de Nordic (v0.7) da la **capacidad efectiva en el pin VOUT: min 0.7 uF, max 15 uF** (VBAT min 3.5 uF, VINT min 3.5 uF).
En esta placa VOUT alimenta a VDD_IO a traves del TPS2116 (conduccion de pocos miliohms), asi que el PMIC "ve" tambien los cerámicos de VDD_IO
(C18 10, C24 10, C53 22, C55 4.7, C60 4.7, C29 1 uF, mas 100 nF): del orden de 60 uF nominales, muy por encima del maximo de 15 uF aun con el derrateo por voltaje.
Hipotesis (no verificada): el exceso de capacidad en VOUT desestabiliza la regulacion por rizado de los modos LP/ULP; el ESR del tantalio amortigua.
Esto tambien contradice la sugerencia anterior de "aumentar mucho la capacidad" en VDD_IO: sin aislamiento puede empeorar.

## Hallazgos de BOM y diseño

- **L5 (inductor del boost del nPM2100):** Murata LQM18PN2R2MFRL, 2.2 µH ±20 %, 0603, 750 mA nominales, 300 mΩ.
  Nordic pide 2.2 µH, DCR < 150 mΩ e Isat > 0.55 A, y su BOM de referencia ofrece una variante 0603 (DCR < 300 mΩ) y otra **0806 (DCR < 150 mΩ)**.
  L5 cumple la variante 0603 justo en el límite, sin margen. La Isat real de esta pieza no se pudo confirmar.
- **L2** (6.8 µH, TDK VLS4012CX-6R8M-1) es el inductor del buck de 24 V (AP63201): no interviene con baterías.
- **BOM inconsistente:** `BOM_LCSC_Battery_Stat_Main_Updated.xlsx` tiene dos filas para L2 (3.9 µH PIO54-3R9MT `C5343976` y 6.8 µH VLS4012CX `C2997593` "New"). El esquemático usa 6.8 µH. Limpiar la fila vieja.
- **Capacitores:** 3 × 22 µF 16 V X5R 0805 en VBAT (Nordic pide ≥ 10 µF X5R), 10 µF en VOUT (pide 2.2 µF), 10 µF en VINT (pide 10–120 µF), 2.2 µF en VOUTLDO. Cumplen. Los cerámicos grandes pueden vibrar con corriente pulsada.
- **Rango del PMIC:** entrada 0.7–3.4 V, soporta hasta dos alcalinas en serie. Con VSET abierto la salida es 3.0 V, por lo que con 2S el boost conmuta en cuanto VBAT < 3.0 V (la mayor parte de la descarga útil).
- **Otras notas de hardware:** ver `HARDWARE_NOTES.md` (BUSY en P2.08 sin GPIOTE, pines NFC P1.02/P1.03, divisor R19/R20 del PIR, pin VDD del módulo).

## Opciones de inductor para sustituir L5 (2.2 µH)

Criterio de Nordic: 2.2 µH, **DCR < 150 mΩ** (variante 0603 de su BOM: < 300 mΩ), **Isat > 0.55 A**.
Los datos salen de listados de distribuidores y buscadores; **verificar contra la hoja del fabricante antes de comprar**.
Medidas: 0603 = 1.6 x 0.8 mm, 0805 = 2.0 x 1.25 mm, 0806 = 2.0 x 1.6 mm (L5 actual es 0603).

### 0805 (2012 métrico), para montar a mano

| Pieza | DCR máx. | Corriente | Nota |
|---|---|---|---|
| Murata **DFE201210U-2R2M-P2** | 228 mΩ | 1.2 A nominal, **Isat 2 A** | Blindado, metal alloy. Isat mucho mayor que L5; DCR cumple la variante 0603 de Nordic (<300 mΩ) pero no la 0806 (<150 mΩ) |
| Murata DFE201210S-2R2M-P2 | 155 mΩ | 1.5 A nominal, Isat 2.1 A | **Obsoleta** (descontinuada); solo si queda stock |
| TDK **TMS201210ALM-2R2MTAA** | por confirmar | 1.3 A (listado) | Sin DCR/Isat verificados; confirmar en la hoja |
| Murata LQM21PN2R2NGCD | 288 mΩ | 800 mA | Equivalente a L5 (multicapa, ±30 %), no aporta mejora |

### 0806 (2016 métrico), cumplen la variante 0806 de Nordic (algo más anchos que 0805)

| Pieza | DCR máx. | Corriente | Nota |
|---|---|---|---|
| Murata **DFE201612E-2R2M=P2** | 116 mΩ | Isat 2.1 A (Itemp 1.8 A) | Mejor margen de DCR y saturación |
| Murata **DFE201610E-2R2M=P2** | 140 mΩ | ≈1.7–1.9 A (según distribuidor) | Cumple, margen de DCR menor |
| TDK MLP2016H2R2MT0S1 | por confirmar | por confirmar | Citado por Nordic para el nPM2100 EK |
| Samsung CIGT201610EH2R2MNE | por confirmar | por confirmar | Citado por Nordic para el nPM2100 EK |
| TDK TFM201610ALM-2R2MTAA | 146 mΩ | 2.1 A | Película delgada, blindado |

### 0603 (misma huella que L5)

No encontré una opción 0603 claramente mejor que L5 con datos verificables (DCR < 150 mΩ no se ve en 0603). Lo más cercano:

| Pieza | DCR máx. | Corriente | Nota |
|---|---|---|---|
| Murata **LQM18PN2R2MGHD** | por confirmar | 1.15 A (listado) | Misma familia que L5 con mayor corriente nominal; verificar DCR |
| Murata LQM18PN2R2MFHD / MDHD | por confirmar | 700 / 650 mA | Equivalentes o peores que L5 (750 mA) |
| TDK MLP1608V2R2BT0S1 | por confirmar | 0.6 A | Cumple Isat mínima con poco margen |
| Taiyo Yuden BRL1608T2R2M | 400 mΩ | 500 mA | **No recomendada**: DCR e Isat peores que lo pedido |

Nota: el nombre `DFE18SAN2R2ME0` no corresponde a una pieza existente (la serie DFE18SA llega a 1 µH); no usarlo.

### Cómo montar un 0805/0806 sobre la huella 0603

La pieza es más larga que las pads 0603, así que queda apoyada sobre ambas pads con voladizo. Soldar con flux y poca soldadura, puentear si hace falta con un hilo fino; revisar con lupa que no toque componentes vecinos ni el plano.

## Experimentos propuestos

1. ~~Intercambiar L5~~ Hecho por el usuario con un inductor de 1.4 A de saturación: sin cambio. L5 descartado.
1a. Hecho: quitar C58, C59 y C19, y L5 de 6.8 µH: sin cambio. **Pendientes: C17 (VINT, 10 µF 1206) y C16, que no se han tocado.**
1b. **Modos del boost a voltaje fijo** (2.8 V): `chirp pmic hp`, `nohp`, `lp`, `auto` y en cada uno `chirp burst`, para ver si algún modo elimina el sonido.
2. **Tocar con un palito de plástico** L5 y los cerámicos (C54, C58, C59, C19, C17) durante el refresco: la pieza que calla al apretarla es la que vibra.
3. **Osciloscopio** con acople AC en VBAT y VOUT (TP43) durante el refresco, para medir la frecuencia del rizado.
4. **Cambiar o poner en paralelo** los 22 µF de VBAT por otros de menor valor o de otro fabricante.
5. Si nada de lo anterior funciona: arquitectura sin boost audible (2S directo, tolerable salvo la flash W25Q128 que pide 2.7 V) con un supervisor de voltaje en hardware para el apagado limpio.

## Herramientas del firmware usadas (consola RTT: `.\tools\fw.ps1 rtt`)

`chirp tour`, `chirp ab`, `chirp burst`, `chirp pmic` (lee VBAT/VOUT/modo, `hp|lp|pass|nohp|auto`, `vout <mV>`, `vbatmin <mV>`, `watch <s>`, `log <s>`, `dump`, `restore`), `chirp log`.
