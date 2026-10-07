/* Infineon DPS368 barometric pressure + temperature (IC1, Sensors Board).
 * CSB tied to VDD_IO => I2C mode. SDO (I2C address LSB) is only routed to test point
 * TP26 (net PDS368_INT) -- address is 0x77 if SDO=0, 0x76 if SDO=1, so we probe both. */
#ifndef DPS368_H_
#define DPS368_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <stdint.h>

struct dps368 {
	const struct device *bus;
	uint8_t addr;
	bool tmp_ext;
	int32_t c0, c1, c00, c10, c01, c11, c20, c21, c30;
};

int dps368_init(struct dps368 *d, const struct device *bus);   /* probes 0x77 then 0x76 */
int dps368_read(struct dps368 *d, int32_t *t_mdeg, int32_t *p_pa);

#endif
