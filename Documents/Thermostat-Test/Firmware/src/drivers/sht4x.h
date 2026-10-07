/* Sensirion SHT4x temperature + humidity (U5, Sensors Board). */
#ifndef SHT4X_H_
#define SHT4X_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <stdint.h>

/* SHT4x-A = 0x44, -B = 0x45, -C = 0x46 depending on the ordering code. */
int sht4x_probe(const struct device *bus, uint8_t addr, uint32_t *serial);
int sht4x_read(const struct device *bus, uint8_t addr, int32_t *t_mdeg, int32_t *rh_m_pct);

#endif
