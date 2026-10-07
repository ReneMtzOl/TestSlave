#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include "pir.h"
#include "evlog.h"

LOG_MODULE_REGISTER(pir, LOG_LEVEL_INF);

#define ZU DT_PATH(zephyr_user)
static const struct gpio_dt_spec pir_gpio = GPIO_DT_SPEC_GET(ZU, pir_gpios);

static struct gpio_callback cb_data;
static pir_cb_t user_cb;
static atomic_t edges, actives;
static volatile int64_t last_active_ms = -1;
static volatile int64_t boot_ms;
static bool enabled;
static struct k_work_delayable debounce_work;
static volatile bool logical_state;

static bool read_logical(void)
{
	int v = gpio_pin_get_raw(pir_gpio.port, pir_gpio.pin);

#ifdef CONFIG_PIR_ACTIVE_HIGH
	return v > 0;
#else
	return v == 0;
#endif
}

/*
 * The PaPIRs output can chatter when it toggles; we log the *raw* edge in the
 * ISR (for the evlog) and evaluate the settled state 20 ms later.
 */
static void pir_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins)
{
	atomic_inc(&edges);
	evlog_add(read_logical() ? EV_PIR_ACTIVE : EV_PIR_IDLE, 1);
	k_work_reschedule(&debounce_work, K_MSEC(20));
}

static void debounce_fn(struct k_work *w)
{
	bool now = read_logical();

	if (now == logical_state) {
		return;
	}
	logical_state = now;
	if (now) {
		atomic_inc(&actives);
		last_active_ms = k_uptime_get();
	}
	LOG_INF("PIR %s%s", now ? "ACTIVE" : "idle", pir_is_warm() ? "" : " (warming up, ignore)");
	if (user_cb) {
		user_cb(now, k_uptime_get());
	}
}

int pir_init(void)
{
	int rc;

	if (!gpio_is_ready_dt(&pir_gpio)) {
		return -ENODEV;
	}
	/* The board already has R20 (200k) to GND as a pull-down; no internal bias. */
	rc = gpio_pin_configure_dt(&pir_gpio, GPIO_INPUT);
	if (rc) {
		return rc;
	}
	k_work_init_delayable(&debounce_work, debounce_fn);
	gpio_init_callback(&cb_data, pir_isr, BIT(pir_gpio.pin));
	rc = gpio_add_callback(pir_gpio.port, &cb_data);
	if (rc) {
		return rc;
	}
	boot_ms = k_uptime_get();
	logical_state = read_logical();
	pir_set_enabled(true);
	LOG_INF("PIR ready on %s pin %d, raw=%d, warm-up %d s",
		pir_gpio.port->name, pir_gpio.pin, pir_raw_level(), CONFIG_PIR_WARMUP_S);
	return 0;
}

void pir_set_enabled(bool en)
{
	enabled = en;
	gpio_pin_interrupt_configure_dt(&pir_gpio, en ? GPIO_INT_EDGE_BOTH : GPIO_INT_DISABLE);
}

void pir_set_callback(pir_cb_t cb) { user_cb = cb; }
bool pir_is_active(void) { return read_logical(); }
int  pir_raw_level(void) { return gpio_pin_get_raw(pir_gpio.port, pir_gpio.pin); }
uint32_t pir_edge_count(void) { return (uint32_t)atomic_get(&edges); }
uint32_t pir_active_count(void) { return (uint32_t)atomic_get(&actives); }
int64_t pir_last_active_ms(void) { return last_active_ms; }

int pir_warmup_remaining_s(void)
{
	int64_t el = (k_uptime_get() - boot_ms) / 1000;
	int rem = CONFIG_PIR_WARMUP_S - (int)el;

	return rem > 0 ? rem : 0;
}

bool pir_is_warm(void) { return pir_warmup_remaining_s() == 0; }
