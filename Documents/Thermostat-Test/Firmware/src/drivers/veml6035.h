/* Vishay VEML6035 ambient light sensor (IC2, Sensors Board, addr 0x29).
 * INT pin shares the TEMP_INT net (P0.02) with the TMP119 ALERT outputs. */
#ifndef VEML6035_H_
#define VEML6035_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <stdint.h>

struct veml6035 {
	const struct device *bus;
	uint8_t range;   /* index into the auto-range table */
};

int veml6035_init(struct veml6035 *v, const struct device *bus);
int veml6035_read_mlux(struct veml6035 *v, int32_t *mlux);   /* auto-ranging, milli-lux */
void veml6035_shutdown(struct veml6035 *v);

#endif
