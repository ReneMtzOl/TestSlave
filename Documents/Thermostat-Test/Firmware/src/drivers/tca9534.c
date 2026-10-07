#include <zephyr/kernel.h>
#include "tca9534.h"

#define REG_IN   0x00
#define REG_OUT  0x01
#define REG_POL  0x02
#define REG_CFG  0x03    /* 1 = input */

static uint8_t out_shadow;

int tca9534_init(const struct device *bus)
{
	int rc;

	out_shadow = 0x00;
	rc = i2c_reg_write_byte(bus, TCA9534_ADDR, REG_OUT, out_shadow);
	rc |= i2c_reg_write_byte(bus, TCA9534_ADDR, REG_POL, 0x00);
	/* P0, P1 outputs (LEDs); everything else input. */
	rc |= i2c_reg_write_byte(bus, TCA9534_ADDR, REG_CFG, (uint8_t)~(IOX_LED_1 | IOX_LED_2));
	return rc;
}

int tca9534_read(const struct device *bus, uint8_t *in)
{
	return i2c_reg_read_byte(bus, TCA9534_ADDR, REG_IN, in);
}

int tca9534_set_outputs(const struct device *bus, uint8_t mask, uint8_t value)
{
	out_shadow = (out_shadow & ~mask) | (value & mask);
	return i2c_reg_write_byte(bus, TCA9534_ADDR, REG_OUT, out_shadow);
}
