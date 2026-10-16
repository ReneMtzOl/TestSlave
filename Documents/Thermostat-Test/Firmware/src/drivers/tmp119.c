#include <zephyr/kernel.h>
#include "tmp119.h"
#include "i2c_util.h"

#define REG_TEMP   0x00
#define REG_CFG    0x01
#define REG_DEVID  0x0F

#define DEVID      0x2117

/* CFG: MOD[11:10]=11 one-shot, CONV[9:7]=000, AVG[6:5]=01 (8 samples, ~125 ms) */
#define CFG_ONESHOT_AVG8   ((0x3 << 10) | (0x1 << 5))
#define CFG_DATA_READY     BIT(13)

int tmp119_probe(const struct device *bus, uint8_t addr)
{
	uint16_t id;
	int rc = i2c_rd16_be(bus, addr, REG_DEVID, &id);

	if (rc) {
		return rc;
	}
	return ((id & 0x0FFF) == (DEVID & 0x0FFF)) ? 0 : -ENODEV;
}

int tmp119_read_mc(const struct device *bus, uint8_t addr, int32_t *mdeg)
{
	uint16_t cfg, raw;
	int rc, tries = 30;

	rc = i2c_wr16_be(bus, addr, REG_CFG, CFG_ONESHOT_AVG8);
	if (rc) {
		return rc;
	}
	/* Averaging 8 samples takes ~125 ms. Sleep through it in one go: polling every 10 ms would wake
	 * the CPU at 100 Hz, an audible-rate load on the supply. Then poll DATA_READY (clears on read). */
	k_msleep(125);
	do {
		k_msleep(5);
		rc = i2c_rd16_be(bus, addr, REG_CFG, &cfg);
		if (rc) {
			return rc;
		}
	} while (!(cfg & CFG_DATA_READY) && --tries);

	if (!(cfg & CFG_DATA_READY)) {
		return -ETIMEDOUT;
	}
	rc = i2c_rd16_be(bus, addr, REG_TEMP, &raw);
	if (rc) {
		return rc;
	}
	/* 7.8125 m degC / LSB = 125/16 m degC */
	*mdeg = ((int32_t)(int16_t)raw * 125) / 16;
	return 0;
}
