/* TI TMP119 high accuracy temperature sensor. U4 (Sensors Board, ADD0=GND -> 0x48),
 * U10 (Top Board, ADD0=VDD -> 0x49). ALERT pins are wired to TEMP_INT (P0.02). */
#ifndef TMP119_H_
#define TMP119_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <stdint.h>

#define TMP119_ADDR_GND 0x48
#define TMP119_ADDR_VCC 0x49

int tmp119_probe(const struct device *bus, uint8_t addr);                 /* checks device ID 0x2117 */
int tmp119_read_mc(const struct device *bus, uint8_t addr, int32_t *mdeg); /* one-shot, milli-degC */

#endif
