/* Minimal 1-bpp drawing layer on top of the SSD168x framebuffer. */
#ifndef GFX_H_
#define GFX_H_

#include <stdint.h>
#include <stdbool.h>
#include "fonts.h"

void gfx_init(uint8_t *fb, int native_w, int native_h, int row_bytes);
void gfx_set_rotation(int rot);             /* 0..3, multiples of 90 deg */
int  gfx_get_rotation(void);
void gfx_set_mirror(bool on);              /* flip the logical vertical axis (fixes mirrored text) */
bool gfx_get_mirror(void);
/* Convert a point given in panel-native pixels to logical (rotated/mirrored) coordinates. */
void gfx_native_to_logical(int nx, int ny, int *x, int *y);
int  gfx_width(void);                       /* logical size after rotation */
int  gfx_height(void);

void gfx_clear(bool white);
void gfx_pixel(int x, int y, bool black);
void gfx_rect(int x, int y, int w, int h, bool fill, bool black);
void gfx_hline(int x, int y, int w, bool black);
void gfx_circle(int cx, int cy, int r, bool black);   /* outline, midpoint algorithm */

/* Text with the built-in 10x16 font, integer scale. Returns drawn width in pixels. */
int  gfx_text(int x, int y, const char *s, int scale, bool black);
int  gfx_text_width(const char *s, int scale);
int  gfx_text_height(int scale);

/* Proportional fonts (UTF-8: only the degree sign is supported beyond ASCII). */
int  gfx_font_text(const struct gfx_font *f, int x, int y, const char *s, bool black);
int  gfx_font_width(const struct gfx_font *f, const char *s);

#endif
