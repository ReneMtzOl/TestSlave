/*
 * SSD1680/81/83/77-class e-paper driver (24-pin FPC panels with GDR/RESE
 * boost circuit, 4-wire SPI) for the Main Board FPC1 connector.
 * Target panel: ET042EP02-YR 4.26" 800x480 (SSD1677). Smaller SSD168x panels work too.
 *
 * Pin map (BM15E -> FPC1):  SCLK P1.04, MOSI P1.05, DC P1.06, CS P1.07,
 *                           RST P1.08, BUSY P2.08  (see the board .dts)
 */
#ifndef SSD168X_H_
#define SSD168X_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum eink_refresh {
	EINK_FULL,      /* full waveform, flashes, clears ghosting */
	EINK_PARTIAL,   /* OTP partial waveform, no flash, some ghosting */
};

/* How the driver waits for BUSY to fall. BUSY is on P2.08, which has no GPIOTE
 * (no interrupt possible), so it must be polled. */
enum eink_wait_mode {
	EINK_WAIT_LAZY,  /* sleep ~80% of the expected time, then poll (default, fewest CPU wake-ups) */
	EINK_WAIT_POLL,  /* poll every N ms from the start (CPU wakes at 1000/N Hz) */
};

int  eink_init(void);
int  eink_wake(void);                       /* hardware reset + init after deep sleep */
int  eink_sleep(void);                      /* deep sleep (RAM kept), ~0.2 uA */
int  eink_refresh(enum eink_refresh mode);  /* push framebuffer to the panel and refresh */
bool eink_is_asleep(void);

uint8_t *eink_framebuffer(size_t *len);     /* 1 bpp, 0 = black, native portrait layout */
int  eink_row_bytes(void);
int  eink_width(void);
int  eink_height(void);
int  eink_set_geometry(int w, int h);       /* runtime panel size (w/8*h <= 48000 bytes) */

void eink_set_wait_mode(enum eink_wait_mode m, int poll_ms);
enum eink_wait_mode eink_get_wait_mode(int *poll_ms);

uint32_t eink_last_refresh_ms(void);        /* BUSY duration of last refresh */
uint32_t eink_refresh_count(void);

#endif
