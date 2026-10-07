/* TI TCA9534 8-bit I/O expander (U8, Main Board, A0..A2 = GND -> 0x20).
 * P0 LED_1, P1 LED_2 (outputs); P2 USR_BTN_2, P3 USR_BTN_1, P4 RST_BTN,
 * P5 ENC_BTN, P6 WALL_POWERED (inputs); P7 unused. INT -> P1.02. */
#ifndef TCA9534_H_
#define TCA9534_H_

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <stdint.h>

#define TCA9534_ADDR 0x20

#define IOX_LED_1       BIT(0)
#define IOX_LED_2       BIT(1)
#define IOX_USR_BTN_2   BIT(2)
#define IOX_USR_BTN_1   BIT(3)
#define IOX_RST_BTN     BIT(4)
#define IOX_ENC_BTN     BIT(5)
#define IOX_WALL_POWER  BIT(6)

int tca9534_init(const struct device *bus);                 /* LEDs output (off), rest inputs */
int tca9534_read(const struct device *bus, uint8_t *in);    /* raw input port */
int tca9534_set_outputs(const struct device *bus, uint8_t mask, uint8_t value);

#endif
