#include <zephyr/kernel.h>
#include "sht4x.h"

#define CMD_MEAS_HIGH   0xFD   /* high precision, ~8.3 ms */
#define CMD_SERIAL      0x89
#define CMD_SOFT_RESET  0x94

static uint8_t crc8(const uint8_t *d, size_t n)
{
	uint8_t crc = 0xFF;

	for (size_t i = 0; i < n; i++) {
		crc ^= d[i];
		for (int b = 0; b < 8; b++) {
			crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
		}
	}
	return crc;
}

static int cmd_read(const struct device *bus, uint8_t addr, uint8_t cmd, int wait_ms,
		    uint8_t *rx, size_t len)
{
	int rc = i2c_write(bus, &cmd, 1, addr);

	if (rc) {
		return rc;
	}
	k_msleep(wait_ms);
	rc = i2c_read(bus, rx, len, addr);
	if (rc) {
		return rc;
	}
	for (size_t i = 0; i + 2 < len + 1; i += 3) {
		if (crc8(&rx[i], 2) != rx[i + 2]) {
			return -EIO;
		}
	}
	return 0;
}

int sht4x_probe(const struct device *bus, uint8_t addr, uint32_t *serial)
{
	uint8_t rx[6];
	uint8_t rst = CMD_SOFT_RESET;
	int rc = i2c_write(bus, &rst, 1, addr);

	if (rc) {
		return rc;
	}
	k_msleep(2);
	rc = cmd_read(bus, addr, CMD_SERIAL, 1, rx, sizeof(rx));
	if (rc == 0 && serial) {
		*serial = ((uint32_t)rx[0] << 24) | ((uint32_t)rx[1] << 16) |
			  ((uint32_t)rx[3] << 8) | rx[4];
	}
	return rc;
}

int sht4x_read(const struct device *bus, uint8_t addr, int32_t *t_mdeg, int32_t *rh_m_pct)
{
	uint8_t rx[6];
	int rc = cmd_read(bus, addr, CMD_MEAS_HIGH, 10, rx, sizeof(rx));

	if (rc) {
		return rc;
	}
	uint32_t t_raw = ((uint32_t)rx[0] << 8) | rx[1];
	uint32_t h_raw = ((uint32_t)rx[3] << 8) | rx[4];

	/* T = -45 + 175 * raw / 65535 ; RH = -6 + 125 * raw / 65535 (clamped 0..100) */
	*t_mdeg = -45000 + (int32_t)((175000ULL * t_raw) / 65535);
	int32_t rh = -6000 + (int32_t)((125000ULL * h_raw) / 65535);

	*rh_m_pct = CLAMP(rh, 0, 100000);
	return 0;
}
