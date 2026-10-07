#include <string.h>
#include "gfx.h"
#include "font10x16.h"

static uint8_t *fbuf;
static int nw, nh, rowb, rot;
static bool mirror;

void gfx_init(uint8_t *fb, int native_w, int native_h, int row_bytes)
{
	fbuf = fb;
	nw = native_w;
	nh = native_h;
	rowb = row_bytes;
	rot = 0;
}

void gfx_set_rotation(int r) { rot = r & 3; }
void gfx_set_mirror(bool on) { mirror = on; }
bool gfx_get_mirror(void) { return mirror; }
int gfx_get_rotation(void) { return rot; }
int gfx_width(void) { return (rot & 1) ? nh : nw; }
int gfx_height(void) { return (rot & 1) ? nw : nh; }

void gfx_native_to_logical(int nx, int ny, int *x, int *y)
{
	int lx, ly;

	switch (rot) {
	default:
	case 0: lx = nx;          ly = ny;          break;
	case 1: lx = ny;          ly = nw - 1 - nx; break;
	case 2: lx = nw - 1 - nx; ly = nh - 1 - ny; break;
	case 3: lx = nh - 1 - ny; ly = nx;          break;
	}
	if (mirror) {
		ly = gfx_height() - 1 - ly;
	}
	*x = lx;
	*y = ly;
}

void gfx_clear(bool white)
{
	memset(fbuf, white ? 0xFF : 0x00, rowb * nh);
}

void gfx_pixel(int x, int y, bool black)
{
	int px, py;

	if (x < 0 || y < 0 || x >= gfx_width() || y >= gfx_height()) {
		return;
	}
	if (mirror) {
		y = gfx_height() - 1 - y;
	}
	switch (rot) {
	default:
	case 0: px = x;          py = y;          break;
	case 1: px = nw - 1 - y; py = x;          break;
	case 2: px = nw - 1 - x; py = nh - 1 - y; break;
	case 3: px = y;          py = nh - 1 - x; break;
	}
	uint8_t *p = &fbuf[py * rowb + (px >> 3)];
	uint8_t m = 0x80 >> (px & 7);

	if (black) {
		*p &= ~m;
	} else {
		*p |= m;
	}
}

void gfx_hline(int x, int y, int w, bool black)
{
	for (int i = 0; i < w; i++) {
		gfx_pixel(x + i, y, black);
	}
}

void gfx_rect(int x, int y, int w, int h, bool fill, bool black)
{
	if (fill) {
		for (int j = 0; j < h; j++) {
			gfx_hline(x, y + j, w, black);
		}
		return;
	}
	gfx_hline(x, y, w, black);
	gfx_hline(x, y + h - 1, w, black);
	for (int j = 0; j < h; j++) {
		gfx_pixel(x, y + j, black);
		gfx_pixel(x + w - 1, y + j, black);
	}
}

void gfx_circle(int cx, int cy, int r, bool black)
{
	int x = r, y = 0, err = 1 - r;

	while (x >= y) {
		gfx_pixel(cx + x, cy + y, black); gfx_pixel(cx - x, cy + y, black);
		gfx_pixel(cx + x, cy - y, black); gfx_pixel(cx - x, cy - y, black);
		gfx_pixel(cx + y, cy + x, black); gfx_pixel(cx - y, cy + x, black);
		gfx_pixel(cx + y, cy - x, black); gfx_pixel(cx - y, cy - x, black);
		y++;
		if (err < 0) {
			err += 2 * y + 1;
		} else {
			x--;
			err += 2 * (y - x) + 1;
		}
	}
}

int gfx_text_width(const char *s, int scale)
{
	return (int)strlen(s) * FONT_W * scale;
}

int gfx_text_height(int scale)
{
	return FONT_H * scale;
}

static void glyph(int x, int y, char c, int scale, bool black)
{
	if (c < FONT_FIRST || c > FONT_LAST) {
		c = '?';
	}
	const uint8_t *g = &font10x16[(c - FONT_FIRST) * FONT_W * FONT_BYTES_PER_COL];

	for (int col = 0; col < FONT_W; col++) {
		for (int row = 0; row < FONT_H; row++) {
			uint8_t b = g[col * FONT_BYTES_PER_COL + (row >> 3)];

			if (b & (1 << (row & 7))) {
				if (scale == 1) {
					gfx_pixel(x + col, y + row, black);
				} else {
					gfx_rect(x + col * scale, y + row * scale, scale, scale, true, black);
				}
			}
		}
	}
}

int gfx_text(int x, int y, const char *s, int scale, bool black)
{
	int cx = x;

	for (; *s; s++) {
		glyph(cx, y, *s, scale, black);
		cx += FONT_W * scale;
	}
	return cx - x;
}

/* ---- proportional fonts ------------------------------------------------- */

static int glyph_of(const char **s)
{
	unsigned char c = (unsigned char)**s;

	if (c == 0xC2 && (unsigned char)(*s)[1] == 0xB0) {   /* degree sign */
		*s += 2;
		return 95;
	}
	(*s)++;
	return (c >= 32 && c <= 126) ? c - 32 : -1;
}

int gfx_font_width(const struct gfx_font *f, const char *s)
{
	int w = 0;

	while (*s) {
		int g = glyph_of(&s);

		if (g >= 0) {
			w += f->adv[g];
		}
	}
	return w;
}

int gfx_font_text(const struct gfx_font *f, int x, int y, const char *s, bool black)
{
	int cx = x;

	while (*s) {
		int g = glyph_of(&s);

		if (g < 0 || f->adv[g] == 0) {
			continue;
		}
		int w = f->adv[g], rb = (w + 7) / 8;
		const uint8_t *d = &f->bits[f->off[g]];

		for (int row = 0; row < f->height; row++) {
			for (int col = 0; col < w; col++) {
				if (d[row * rb + (col >> 3)] & (0x80 >> (col & 7))) {
					gfx_pixel(cx + col, y + row, black);
				}
			}
		}
		cx += w;
	}
	return cx - x;
}
