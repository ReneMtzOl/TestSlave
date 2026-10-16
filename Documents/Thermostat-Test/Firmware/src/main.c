/*
 * Thermostat firmware (nRF54L15 / BM15E)
 *
 *  - e-ink dashboard (SSD168x) on FPC1
 *  - I2C sensors: TMP119 x2, SHT4x, DPS368, VEML6035 (+ TCA9534 expander)
 *  - PIR motion sensor on P0.01
 *  - RTT shell with `chirp` commands to investigate the audible noise that
 *    appears when sensors are measured and the display is refreshed.
 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "app.h"
#include "ssd168x.h"
#include "sensors.h"
#include "pir.h"
#include "ui.h"
#include "buttons.h"
#include "pmic.h"
#include "tca9534.h"
#include "evlog.h"

LOG_MODULE_REGISTER(app, LOG_LEVEL_INF);

volatile bool app_paused;

static K_SEM_DEFINE(wake_sem, 0, 1);
static struct sensor_data last_data;
static volatile bool burst_pending;
static volatile int burst_pmic_mode;   /* 0 none, 1 HP, 2 pass-through during each refresh of the burst */

void app_trigger_burst(void)
{
	burst_pmic_mode = 0;
	burst_pending = true;
	k_sem_give(&wake_sem);
}

/* Top Board button -> wait, then measure + refresh the screen back to back. */
static void on_button(uint8_t pressed)
{
	/* SW2 (USR_BTN_1): burst holding the boost in HP during each refresh.
	 * SW4 (USR_BTN_2): burst holding it in pass-through during each refresh. */
	if (pressed & (IOX_USR_BTN_1 | IOX_USR_BTN_2)) {
		app_trigger_burst();
		burst_pmic_mode = (pressed & IOX_USR_BTN_1) ? 1 : 2;
	}
}

/* Any settled PIR change (also during warm-up) asks for a quick redraw. */
static void on_pir(bool active, int64_t t_ms)
{
	k_sem_give(&wake_sem);
}

static void update_screen(bool measure, bool force_full)
{
	/* Keep the boost in HP across the whole active period (sensor reads included), not only the refresh. */
	bool hold = (ui_get_refresh_pmic_mode() == 1);

	if (hold) {
		pmic_hp_acquire();
	}
	if (measure) {
		sensors_read(&last_data);
		LOG_INF("T[0x48]=%d T[0x49]=%d SHT=%d/%d DPS=%d/%dPa lux=%d iox=0x%02x (mdegC, m%%RH, mlux)",
			last_data.tmp119_a_mc, last_data.tmp119_b_mc, last_data.sht_t_mc,
			last_data.sht_rh_m, last_data.dps_t_mc, last_data.dps_p_pa, last_data.lux_m,
			last_data.iox_in);
	}
	struct pmic_state ps;

	if (pmic_read(&ps) == 0) {
		ui_set_pmic(ps.vbat_mv, pmic_mode_short(ps.status));
	}
	ui_draw_dashboard(&last_data);
	if (ui_present(force_full)) {
		LOG_ERR("display refresh failed");
	}
	if (hold) {
		pmic_hp_release();
	}
}

int main(void)
{
	int rc;

	LOG_INF("Thermostat firmware booting (%s)", CONFIG_BOARD_TARGET);

	rc = sensors_init();
	if (rc) {
		LOG_ERR("sensors_init: %d", rc);
	}
	pmic_apply_config();

	rc = pir_init();
	if (rc) {
		LOG_ERR("pir_init: %d", rc);
	}
	pir_set_callback(on_pir);

	rc = eink_init();
	if (rc) {
		LOG_ERR("eink_init: %d (check FPC1 / panel)", rc);
	}
	ui_init();

	rc = buttons_init(on_button);
	if (rc) {
		LOG_ERR("buttons_init: %d", rc);
	}

	update_screen(true, true);

	int64_t last_refresh = k_uptime_get();
	int64_t last_measure = last_refresh;

	for (;;) {
		bool pir_event = (k_sem_take(&wake_sem, K_SECONDS(CONFIG_SENSOR_PERIOD_S)) == 0);

		if (burst_pending) {
			burst_pending = false;
			int64_t t0 = k_uptime_get();
			char l2[40], l3[40];

			LOG_INF("burst: waiting %d ms, then %d measure+refresh cycles", CONFIG_BURST_DELAY_MS,
				CONFIG_BURST_COUNT);
			evlog_clear();

			/* Tell the user right away that the press was seen. */
			snprintf(l2, sizeof(l2), "Refrescando x%d", CONFIG_BURST_COUNT);
			snprintf(l3, sizeof(l3), "%s en %d s", burst_pmic_mode == 1 ? "boost HP" :
				 burst_pmic_mode == 2 ? "pass-through" : "auto", CONFIG_BURST_DELAY_MS / 1000);
			ui_set_refresh_pmic_mode(burst_pmic_mode);
			ui_draw_message("BOTON DETECTADO", l2, l3);
			ui_present_mode(EINK_PARTIAL, false);   /* notice: quick, no flash */

			int64_t left = CONFIG_BURST_DELAY_MS - (k_uptime_get() - t0);

			if (left > 0) {
				k_msleep(left);
			}
			for (int i = 0; i < CONFIG_BURST_COUNT; i++) {
				snprintf(l2, sizeof(l2), "REFRESH %d/%d", i + 1, CONFIG_BURST_COUNT);
				ui_set_banner(l2);
				update_screen(true, true);   /* full refresh: the visible black/white flash */
				LOG_INF("burst %d/%d done (BUSY %u ms)", i + 1, CONFIG_BURST_COUNT,
					eink_last_refresh_ms());
			}
			ui_set_banner(NULL);
			ui_set_refresh_pmic_mode(CONFIG_NPM_REFRESH_MODE);   /* back to the default */
			last_refresh = k_uptime_get();
			last_measure = last_refresh;
			k_sem_reset(&wake_sem);
			continue;
		}
		if (app_paused) {
			continue;
		}
		/* Protect the panel from bursts: at least UI_MIN_REFRESH_MS between refreshes. */
		int64_t since = k_uptime_get() - last_refresh;

		if (since < CONFIG_UI_MIN_REFRESH_MS) {
			k_msleep(CONFIG_UI_MIN_REFRESH_MS - since);
		}
		/* PIR events only redraw (cached sensor data); the periodic wake also measures. */
		bool measure = !pir_event ||
			       (k_uptime_get() - last_measure) >= CONFIG_SENSOR_PERIOD_S * 1000;

		update_screen(measure, false);
		last_refresh = k_uptime_get();
		if (measure) {
			last_measure = last_refresh;
		}
	}
	return 0;
}
