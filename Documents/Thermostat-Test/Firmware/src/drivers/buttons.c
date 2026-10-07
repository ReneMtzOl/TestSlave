#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include "buttons.h"
#include "tca9534.h"
#include "sensors.h"

LOG_MODULE_REGISTER(buttons, LOG_LEVEL_INF);

#define ZU DT_PATH(zephyr_user)
#define BTN_MASK (IOX_USR_BTN_1 | IOX_USR_BTN_2)

static const struct gpio_dt_spec int_gpio = GPIO_DT_SPEC_GET(ZU, iox_int_gpios);
static struct gpio_callback int_cb;
static struct k_work_delayable work;
static buttons_cb_t user_cb;
static uint8_t last_in = 0xFF;      /* idle = high (pull-ups) */

static void int_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	/* Contact bounce keeps re-arming this; the read happens once things settle. */
	k_work_reschedule(&work, K_MSEC(20));
}

static void work_fn(struct k_work *w)
{
	uint8_t in;

	/* Reading the input port also releases the expander INT line. */
	if (sensors_reg_read(TCA9534_ADDR, 0x00, &in)) {
		LOG_WRN("TCA9534 read failed");
		return;
	}
	uint8_t pressed = (uint8_t)(last_in & ~in) & BTN_MASK;   /* 1 -> 0 transitions */

	last_in = in;
	if (pressed) {
		LOG_INF("button pressed: %s%s", (pressed & IOX_USR_BTN_1) ? "USR_BTN_1(SW2) " : "",
			(pressed & IOX_USR_BTN_2) ? "USR_BTN_2(SW4)" : "");
		if (user_cb) {
			user_cb(pressed);
		}
	}
}

int buttons_init(buttons_cb_t cb)
{
	int rc;
	uint8_t in;

	user_cb = cb;
	if (!gpio_is_ready_dt(&int_gpio)) {
		return -ENODEV;
	}
	k_work_init_delayable(&work, work_fn);
	rc = gpio_pin_configure_dt(&int_gpio, GPIO_INPUT);
	if (rc) {
		return rc;
	}
	gpio_init_callback(&int_cb, int_isr, BIT(int_gpio.pin));
	gpio_add_callback(int_gpio.port, &int_cb);

	if (sensors_reg_read(TCA9534_ADDR, 0x00, &in) == 0) {   /* also clears a pending INT */
		last_in = in;
	}
	rc = gpio_pin_interrupt_configure_dt(&int_gpio, GPIO_INT_EDGE_TO_ACTIVE);
	LOG_INF("buttons ready (INT on %s pin %d), input=0x%02x", int_gpio.port->name, int_gpio.pin, last_in);
	return rc;
}
