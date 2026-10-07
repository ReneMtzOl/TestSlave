#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <string.h>
#include "sensors.h"
#include "evlog.h"
#include "tmp119.h"
#include "sht4x.h"
#include "dps368.h"
#include "veml6035.h"
#include "tca9534.h"

LOG_MODULE_REGISTER(sensors, LOG_LEVEL_INF);

static const struct device *bus = DEVICE_DT_GET(DT_NODELABEL(i2c22));
static K_MUTEX_DEFINE(bus_lock);

static struct dps368 dps;
static struct veml6035 als;
static bool has_tmp_a, has_tmp_b, has_sht, has_dps, has_als, has_iox;
static uint8_t sht_addr = 0x44;

const struct device *sensors_bus(void) { return bus; }

void sensors_scan(void)
{
	int found = 0;

	k_mutex_lock(&bus_lock, K_FOREVER);
	for (uint8_t a = 0x08; a < 0x78; a++) {
		uint8_t dummy;
		struct i2c_msg m = { .buf = &dummy, .len = 0, .flags = I2C_MSG_WRITE | I2C_MSG_STOP };

		if (i2c_transfer(bus, &m, 1, a) == 0) {
			LOG_INF("  I2C device at 0x%02x", a);
			found++;
		}
	}
	k_mutex_unlock(&bus_lock);
	LOG_INF("I2C scan: %d device(s)", found);
}

int sensors_init(void)
{
	uint32_t sn;

	if (!device_is_ready(bus)) {
		LOG_ERR("I2C bus not ready");
		return -ENODEV;
	}
	k_mutex_lock(&bus_lock, K_FOREVER);

	has_iox = (tca9534_init(bus) == 0);
	has_tmp_a = (tmp119_probe(bus, TMP119_ADDR_GND) == 0);
	has_tmp_b = (tmp119_probe(bus, TMP119_ADDR_VCC) == 0);

	has_sht = false;
	for (uint8_t a = 0x44; a <= 0x46 && !has_sht; a++) {
		if (sht4x_probe(bus, a, &sn) == 0) {
			has_sht = true;
			sht_addr = a;
			LOG_INF("SHT4x at 0x%02x, serial 0x%08x", a, sn);
		}
	}
	has_dps = (dps368_init(&dps, bus) == 0);
	has_als = (veml6035_init(&als, bus) == 0);

	k_mutex_unlock(&bus_lock);

	LOG_INF("sensors: TCA9534=%d TMP119[0x48]=%d TMP119[0x49 top board]=%d SHT4x=%d DPS368=%d VEML6035=%d",
		has_iox, has_tmp_a, has_tmp_b, has_sht, has_dps, has_als);
	return 0;
}

int sensors_read(struct sensor_data *d)
{
	memset(d, 0, sizeof(*d));
	evlog_add(EV_SENS_BEGIN, 0);
	k_mutex_lock(&bus_lock, K_FOREVER);

	if (has_tmp_a) {
		d->tmp119_a_ok = (tmp119_read_mc(bus, TMP119_ADDR_GND, &d->tmp119_a_mc) == 0);
	}
	if (has_tmp_b) {
		d->tmp119_b_ok = (tmp119_read_mc(bus, TMP119_ADDR_VCC, &d->tmp119_b_mc) == 0);
	}
	if (has_sht) {
		d->sht_ok = (sht4x_read(bus, sht_addr, &d->sht_t_mc, &d->sht_rh_m) == 0);
	}
	if (has_dps) {
		d->dps_ok = (dps368_read(&dps, &d->dps_t_mc, &d->dps_p_pa) == 0);
	}
	if (has_als) {
		d->als_ok = (veml6035_read_mlux(&als, &d->lux_m) == 0);
	}
	if (has_iox) {
		d->iox_ok = (tca9534_read(bus, &d->iox_in) == 0);
	}
	k_mutex_unlock(&bus_lock);
	evlog_add(EV_SENS_END, 0);
	return 0;
}

int sensors_set_led(uint8_t led_mask, bool on)
{
	int rc;

	k_mutex_lock(&bus_lock, K_FOREVER);
	rc = tca9534_set_outputs(bus, led_mask, on ? led_mask : 0);
	k_mutex_unlock(&bus_lock);
	return rc;
}

int sensors_reg_read(uint8_t addr, uint8_t reg, uint8_t *v)
{
	int rc;

	k_mutex_lock(&bus_lock, K_FOREVER);
	rc = i2c_reg_read_byte(bus, addr, reg, v);
	k_mutex_unlock(&bus_lock);
	return rc;
}

int sensors_reg_update(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t val)
{
	int rc;

	k_mutex_lock(&bus_lock, K_FOREVER);
	rc = i2c_reg_update_byte(bus, addr, reg, mask, val);
	k_mutex_unlock(&bus_lock);
	return rc;
}

int sensors_reg_write(uint8_t addr, uint8_t reg, uint8_t val)
{
	int rc;

	k_mutex_lock(&bus_lock, K_FOREVER);
	rc = i2c_reg_write_byte(bus, addr, reg, val);
	k_mutex_unlock(&bus_lock);
	return rc;
}
