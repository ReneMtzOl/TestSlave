/* Small helpers shared by the I2C sensor drivers. */
#ifndef I2C_UTIL_H_
#define I2C_UTIL_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>

/* 8-bit register, big-endian 16-bit value (TI style: TMP119, TCA9534 uses 8-bit). */
static inline int i2c_rd16_be(const struct device *bus, uint8_t addr, uint8_t reg, uint16_t *val)
{
	uint8_t b[2];
	int rc = i2c_burst_read(bus, addr, reg, b, 2);

	if (rc == 0) {
		*val = ((uint16_t)b[0] << 8) | b[1];
	}
	return rc;
}

static inline int i2c_wr16_be(const struct device *bus, uint8_t addr, uint8_t reg, uint16_t val)
{
	uint8_t b[3] = { reg, val >> 8, val & 0xFF };

	return i2c_write(bus, b, sizeof(b), addr);
}

/* Little-endian 16-bit (Vishay VEML style). */
static inline int i2c_rd16_le(const struct device *bus, uint8_t addr, uint8_t reg, uint16_t *val)
{
	uint8_t b[2];
	int rc = i2c_burst_read(bus, addr, reg, b, 2);

	if (rc == 0) {
		*val = ((uint16_t)b[1] << 8) | b[0];
	}
	return rc;
}

static inline int i2c_wr16_le(const struct device *bus, uint8_t addr, uint8_t reg, uint16_t val)
{
	uint8_t b[3] = { reg, val & 0xFF, val >> 8 };

	return i2c_write(bus, b, sizeof(b), addr);
}

#endif
