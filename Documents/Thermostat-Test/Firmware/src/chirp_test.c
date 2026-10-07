/*
 * "chirp" shell commands -- tools to reproduce and isolate the audible squeal
 * reported when sensors are measured and the e-ink is refreshed.
 *
 * Idea: run each suspect activity alone, then together, while you listen
 * (and optionally probe VDD_IO / PREVGH / BUSY with a scope):
 *
 *   chirp eink part 20 2000        only display refreshes
 *   chirp sens 100 100             only I2C sensor reads
 *   chirp combo 20 3000 0          sensors, then refresh (the reported scenario)
 *   chirp overlap 20 3000          sensor reads WHILE the panel is busy
 *   chirp busy poll 1              wait for BUSY by polling every 1 ms (CPU wakes at 1 kHz)
 *   chirp busy lazy [ms]           sleep most of the refresh, then poll (default, quiet)
 *
 * Every activity is time-stamped; `chirp log` prints the sequence, including
 * PIR edges that fall inside a refresh window (supply/EMI coupling into the PIR).
 */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include "app.h"
#include "evlog.h"
#include "ssd168x.h"
#include "sensors.h"
#include "pir.h"
#include "ui.h"
#include "gfx.h"
#include "tca9534.h"
#include "buttons.h"
#include "pmic.h"
#include <zephyr/drivers/gpio.h>

static bool sleep_between = true;

/* nPM2100 PMIC (U1, I2C 0x74): BOOST registers, see Zephyr regulator_npm2100.c */
#define NPM_ADDR          0x74
#define NPM_BOOST_VOUT    0x22
#define NPM_BOOST_VOUTSEL 0x23
#define NPM_BOOST_OPER    0x24
#define NPM_BOOST_STATUS0 0x34

static const char *npm_status_name(uint8_t st)
{
	switch (st & 0x07) {
	case 0: return "HP (forced PWM-like, quiet)";
	case 1: return "LP";
	case 2: return "ULP (pulse skipping, can be audible)";
	case 3: return "PASS-THROUGH (boost idle, battery > Vout)";
	case 4: return "DPS (dynamic power scaling bursts)";
	default: return "?";
	}
}

#define NPM_ADC_TASK   0x90
#define NPM_ADC_CONFIG 0x91
#define NPM_ADC_VBAT   0x96
#define NPM_ADC_VOUT   0x99

/* One instant ADC conversion; mode 0 = VBAT, 4 = VOUT (see Zephyr npm2100_vbat.c). */
static int npm_adc(uint8_t mode, uint8_t result_reg, uint8_t *raw)
{
	int rc = sensors_reg_write(NPM_ADDR, NPM_ADC_CONFIG, mode);

	rc |= sensors_reg_write(NPM_ADDR, NPM_ADC_TASK, 1);
	k_busy_wait(300);
	rc |= sensors_reg_read(NPM_ADDR, result_reg, raw);
	return rc;
}

static void print_pmic(const struct shell *sh)
{
	uint8_t vb = 0, vo = 0;

	if (npm_adc(0, NPM_ADC_VBAT, &vb) == 0 && npm_adc(4, NPM_ADC_VOUT, &vo) == 0) {
		shell_print(sh, "nPM2100 VBAT = %d mV, VOUT = %d mV", (vb * 3200) / 256,
			    1800 + (vo * 1500) / 256);
	}
	uint8_t oper = 0, st = 0, vout = 0, vsel = 0;
	int rc = sensors_reg_read(NPM_ADDR, NPM_BOOST_STATUS0, &st);

	rc |= sensors_reg_read(NPM_ADDR, NPM_BOOST_OPER, &oper);
	rc |= sensors_reg_read(NPM_ADDR, NPM_BOOST_VOUT, &vout);
	rc |= sensors_reg_read(NPM_ADDR, NPM_BOOST_VOUTSEL, &vsel);
	if (rc) {
		shell_print(sh, "nPM2100 @0x74 not responding (rc=%d)", rc);
		return;
	}
	shell_print(sh, "nPM2100 BOOST: running mode = %s | OPER reg=0x%02x (mode %u, dps %u) VOUT=0x%02x VOUTSEL=%u",
		    npm_status_name(st), oper, oper & 7, (oper >> 3) & 3, vout, vsel & 1);
}

static int arg_int(const struct shell *sh, size_t argc, char **argv, size_t i, int def)
{
	return (argc > i) ? (int)strtol(argv[i], NULL, 0) : def;
}

static void begin(const struct shell *sh)
{
	app_paused = true;
	evlog_clear();
	shell_print(sh, "dashboard paused; events cleared. Listen now... (chirp resume to restore)");
}

static void report(const struct shell *sh, const char *what, int n)
{
	shell_print(sh, "%s: %d iteration(s) done, last refresh BUSY %u ms, PIR edges=%u",
		    what, n, eink_last_refresh_ms(), pir_edge_count());
}

static int cmd_status(const struct shell *sh, size_t argc, char **argv)
{
	int ms;
	enum eink_wait_mode m = eink_get_wait_mode(&ms);

	shell_print(sh, "PIR: raw=%d active=%d warm=%d (remaining %d s) edges=%u motions=%u",
		    pir_raw_level(), pir_is_active(), pir_is_warm(), pir_warmup_remaining_s(),
		    pir_edge_count(), pir_active_count());
	shell_print(sh, "e-ink: asleep=%d refreshes=%u last_busy=%u ms wait=%s(%d ms)",
		    eink_is_asleep(), eink_refresh_count(), eink_last_refresh_ms(),
		    m == EINK_WAIT_LAZY ? "lazy" : "poll", ms);
	shell_print(sh, "panel sleep between refreshes: %s, dashboard %s",
		    sleep_between ? "on" : "off", app_paused ? "PAUSED" : "running");
	return 0;
}

static int cmd_scan(const struct shell *sh, size_t argc, char **argv)
{
	sensors_scan();
	return 0;
}

static int cmd_busy(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "poll") == 0) {
		eink_set_wait_mode(EINK_WAIT_POLL, arg_int(sh, argc, argv, 2, 1));
	} else {
		eink_set_wait_mode(EINK_WAIT_LAZY, arg_int(sh, argc, argv, 2, 10));
	}
	return cmd_status(sh, 0, NULL);
}

static int cmd_sleep(const struct shell *sh, size_t argc, char **argv)
{
	sleep_between = !(argc >= 2 && strcmp(argv[1], "off") == 0);
	shell_print(sh, "panel deep-sleep between refreshes: %s", sleep_between ? "on" : "off");
	return 0;
}

static int cmd_eink(const struct shell *sh, size_t argc, char **argv)
{
	enum eink_refresh mode = (argc >= 2 && strcmp(argv[1], "full") == 0) ? EINK_FULL : EINK_PARTIAL;
	int n = arg_int(sh, argc, argv, 2, 10);
	int period = arg_int(sh, argc, argv, 3, 2000);

	begin(sh);
	for (int i = 0; i < n; i++) {
		int64_t t0 = k_uptime_get();

		ui_draw_test_pattern(i);
		if (ui_present_mode(mode, sleep_between)) {
			shell_error(sh, "refresh failed");
			break;
		}
		int64_t left = period - (k_uptime_get() - t0);

		if (left > 0) {
			k_msleep(left);
		}
	}
	report(sh, "eink", n);
	return 0;
}

static int cmd_sens(const struct shell *sh, size_t argc, char **argv)
{
	int n = arg_int(sh, argc, argv, 1, 50);
	int period = arg_int(sh, argc, argv, 2, 100);
	struct sensor_data d;

	begin(sh);
	for (int i = 0; i < n; i++) {
		int64_t t0 = k_uptime_get();

		sensors_read(&d);
		int64_t left = period - (k_uptime_get() - t0);

		if (left > 0) {
			k_msleep(left);
		}
	}
	shell_print(sh, "last: Ta=%d Tb=%d SHT=%d/%d DPS=%d/%d lux=%d",
		    d.tmp119_a_mc, d.tmp119_b_mc, d.sht_t_mc, d.sht_rh_m, d.dps_t_mc, d.dps_p_pa, d.lux_m);
	report(sh, "sensors", n);
	return 0;
}

/* sensors -> gap -> refresh, like the real application does. */
static int cmd_combo(const struct shell *sh, size_t argc, char **argv)
{
	int n = arg_int(sh, argc, argv, 1, 10);
	int period = arg_int(sh, argc, argv, 2, 3000);
	int gap = arg_int(sh, argc, argv, 3, 0);
	struct sensor_data d;

	begin(sh);
	for (int i = 0; i < n; i++) {
		int64_t t0 = k_uptime_get();

		sensors_read(&d);
		if (gap) {
			k_msleep(gap);
		}
		ui_draw_dashboard(&d);
		if (ui_present_mode(EINK_PARTIAL, sleep_between)) {
			shell_error(sh, "refresh failed");
			break;
		}
		int64_t left = period - (k_uptime_get() - t0);

		if (left > 0) {
			k_msleep(left);
		}
	}
	report(sh, "combo", n);
	return 0;
}

/* Refresh runs in the system workqueue while this thread hammers the I2C bus. */
static struct k_work_delayable refresh_work;
static volatile bool refresh_done;

static void refresh_fn(struct k_work *w)
{
	ui_present_mode(EINK_PARTIAL, sleep_between);
	refresh_done = true;
}

static int cmd_overlap(const struct shell *sh, size_t argc, char **argv)
{
	int n = arg_int(sh, argc, argv, 1, 5);
	int period = arg_int(sh, argc, argv, 2, 3000);
	struct sensor_data d;

	k_work_init_delayable(&refresh_work, refresh_fn);
	begin(sh);
	for (int i = 0; i < n; i++) {
		int64_t t0 = k_uptime_get();

		ui_draw_test_pattern(i);
		refresh_done = false;
		k_work_schedule(&refresh_work, K_NO_WAIT);
		int reads = 0;

		while (!refresh_done) {
			sensors_read(&d);
			reads++;
		}
		shell_print(sh, "iter %d: %d sensor cycles during refresh", i, reads);
		int64_t left = period - (k_uptime_get() - t0);

		if (left > 0) {
			k_msleep(left);
		}
	}
	report(sh, "overlap", n);
	return 0;
}

static int cmd_pir(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 2) {
		pir_set_enabled(strcmp(argv[1], "off") != 0);
	}
	shell_print(sh, "PIR: raw=%d active=%d warm=%d edges=%u motions=%u",
		    pir_raw_level(), pir_is_active(), pir_is_warm(), pir_edge_count(), pir_active_count());
	return 0;
}

static int cmd_log(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "clear") == 0) {
		evlog_clear();
		return 0;
	}
	struct evlog_entry e;
	int64_t t0 = 0, prev = 0, ref_begin = -1;
	bool in_ref = false;
	int pir_in_ref = 0, pir_near_ref = 0, pir_total = 0;
	size_t n = evlog_count();

	for (size_t i = 0; i < n; i++) {
		if (!evlog_get(i, &e)) {
			break;
		}
		if (i == 0) {
			t0 = prev = e.t_us;
		}
		shell_print(sh, "%4u  +%9lld us  (d %8lld us)  %s", (unsigned)i,
			    (long long)(e.t_us - t0), (long long)(e.t_us - prev), evlog_type_name(e.type));
		prev = e.t_us;

		if (e.type == EV_EINK_BEGIN) {
			in_ref = true;
			ref_begin = e.t_us;
		} else if (e.type == EV_EINK_END) {
			in_ref = false;
		} else if (e.type == EV_PIR_ACTIVE || e.type == EV_PIR_IDLE) {
			pir_total++;
			if (in_ref) {
				pir_in_ref++;
			} else if (ref_begin >= 0 && (e.t_us - ref_begin) < 2000000) {
				pir_near_ref++;
			}
		}
	}
	shell_print(sh, "%u events. PIR edges: total=%d, inside a refresh window=%d, within 2 s after one=%d",
		    (unsigned)n, pir_total, pir_in_ref, pir_near_ref);
	return 0;
}

static int cmd_rot(const struct shell *sh, size_t argc, char **argv)
{
	/* chirp rot <0..3> [mirror 0|1] */
	int q = arg_int(sh, argc, argv, 1, 0);
	int m = arg_int(sh, argc, argv, 2, gfx_get_mirror());

	ui_set_orientation(q, m != 0);
	shell_print(sh, "rotation %d deg, mirror %d; run 'chirp draw' (8 combinations: rot 0..3 x mirror 0/1)",
		    (q & 3) * 90, m != 0);
	return 0;
}

static int cmd_circle(const struct shell *sh, size_t argc, char **argv)
{
	/* chirp circle <diameter> [dx dy]  (dx/dy: panel-native pixels from the panel centre) */
	int d = arg_int(sh, argc, argv, 1, CONFIG_UI_CIRCLE_DIAMETER);
	int dx = arg_int(sh, argc, argv, 2, CONFIG_UI_CENTER_DX);
	int dy = arg_int(sh, argc, argv, 3, CONFIG_UI_CENTER_DY);

	ui_set_circle(d, dx, dy);
	shell_print(sh, "circle diameter %d, centre offset dx=%d (long axis) dy=%d (short axis); 'chirp draw'", d, dx, dy);
	return 0;
}

static int cmd_guide(const struct shell *sh, size_t argc, char **argv)
{
	ui_show_guide(!(argc >= 2 && strcmp(argv[1], "off") == 0));
	return 0;
}

/* Take a measurement and show it (full refresh), regardless of the periodic loop. */
static int cmd_draw(const struct shell *sh, size_t argc, char **argv)
{
	struct sensor_data d;

	sensors_read(&d);
	ui_draw_dashboard(&d);
	return ui_present(true);
}

static int cmd_panel(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 3) {
		int w = (int)strtol(argv[1], NULL, 0), h = (int)strtol(argv[2], NULL, 0);

		if (ui_set_panel(w, h)) {
			shell_error(sh, "invalid size (w/8*h must be <= 48000 bytes)");
			return -EINVAL;
		}
	}
	shell_print(sh, "panel geometry %dx%d (controller RAM X x Y). Common: 122x250 2.13\", 128x296 2.9\", "
			"152x296 2.66\", 176x264 2.7\", 200x200 1.54\", 240x416 3.7\", 400x300 4.2\", 800x480 4.26\"",
		    eink_width(), eink_height());
	return 0;
}

/* Full refresh with the geometry test frame. */
static int cmd_frame(const struct shell *sh, size_t argc, char **argv)
{
	app_paused = true;
	ui_draw_frame();
	int rc = ui_present(true);

	shell_print(sh, "frame %dx%d drawn (rc=%d, BUSY %u ms)", eink_width(), eink_height(), rc,
		    eink_last_refresh_ms());
	return rc;
}

/*
 * A/B experiment: alternates idle / display refreshes / sensor reads and counts PIR edges
 * per phase. Keep still (and out of the PIR's view) while it runs, otherwise real motion
 * pollutes the result.
 */
static uint32_t phase_idle(int secs)
{
	uint32_t e0 = pir_edge_count();

	k_msleep(secs * 1000);
	return pir_edge_count() - e0;
}

static uint32_t phase_eink(int secs, int period_ms)
{
	uint32_t e0 = pir_edge_count();
	int64_t end = k_uptime_get() + secs * 1000;
	int i = 0;

	while (k_uptime_get() < end) {
		int64_t t0 = k_uptime_get();

		ui_draw_test_pattern(i++);
		ui_present_mode(EINK_PARTIAL, sleep_between);
		int64_t left = period_ms - (k_uptime_get() - t0);

		if (left > 0) {
			k_msleep(left);
		}
	}
	return pir_edge_count() - e0;
}

static uint32_t phase_sens(int secs)
{
	uint32_t e0 = pir_edge_count();
	int64_t end = k_uptime_get() + secs * 1000;
	struct sensor_data d;

	while (k_uptime_get() < end) {
		sensors_read(&d);
		k_msleep(100);
	}
	return pir_edge_count() - e0;
}

static int cmd_ab(const struct shell *sh, size_t argc, char **argv)
{
	int secs = arg_int(sh, argc, argv, 1, 20);
	int rounds = arg_int(sh, argc, argv, 2, 3);

	app_paused = true;
	shell_print(sh, "A/B: %d s per phase, %d round(s). KEEP STILL, away from the PIR.", secs, rounds);
	for (int r = 0; r < rounds; r++) {
		uint32_t a = phase_idle(secs);
		uint32_t b = phase_eink(secs, 4000);
		uint32_t c = phase_sens(secs);
		uint32_t a2 = phase_idle(secs);

		shell_print(sh, "round %d: PIR edges  idle=%u  eink-refresh=%u  sensors=%u  idle=%u  (per %d s)",
			    r, a, b, c, a2, secs);
	}
	shell_print(sh, "A/B done");
	return 0;
}

/*
 * Listening tour: runs each suspect activity for `secs` seconds and prints a numbered
 * label first, so you can note by ear which numbers squeal. Restores defaults at the end.
 */
static void run_for(int secs, bool refresh, bool sens, int refresh_period_ms)
{
	int64_t end = k_uptime_get() + secs * 1000;
	int64_t next_refresh = 0;
	struct sensor_data d;
	int i = 0;

	while (k_uptime_get() < end) {
		if (refresh && k_uptime_get() >= next_refresh) {
			ui_draw_test_pattern(i++);
			ui_present_mode(EINK_PARTIAL, sleep_between);
			next_refresh = k_uptime_get() + refresh_period_ms;
		}
		if (sens) {
			sensors_read(&d);
		}
		k_msleep(sens ? 20 : 50);
	}
}

static int cmd_tour(const struct shell *sh, size_t argc, char **argv)
{
	int secs = arg_int(sh, argc, argv, 1, 12);

	app_paused = true;
	sleep_between = true;
	eink_set_wait_mode(EINK_WAIT_LAZY, 10);
	shell_print(sh, "Listening tour, %d s each. Note the numbers that squeal.", secs);

	shell_print(sh, "[1] silence (idle)");
	k_msleep(secs * 1000);
	print_pmic(sh);
	shell_print(sh, "[2] I2C sensors only, back to back");
	run_for(secs, false, true, 0);
	print_pmic(sh);
	shell_print(sh, "[3] e-ink partial refresh every 2 s, BUSY lazy");
	run_for(secs, true, false, 2000);
	print_pmic(sh);
	eink_set_wait_mode(EINK_WAIT_POLL, 1);
	shell_print(sh, "[4] e-ink partial refresh every 2 s, BUSY polled every 1 ms");
	run_for(secs, true, false, 2000);
	print_pmic(sh);
	eink_set_wait_mode(EINK_WAIT_POLL, 10);
	shell_print(sh, "[5] e-ink partial refresh every 2 s, BUSY polled every 10 ms");
	run_for(secs, true, false, 2000);
	print_pmic(sh);
	eink_set_wait_mode(EINK_WAIT_LAZY, 10);
	shell_print(sh, "[6] sensors + e-ink refresh together (real use)");
	run_for(secs, true, true, 2000);
	print_pmic(sh);
	sleep_between = false;
	shell_print(sh, "[7] e-ink refresh every 2 s, panel NOT put to deep sleep");
	run_for(secs, true, false, 2000);
	print_pmic(sh);
	sleep_between = true;
	shell_print(sh, "[8] silence again (is the noise still there after a refresh?)");
	k_msleep(secs * 1000);
	shell_print(sh, "tour done");
	return 0;
}

/* chirp pmic [auto|hp|lp|pass|nohp]  -- changes only BOOST_OPER mode bits (volatile, voltage untouched) */
static int pmic_watch(const struct shell *sh, int secs)
{
	uint32_t count[8] = { 0 }, changes = 0;
	uint8_t prev = 0xFF, st;
	int64_t t0 = k_uptime_get(), end = t0 + secs * 1000;
	uint32_t samples = 0, printed = 0;

	shell_print(sh, "watching BOOST running mode for %d s (run 'chirp burst' in the meantime)", secs);
	while (k_uptime_get() < end) {
		if (sensors_reg_read(NPM_ADDR, NPM_BOOST_STATUS0, &st) == 0) {
			st &= 7;
			samples++;
			count[st]++;
			if (st != prev) {
				changes++;
				if (printed < 40) {
					shell_print(sh, "  +%6lld ms  -> %s", (long long)(k_uptime_get() - t0),
						    npm_status_name(st));
					printed++;
				}
				prev = st;
			}
		}
		k_busy_wait(1500);
		k_yield();
	}
	shell_print(sh, "%u samples, %u mode changes (%.1f per second)", samples, changes,
		    (double)changes / secs);
	static const char *const nm[] = { "HP", "LP", "ULP", "PASS", "DPS", "?", "?", "?" };

	for (int i = 0; i < 5; i++) {
		if (count[i]) {
			shell_print(sh, "  %-4s %u samples (%u%%)", nm[i], count[i],
				    samples ? (count[i] * 100) / samples : 0);
		}
	}
	return 0;
}

static int cmd_pmic(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 3 && strcmp(argv[1], "watch") == 0) {
		return pmic_watch(sh, (int)strtol(argv[2], NULL, 0));
	}
	if (argc >= 3 && strcmp(argv[1], "log") == 0) {
		/* chirp pmic log <secs>: VBAT / VOUT / boost mode every 0.5 s while you sweep the supply */
		int secs = (int)strtol(argv[2], NULL, 0);
		struct pmic_state st;

		shell_print(sh, "logging for %d s: change the supply now, slowly", secs);
		for (int i = 0; i < secs * 2; i++) {
			if (pmic_read(&st) == 0) {
				shell_print(sh, "t=%3d.%d s  VBAT=%4d mV  VOUT=%4d mV  boost=%s", i / 2, (i % 2) * 5,
					    st.vbat_mv, st.vout_mv, pmic_mode_short(st.status));
			}
			k_msleep(500);
		}
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "dump") == 0) {
		/* BOOST block 0x20..0x37: VOUT, OPER, LIMIT, IBATLIM, VBATSEL, VBATMINL/H, VOUTMIN, STATUS */
		for (int base = 0x20; base <= 0x37; base += 8) {
			char line[96];
			int n = snprintf(line, sizeof(line), "reg 0x%02x:", base);

			for (int i = 0; i < 8 && base + i <= 0x37; i++) {
				uint8_t v = 0;

				sensors_reg_read(NPM_ADDR, base + i, &v);
				n += snprintf(line + n, sizeof(line) - n, " %02x", v);
			}
			shell_print(sh, "%s", line);
		}
		return 0;
	}
	if (argc >= 2 && strcmp(argv[1], "restore") == 0) {
		int rc = pmic_restore_defaults();

		shell_print(sh, "boost settings restored to hardware defaults (rc=%d)", rc);
		k_msleep(50);
		print_pmic(sh);
		return rc;
	}
	if (argc >= 3 && strcmp(argv[1], "vbatmin") == 0) {
		int mv = (int)strtol(argv[2], NULL, 0);
		int rc = pmic_set_vbatmin_mv(mv);

		shell_print(sh, "boost VBATMIN -> %d mV (rc=%d; 650..3150, 50 mV steps, volatile)", mv, rc);
		return rc;
	}
	if (argc >= 3 && strcmp(argv[1], "vout") == 0) {
		int mv = (int)strtol(argv[2], NULL, 0);
		int rc = (mv >= 2400) ? pmic_set_vout_mv(mv) : -EINVAL;

		shell_print(sh, "boost VOUT -> %d mV (rc=%d; allowed 2400..3300, 50 mV steps, volatile)", mv, rc);
		k_msleep(50);
		print_pmic(sh);
		return rc;
	}
	if (argc >= 2) {
		static const struct { const char *n; uint8_t v; } modes[] = {
			{ "auto", 0 }, { "hp", 1 }, { "lp", 2 }, { "pass", 3 }, { "nohp", 4 },
		};
		bool ok = false;

		for (size_t i = 0; i < ARRAY_SIZE(modes); i++) {
			if (strcmp(argv[1], modes[i].n) == 0) {
				int rc = sensors_reg_update(NPM_ADDR, NPM_BOOST_OPER, 0x07, modes[i].v);

				shell_print(sh, "BOOST mode -> %s (rc=%d); resets to default on PMIC power-up",
					    modes[i].n, rc);
				ok = true;
			}
		}
		if (!ok) {
			shell_error(sh, "usage: chirp pmic [auto|hp|lp|pass|nohp]");
			return -EINVAL;
		}
		k_msleep(50);
	}
	print_pmic(sh);
	return 0;
}

static int cmd_burst(const struct shell *sh, size_t argc, char **argv)
{
	app_paused = false;
	app_trigger_burst();
	shell_print(sh, "burst requested (same as pressing a Top Board button); see 'chirp log' afterwards");
	return 0;
}

/* chirp iox [watch <secs>] -- raw TCA9534 inputs + INT line; press the Top Board buttons meanwhile */
static void print_iox(const struct shell *sh)
{
	uint8_t in = 0;
	int rc = sensors_reg_read(TCA9534_ADDR, 0x00, &in);

	shell_print(sh, "TCA9534 in=0x%02x (rc=%d) P2/USR_BTN_2=%d P3/USR_BTN_1=%d P4/RST=%d P5/ENC=%d P6/WALL=%d | "
			"INT asserted=%d, INT irqs=%u",
		    in, rc, !!(in & IOX_USR_BTN_2), !!(in & IOX_USR_BTN_1), !!(in & IOX_RST_BTN),
		    !!(in & IOX_ENC_BTN), !!(in & IOX_WALL_POWER), buttons_int_level(), buttons_int_count());
}

static int cmd_iox(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 3 && strcmp(argv[1], "watch") == 0) {
		int secs = (int)strtol(argv[2], NULL, 0);
		uint8_t prev = 0xAA, in;
		uint32_t pc = ~0U;

		shell_print(sh, "watching %d s: press/release the Top Board buttons now", secs);
		for (int t = 0; t < secs * 20; t++) {
			if (sensors_reg_read(TCA9534_ADDR, 0x00, &in) == 0 &&
			    (in != prev || buttons_int_count() != pc)) {
				print_iox(sh);
				prev = in;
				pc = buttons_int_count();
			}
			k_msleep(50);
		}
		return 0;
	}
	print_iox(sh);
	return 0;
}

/* chirp pin <port> <pin>: raw level with no bias / pull-up / pull-down (tells driven from floating) */
static int cmd_pin(const struct shell *sh, size_t argc, char **argv)
{
	if (argc < 3) {
		shell_error(sh, "usage: chirp pin <port 0..2> <pin>");
		return -EINVAL;
	}
	int port = (int)strtol(argv[1], NULL, 0), pin = (int)strtol(argv[2], NULL, 0);
	const struct device *g = port == 0 ? DEVICE_DT_GET(DT_NODELABEL(gpio0)) :
				 port == 1 ? DEVICE_DT_GET(DT_NODELABEL(gpio1)) :
					     DEVICE_DT_GET(DT_NODELABEL(gpio2));
	static const struct { const char *n; gpio_flags_t f; } cfg[] = {
		{ "no bias ", GPIO_INPUT },
		{ "pull-up ", GPIO_INPUT | GPIO_PULL_UP },
		{ "pull-down", GPIO_INPUT | GPIO_PULL_DOWN },
	};

	for (size_t i = 0; i < ARRAY_SIZE(cfg); i++) {
		gpio_pin_configure(g, pin, cfg[i].f);
		k_busy_wait(2000);
		shell_print(sh, "P%d.%02d %s -> %d", port, pin, cfg[i].n, gpio_pin_get_raw(g, pin));
	}
	gpio_pin_configure(g, pin, GPIO_INPUT | GPIO_PULL_UP);
	return 0;
}

static int cmd_mark(const struct shell *sh, size_t argc, char **argv)
{
	evlog_add(EV_MARK, 0);
	return 0;
}

static int cmd_pause(const struct shell *sh, size_t argc, char **argv)
{
	app_paused = true;
	shell_print(sh, "dashboard paused");
	return 0;
}

static int cmd_resume(const struct shell *sh, size_t argc, char **argv)
{
	app_paused = false;
	shell_print(sh, "dashboard resumed");
	return 0;
}

static int cmd_led(const struct shell *sh, size_t argc, char **argv)
{
	if (argc < 3) {
		shell_error(sh, "usage: chirp led <1|2|both> <on|off>");
		return -EINVAL;
	}
	uint8_t m = !strcmp(argv[1], "1") ? IOX_LED_1 : !strcmp(argv[1], "2") ? IOX_LED_2 :
		    (IOX_LED_1 | IOX_LED_2);

	return sensors_set_led(m, !strcmp(argv[2], "on"));
}

static int cmd_help(const struct shell *sh, size_t argc, char **argv)
{
	shell_print(sh,
		"Isolate the squeal by running one activity at a time:\n"
		"  chirp eink <full|part> [n] [period_ms]   display refreshes only\n"
		"  chirp sens [n] [period_ms]               I2C sensor reads only\n"
		"  chirp combo [n] [period_ms] [gap_ms]     sensors then refresh (reported scenario)\n"
		"  chirp overlap [n] [period_ms]            sensor reads while panel is BUSY\n"
		"  chirp busy lazy [ms] | poll [ms]         how BUSY is awaited (poll N wakes CPU at 1000/N Hz)\n"
		"  chirp sleep on|off                       panel deep-sleep between refreshes\n"
		"  chirp pir [on|off]                       PIR state / gate its interrupt\n"
		"  chirp log [clear]                        timeline + PIR edges inside refresh windows\n"
		"  chirp rot <0..3> | guide [on|off] | draw  orientation / alignment ring / redraw now\n"
		"  chirp panel [w h] | frame               set panel size / draw test frame\n"
		"  chirp tour [secs]                        numbered listening tour of every mode\n"
		"  chirp pmic [auto|hp|lp|pass|nohp] | watch <s> | vout <mV> | dump   nPM2100 boost\n"
		"  chirp mark | status | scan | pause | resume | led <1|2|both> <on|off>");
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(chirp_cmds,
	SHELL_CMD(help, NULL, "list tests", cmd_help),
	SHELL_CMD(status, NULL, "state of PIR / panel", cmd_status),
	SHELL_CMD(scan, NULL, "scan I2C bus", cmd_scan),
	SHELL_CMD(busy, NULL, "busy lazy [ms] | poll [ms]", cmd_busy),
	SHELL_CMD(sleep, NULL, "sleep on|off", cmd_sleep),
	SHELL_CMD(eink, NULL, "eink <full|part> [n] [period_ms]", cmd_eink),
	SHELL_CMD(sens, NULL, "sens [n] [period_ms]", cmd_sens),
	SHELL_CMD(combo, NULL, "combo [n] [period_ms] [gap_ms]", cmd_combo),
	SHELL_CMD(overlap, NULL, "overlap [n] [period_ms]", cmd_overlap),
	SHELL_CMD(pir, NULL, "pir [on|off]", cmd_pir),
	SHELL_CMD(log, NULL, "log [clear]", cmd_log),
	SHELL_CMD(rot, NULL, "rot <0..3> [mirror 0|1]", cmd_rot),
	SHELL_CMD(circle, NULL, "circle <diameter> [dx dy] panel-native offsets", cmd_circle),
	SHELL_CMD(guide, NULL, "guide [on|off] draw the visible-circle outline", cmd_guide),
	SHELL_CMD(draw, NULL, "measure + full refresh now", cmd_draw),
	SHELL_CMD(panel, NULL, "panel [w h] show/set panel geometry", cmd_panel),
	SHELL_CMD(frame, NULL, "draw geometry test frame (full refresh)", cmd_frame),
	SHELL_CMD(ab, NULL, "ab [secs] [rounds] idle/eink/sensors PIR-edge A/B test", cmd_ab),
	SHELL_CMD(tour, NULL, "tour [secs] numbered listening tour of all modes", cmd_tour),
	SHELL_CMD(pmic, NULL, "pmic [auto|hp|lp|pass|nohp] nPM2100 boost mode", cmd_pmic),
	SHELL_CMD(burst, NULL, "burst: same as a Top Board button press", cmd_burst),
	SHELL_CMD(iox, NULL, "iox [watch <secs>] raw expander inputs / INT line", cmd_iox),
	SHELL_CMD(pin, NULL, "pin <port> <pin> raw level with/without pulls", cmd_pin),
	SHELL_CMD(mark, NULL, "insert a marker in the log", cmd_mark),
	SHELL_CMD(pause, NULL, "pause the dashboard loop", cmd_pause),
	SHELL_CMD(resume, NULL, "resume the dashboard loop", cmd_resume),
	SHELL_CMD(led, NULL, "led <1|2|both> <on|off>", cmd_led),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(chirp, &chirp_cmds, "Audible-noise investigation tools", cmd_help);
