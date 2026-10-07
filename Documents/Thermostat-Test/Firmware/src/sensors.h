/* Aggregates every I2C sensor of the thermostat (shared bus: P1.10 SDA / P1.11 SCL). */
#ifndef SENSORS_H_
#define SENSORS_H_

#include <stdint.h>
#include <stdbool.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>

struct sensor_data {
	/* *_ok: this sensor answered during the last read */
	bool tmp119_a_ok, tmp119_b_ok, sht_ok, dps_ok, als_ok, iox_ok;

	int32_t tmp119_a_mc;   /* U4  Sensors Board (0x48) */
	int32_t tmp119_b_mc;   /* U10 Top Board     (0x49) */
	int32_t sht_t_mc;      /* U5 */
	int32_t sht_rh_m;      /* milli-%RH */
	int32_t dps_t_mc;      /* IC1 */
	int32_t dps_p_pa;
	int32_t lux_m;         /* IC2, milli-lux */
	uint8_t iox_in;        /* TCA9534 input port */
};

int  sensors_init(void);                       /* probes everything, logs what it found */
int  sensors_read(struct sensor_data *d);      /* full measurement cycle (~150 ms) */
void sensors_scan(void);                       /* log all responding I2C addresses */
const struct device *sensors_bus(void);
/* Raw register access on the shared bus (used for the nPM2100 PMIC at 0x74). */
int  sensors_reg_read(uint8_t addr, uint8_t reg, uint8_t *v);
int  sensors_reg_write(uint8_t addr, uint8_t reg, uint8_t val);
int  sensors_reg_update(uint8_t addr, uint8_t reg, uint8_t mask, uint8_t val);
int  sensors_set_led(uint8_t led_mask, bool on);

#endif
