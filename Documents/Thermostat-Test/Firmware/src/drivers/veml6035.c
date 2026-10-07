#include <zephyr/kernel.h>
#include "veml6035.h"
#include "i2c_util.h"

#define ADDR      0x29
#define REG_CONF  0x00
#define REG_ALS   0x04

/* ALS_CONF bits: SENS[12] DG[11] GAIN[10] IT[9:6] ... SD[0] */
#define CONF_SENS  BIT(12)   /* 1 = low sensitivity (1/8) */
#define CONF_DG    BIT(11)   /* 1 = double */
#define CONF_GAIN  BIT(10)   /* 1 = double */
#define IT_100MS   (0x0 << 6)
#define IT_50MS    (0x8 << 6)
#define IT_25MS    (0xC << 6)

/*
 * Resolution (lx/count) = 0.0004 * (800/IT) * (GAIN?1:2) * (DG?1:2) * (SENS?8:1)
 * (datasheet rev 1.3, "Calculating the lux level"). Table ordered from most to least sensitive.
 * res_ulx = resolution in micro-lux per count, it_ms for the settle wait.
 */
struct range {
	uint16_t conf;
	uint32_t res_ulx;
	uint16_t it_ms;
};

static const struct range ranges[] = {
	/* DG=1 GAIN=1 SENS=0 IT=100ms  -> 0.0032 lx/cnt, max ~210 lx   */
	{ CONF_DG | CONF_GAIN | IT_100MS,              3200,  120 },
	/* DG=0 GAIN=0 SENS=0 IT=100ms  -> 0.0128 lx/cnt, max ~839 lx   */
	{ IT_100MS,                                   12800,  120 },
	/* DG=0 GAIN=0 SENS=1 IT=100ms  -> 0.1024 lx/cnt, max ~6.7 klx  */
	{ CONF_SENS | IT_100MS,                      102400,  120 },
	/* DG=0 GAIN=0 SENS=1 IT=25ms   -> 0.4096 lx/cnt, max ~26 klx   */
	{ CONF_SENS | IT_25MS,                       409600,   40 },
};

#define N_RANGES ARRAY_SIZE(ranges)

static int set_range(struct veml6035 *v, uint8_t r)
{
	v->range = r;
	/* power on (SD=0), interrupt disabled */
	return i2c_wr16_le(v->bus, ADDR, REG_CONF, ranges[r].conf);
}

int veml6035_init(struct veml6035 *v, const struct device *bus)
{
	uint16_t tmp;

	v->bus = bus;
	if (i2c_rd16_le(bus, ADDR, REG_CONF, &tmp)) {
		return -ENODEV;
	}
	return set_range(v, 1);
}

int veml6035_read_mlux(struct veml6035 *v, int32_t *mlux)
{
	uint16_t raw;
	int rc;

	for (int attempt = 0; attempt < 4; attempt++) {
		k_msleep(ranges[v->range].it_ms + 20);
		rc = i2c_rd16_le(v->bus, ADDR, REG_ALS, &raw);
		if (rc) {
			return rc;
		}
		if (raw > 60000 && v->range < N_RANGES - 1) {
			set_range(v, v->range + 1);       /* saturating: less sensitive */
			continue;
		}
		if (raw < 600 && v->range > 0) {
			set_range(v, v->range - 1);       /* too dark to resolve: more sensitive */
			continue;
		}
		break;
	}
	*mlux = (int32_t)(((uint64_t)raw * ranges[v->range].res_ulx) / 1000);
	return 0;
}

void veml6035_shutdown(struct veml6035 *v)
{
	i2c_wr16_le(v->bus, ADDR, REG_CONF, ranges[v->range].conf | BIT(0));
}
