#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "dps368.h"

LOG_MODULE_REGISTER(dps368, LOG_LEVEL_INF);

#define REG_PRS      0x00
#define REG_TMP      0x03
#define REG_PRS_CFG  0x06
#define REG_TMP_CFG  0x07
#define REG_MEAS_CFG 0x08
#define REG_CFG      0x09
#define REG_RESET    0x0C
#define REG_ID       0x0D
#define REG_COEF     0x10
#define REG_COEF_SRC 0x28

#define MEAS_COEF_RDY   BIT(7)
#define MEAS_SENSOR_RDY BIT(6)
#define MEAS_TMP_RDY    BIT(5)
#define MEAS_PRS_RDY    BIT(4)

#define K_1X  524288.0   /* scale factor for precision 0 (single sample) */

static int rd(struct dps368 *d, uint8_t reg, uint8_t *buf, size_t n)
{
	return i2c_burst_read(d->bus, d->addr, reg, buf, n);
}

static int wr(struct dps368 *d, uint8_t reg, uint8_t v)
{
	return i2c_reg_write_byte(d->bus, d->addr, reg, v);
}

static int32_t sext(uint32_t v, int bits)
{
	uint32_t m = 1U << (bits - 1);

	return (int32_t)((v ^ m) - m);
}

static int try_addr(struct dps368 *d, uint8_t addr)
{
	uint8_t id;

	d->addr = addr;
	if (rd(d, REG_ID, &id, 1) != 0) {
		return -ENODEV;
	}
	/* product ID [7:4] = 0x1 (DPS310/DPS368) */
	return ((id >> 4) == 0x1) ? 0 : -ENODEV;
}

static int wait_flag(struct dps368 *d, uint8_t mask, int timeout_ms)
{
	uint8_t m;

	while (timeout_ms-- > 0) {
		if (rd(d, REG_MEAS_CFG, &m, 1)) {
			return -EIO;
		}
		if (m & mask) {
			return 0;
		}
		k_msleep(1);
	}
	return -ETIMEDOUT;
}

int dps368_init(struct dps368 *d, const struct device *bus)
{
	uint8_t c[18], src;
	int rc;

	d->bus = bus;
	if (try_addr(d, 0x77) && try_addr(d, 0x76)) {
		return -ENODEV;
	}
	wr(d, REG_RESET, 0x89);   /* soft reset */
	k_msleep(40);
	rc = wait_flag(d, MEAS_COEF_RDY | MEAS_SENSOR_RDY, 100);
	if (rc) {
		return rc;
	}
	if (wait_flag(d, MEAS_SENSOR_RDY, 100) || wait_flag(d, MEAS_COEF_RDY, 100)) {
		return -ETIMEDOUT;
	}
	rc = rd(d, REG_COEF, c, sizeof(c));
	rc |= rd(d, REG_COEF_SRC, &src, 1);
	if (rc) {
		return -EIO;
	}
	d->tmp_ext = (src & 0x80) != 0;

	d->c0  = sext(((uint32_t)c[0] << 4) | (c[1] >> 4), 12);
	d->c1  = sext((((uint32_t)c[1] & 0x0F) << 8) | c[2], 12);
	d->c00 = sext(((uint32_t)c[3] << 12) | ((uint32_t)c[4] << 4) | (c[5] >> 4), 20);
	d->c10 = sext((((uint32_t)c[5] & 0x0F) << 16) | ((uint32_t)c[6] << 8) | c[7], 20);
	d->c01 = sext(((uint32_t)c[8] << 8) | c[9], 16);
	d->c11 = sext(((uint32_t)c[10] << 8) | c[11], 16);
	d->c20 = sext(((uint32_t)c[12] << 8) | c[13], 16);
	d->c21 = sext(((uint32_t)c[14] << 8) | c[15], 16);
	d->c30 = sext(((uint32_t)c[16] << 8) | c[17], 16);

	/* 1 sample per measurement, 1 measurement per command (command mode). */
	rc = wr(d, REG_PRS_CFG, 0x00);
	rc |= wr(d, REG_TMP_CFG, d->tmp_ext ? 0x80 : 0x00);
	rc |= wr(d, REG_CFG, 0x00);
	LOG_INF("DPS368 at 0x%02x, tmp_src=%s", d->addr, d->tmp_ext ? "ext" : "asic");
	return rc ? -EIO : 0;
}

static int raw24(struct dps368 *d, uint8_t reg, uint8_t cmd, uint8_t rdy, int32_t *raw)
{
	uint8_t b[3];
	int rc = wr(d, REG_MEAS_CFG, cmd);

	if (rc) {
		return rc;
	}
	k_msleep(4);                 /* a 1x conversion takes ~3.6 ms: no 1 kHz polling meanwhile */
	rc = wait_flag(d, rdy, 60);
	if (rc) {
		return rc;
	}
	rc = rd(d, reg, b, 3);
	if (rc) {
		return rc;
	}
	*raw = sext(((uint32_t)b[0] << 16) | ((uint32_t)b[1] << 8) | b[2], 24);
	return 0;
}

int dps368_read(struct dps368 *d, int32_t *t_mdeg, int32_t *p_pa)
{
	int32_t traw, praw;
	int rc;

	rc = raw24(d, REG_TMP, 0x02, MEAS_TMP_RDY, &traw);
	if (rc) {
		return rc;
	}
	rc = raw24(d, REG_PRS, 0x01, MEAS_PRS_RDY, &praw);
	if (rc) {
		return rc;
	}

	double ts = traw / K_1X;
	double ps = praw / K_1X;
	double t = d->c0 * 0.5 + d->c1 * ts;
	double p = d->c00 +
		   ps * (d->c10 + ps * (d->c20 + ps * d->c30)) +
		   ts * d->c01 +
		   ts * ps * (d->c11 + ps * d->c21);

	*t_mdeg = (int32_t)(t * 1000.0);
	*p_pa = (int32_t)(p + 0.5);
	return 0;
}
