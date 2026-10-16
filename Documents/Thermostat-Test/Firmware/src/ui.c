#include <stdio.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include "ui.h"
#include "gfx.h"
#include "pir.h"
#include "pmic.h"

static uint32_t since_full;

int ui_init(void)
{
	size_t len;
	uint8_t *fb = eink_framebuffer(&len);

	gfx_init(fb, eink_width(), eink_height(), eink_row_bytes());
	gfx_set_rotation(CONFIG_UI_ROTATION / 90);
	gfx_set_mirror(IS_ENABLED(CONFIG_UI_MIRROR));
	gfx_clear(true);
	return 0;
}

/* Format milli-units with one decimal: 23456 -> "23.5" */
static void fmt1(char *out, size_t n, int32_t milli)
{
	int32_t a = abs(milli);
	int32_t tenths = (a + 50) / 100;

	snprintf(out, n, "%s%d.%d", milli < 0 ? "-" : "", (int)(tenths / 10), (int)(tenths % 10));
}

int ui_set_panel(int w, int h)
{
	int rot = gfx_get_rotation();
	bool mir = gfx_get_mirror();
	int rc = eink_set_geometry(w, h);

	if (rc == 0) {
		ui_init();
		gfx_set_rotation(rot);
		gfx_set_mirror(mir);
	}
	return rc;
}

/* 3 px frame at the edge of the declared area, diagonals, centre cross, and a tick
 * every 50 px along the top/left edges. If the declared size equals the real panel,
 * the whole frame is visible and clean; if not, it is cut or surrounded by noise. */
void ui_draw_frame(void)
{
	int W = gfx_width(), H = gfx_height();
	char s[32];

	gfx_clear(true);
	for (int i = 0; i < 3; i++) {
		gfx_rect(i, i, W - 2 * i, H - 2 * i, false, true);
	}
	for (int x = 0; x < W; x++) {
		gfx_pixel(x, x * H / W, true);
		gfx_pixel(x, H - 1 - x * H / W, true);
	}
	for (int x = 50; x < W; x += 50) {
		gfx_rect(x, 3, 2, 12, true, true);
	}
	for (int y = 50; y < H; y += 50) {
		gfx_rect(3, y, 12, 2, true, true);
	}
	snprintf(s, sizeof(s), "%dx%d", W, H);
	gfx_text(W / 2 - gfx_text_width(s, 2) / 2, H / 2 - 40, s, 2, true);
}

static int circle_d = CONFIG_UI_CIRCLE_DIAMETER;
static int circle_dx = CONFIG_UI_CENTER_DX;
static int circle_dy = CONFIG_UI_CENTER_DY;

void ui_set_orientation(int rot, bool mirror)
{
	gfx_set_rotation(rot);
	gfx_set_mirror(mirror);
}

void ui_set_circle(int d, int dx, int dy)
{
	circle_d = d;
	circle_dx = dx;
	circle_dy = dy;
}

static bool guide;

void ui_show_guide(bool on) { guide = on; }

void ui_set_rotation(int q)
{
	gfx_set_rotation(q);
}

/* integer sqrt (no libm needed) */
static int isqrt(int v)
{
	int r = 0;

	while ((r + 1) * (r + 1) <= v) {
		r++;
	}
	return r;
}

/*
 * Draw `text` centred horizontally on the circle with its digits/capitals centred
 * vertically at cy + yc. The first font in `fonts` (ordered large -> small) whose
 * text fits the chord of the circle at its top/bottom edge (with a margin) is used,
 * so nothing is hidden by the enclosure.
 */
static void row(int cx, int cy, int R, int yc, const char *text,
		const struct gfx_font *const *fonts, int n, bool black)
{
	const struct gfx_font *f = fonts[n - 1];
	int margin = 12;

	for (int i = 0; i < n; i++) {
		int h = fonts[i]->baseline - fonts[i]->cap_top;      /* digit height */
		int dy = abs(yc) + h / 2;
		int chord = (dy >= R) ? 0 : 2 * isqrt(R * R - dy * dy);

		if (gfx_font_width(fonts[i], text) + margin <= chord) {
			f = fonts[i];
			break;
		}
	}
	int w = gfx_font_width(f, text);
	int digit_h = f->baseline - f->cap_top;

	gfx_font_text(f, cx - w / 2, cy + yc - digit_h / 2 - f->cap_top, text, black);
}

static char banner[24];
static int pmic_vbat_mv;
static char pmic_mode[8];

void ui_set_pmic(int vbat_mv, const char *mode)
{
	pmic_vbat_mv = vbat_mv;
	snprintf(pmic_mode, sizeof(pmic_mode), "%s", mode);
}

void ui_set_banner(const char *text)
{
	if (text) {
		snprintf(banner, sizeof(banner), "%s", text);
	} else {
		banner[0] = '\0';
	}
}

static const struct gfx_font *const F_BIG[] = { &font_big, &font_big2, &font_med, &font_small };
static const struct gfx_font *const F_TXT[] = { &font_med, &font_small };
static const struct gfx_font *const F_SMALL[] = { &font_small };

/*
 * The enclosure only shows a circle (default 440 px on the 480 px tall panel,
 * configurable). Everything is laid out inside it.
 */
void ui_draw_dashboard(const struct sensor_data *d)
{
	char a[24], line[72];
	int W = gfx_width(), H = gfx_height();
	int R = (circle_d > 0) ? circle_d / 2 : ((W < H) ? W : H) / 3;
	int cx, cy;

	/* Circle centre is configured in panel-native pixels so it survives rotation changes. */
	gfx_native_to_logical(eink_width() / 2 + circle_dx, eink_height() / 2 + circle_dy, &cx, &cy);

	int32_t main_t = 0;
	bool have_t = false;

	gfx_clear(true);

	if (d->tmp119_a_ok) {
		main_t = d->tmp119_a_mc; have_t = true;
	} else if (d->sht_ok) {
		main_t = d->sht_t_mc; have_t = true;
	} else if (d->dps_ok) {
		main_t = d->dps_t_mc; have_t = true;
	}

	/* PIR badge at the top of the circle (inverted box when motion is active) */
	bool act = pir_is_active() && pir_is_warm();
	const char *badge = !pir_is_warm() ? "WARM-UP" : (act ? "MOTION" : "idle");
	int yb = -(R * 82) / 100;

	if (act) {
		int bw = gfx_font_width(&font_med, badge) + 24;
		int bh = font_med.baseline - font_med.cap_top + 20;

		gfx_rect(cx - bw / 2, cy + yb - bh / 2, bw, bh, true, true);
	}
	row(cx, cy, R, yb, badge, F_TXT, ARRAY_SIZE(F_TXT), !act);

	/* Big temperature, e.g. "23.1°C" */
	if (have_t) {
		fmt1(a, sizeof(a), main_t);
		snprintf(line, sizeof(line), "%sÂ°" "C", a);
	} else {
		snprintf(line, sizeof(line), "--.-Â°" "C");
	}
	row(cx, cy, R, -(R * 38) / 100, line, F_BIG, ARRAY_SIZE(F_BIG), true);

	if (d->sht_ok) {
		fmt1(a, sizeof(a), d->sht_rh_m);
		snprintf(line, sizeof(line), "RH %s %%", a);
	} else {
		snprintf(line, sizeof(line), "RH --");
	}
	row(cx, cy, R, (R * 8) / 100, line, F_TXT, ARRAY_SIZE(F_TXT), true);

	if (d->dps_ok) {
		fmt1(a, sizeof(a), d->dps_p_pa * 10);          /* Pa -> hPa, 1 decimal */
		snprintf(line, sizeof(line), "%s hPa", a);
	} else {
		snprintf(line, sizeof(line), "-- hPa");
	}
	row(cx, cy, R, (R * 30) / 100, line, F_TXT, ARRAY_SIZE(F_TXT), true);

	if (d->als_ok) {
		snprintf(line, sizeof(line), "%d lux", (int)(d->lux_m / 1000));
	} else {
		snprintf(line, sizeof(line), "-- lux");
	}
	row(cx, cy, R, (R * 52) / 100, line, F_TXT, ARRAY_SIZE(F_TXT), true);

	if (d->tmp119_b_ok) {
		fmt1(a, sizeof(a), d->tmp119_b_mc);
		snprintf(line, sizeof(line), "Top %sÂ°" "C", a);
	} else {
		snprintf(line, sizeof(line), "Top --");
	}
	row(cx, cy, R, (R * 72) / 100, line, F_TXT, ARRAY_SIZE(F_TXT), true);

	if (banner[0]) {
		row(cx, cy, R, (R * 88) / 100, banner, F_SMALL, ARRAY_SIZE(F_SMALL), true);
	} else {
		if (pmic_mode[0]) {
			snprintf(line, sizeof(line), "PIR x%u  %d.%02dV %s", (unsigned)pir_active_count(),
				 pmic_vbat_mv / 1000, (pmic_vbat_mv % 1000) / 10, pmic_mode);
		} else {
			snprintf(line, sizeof(line), "PIR x%u", (unsigned)pir_active_count());
		}
		row(cx, cy, R, (R * 88) / 100, line, F_SMALL, ARRAY_SIZE(F_SMALL), true);
	}

	if (guide) {
		gfx_circle(cx, cy, R, true);
		gfx_circle(cx, cy, R - 1, true);
	}
}

/* Notice screen laid out inside the visible circle: inverted title box + two lines. */
void ui_draw_message(const char *title, const char *line2, const char *line3)
{
	int W = gfx_width(), H = gfx_height();
	int R = (circle_d > 0) ? circle_d / 2 : ((W < H) ? W : H) / 3;
	int cx, cy;

	gfx_native_to_logical(eink_width() / 2 + circle_dx, eink_height() / 2 + circle_dy, &cx, &cy);
	gfx_clear(true);

	int tw = gfx_font_width(&font_med, title);
	int bh = font_med.baseline - font_med.cap_top + 36;
	int yt = -(R * 25) / 100;

	gfx_rect(cx - tw / 2 - 20, cy + yt - bh / 2, tw + 40, bh, true, true);
	row(cx, cy, R, yt, title, F_TXT, ARRAY_SIZE(F_TXT), false);
	row(cx, cy, R, (R * 22) / 100, line2, F_TXT, ARRAY_SIZE(F_TXT), true);
	row(cx, cy, R, (R * 50) / 100, line3, F_SMALL, ARRAY_SIZE(F_SMALL), true);
	if (guide) {
		gfx_circle(cx, cy, R, true);
		gfx_circle(cx, cy, R - 1, true);
	}
}

void ui_draw_test_pattern(int step)
{
	int W = gfx_width(), H = gfx_height();

	gfx_clear(true);
	/* Vertical bars whose phase moves with `step`, plus a counter. */
	for (int x = 0; x < W; x += 8) {
		if (((x / 8) + step) & 1) {
			gfx_rect(x, 40, 8, H - 40, true, true);
		}
	}
	char s[24];

	snprintf(s, sizeof(s), "TEST %d", step);
	gfx_text(4, 4, s, 2, true);
}

static int refresh_pmic_mode = CONFIG_NPM_REFRESH_MODE;

void ui_set_refresh_pmic_mode(int m) { refresh_pmic_mode = m; }

int ui_get_refresh_pmic_mode(void) { return refresh_pmic_mode; }

int ui_present_mode(enum eink_refresh mode, bool sleep_after)
{
	/*
	 * The pulsed load of the panel makes the boost audible in automatic mode. Hold it in a steady
	 * mode while the panel works: HP (switches continuously, nestable with the caller's hold) or
	 * pass-through (not switching, VOUT follows the battery).
	 */
	if (refresh_pmic_mode == 1) {
		pmic_hp_acquire();
	} else if (refresh_pmic_mode == 2) {
		pmic_set_boost_mode(3);
		k_msleep(CONFIG_NPM_HP_HEAD_MS);
	}
	int rc = eink_refresh(mode);

	if (rc == 0 && sleep_after) {
		rc = eink_sleep();        /* the panel's power-down is also a load step */
	}
	if (refresh_pmic_mode == 1) {
		pmic_hp_release();
	} else if (refresh_pmic_mode == 2) {
		k_msleep(CONFIG_NPM_HP_TAIL_MS);
		pmic_set_boost_mode(0);
	}
	return rc;
}

int ui_present(bool force_full)
{
	enum eink_refresh m = EINK_PARTIAL;

	if (force_full || since_full >= CONFIG_EINK_FULL_EVERY_N) {
		m = EINK_FULL;
		since_full = 0;
	} else {
		since_full++;
	}
	return ui_present_mode(m, true);
}
