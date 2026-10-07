#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/logging/log.h>
#include "ssd168x.h"
#include "evlog.h"

LOG_MODULE_REGISTER(eink, LOG_LEVEL_INF);

#define ZU DT_PATH(zephyr_user)

/* Geometry is adjustable at run time (chirp panel <w> <h>) so the real panel can be
 * identified without rebuilding; buffers are sized for the largest supported panel. */
#define FB_MAX    48000                 /* 800x480 */
static int W = CONFIG_EINK_WIDTH;
static int H = CONFIG_EINK_HEIGHT;
/* SSD1677 (panels wider than 400 px) takes X RAM addresses in pixels (2 bytes);
 * SSD1680/81/83 take them in bytes (1 byte). */
#define X_IN_PIXELS (W > 400)
#define ROW_BYTES ((W + 7) / 8)
#define FB_SIZE   (ROW_BYTES * H)

/* SSD168x commands */
#define CMD_DRIVER_OUTPUT   0x01
#define CMD_DEEP_SLEEP      0x10
#define CMD_DATA_ENTRY      0x11
#define CMD_SW_RESET        0x12
#define CMD_TEMP_SENSOR     0x18
#define CMD_MASTER_ACTIVATE 0x20
#define CMD_DISP_UPDATE_1   0x21
#define CMD_DISP_UPDATE_2   0x22
#define CMD_WRITE_RAM_BW    0x24
#define CMD_WRITE_RAM_RED   0x26
#define CMD_BORDER          0x3C
#define CMD_RAM_X_RANGE     0x44
#define CMD_RAM_Y_RANGE     0x45
#define CMD_RAM_X_COUNTER   0x4E
#define CMD_RAM_Y_COUNTER   0x4F

/* 0x22 sequences: see SSD1680 datasheet "Display Update Sequence Option".
 * Same values used by the GxEPD2 library for SSD1680 panels (GDEY0213B74 etc.). */
#define UPDATE_FULL     0xF7  /* clk+analog, load temp, load LUT, display (mode 1), analog off */
#define UPDATE_PARTIAL  0xFC  /* clk+analog, load temp, display (mode 2: OTP partial LUT) */

#define BUSY_TIMEOUT_FULL_MS    12000   /* 4.2" full refresh takes ~4 s */
#define BUSY_TIMEOUT_CMD_MS     1000

static const struct gpio_dt_spec dc_gpio   = GPIO_DT_SPEC_GET(ZU, eink_dc_gpios);
static const struct gpio_dt_spec rst_gpio  = GPIO_DT_SPEC_GET(ZU, eink_rst_gpios);
static const struct gpio_dt_spec busy_gpio = GPIO_DT_SPEC_GET(ZU, eink_busy_gpios);
static const struct gpio_dt_spec cs_gpio   = GPIO_DT_SPEC_GET(ZU, eink_cs_gpios);
static const struct device *spi_dev = DEVICE_DT_GET(DT_NODELABEL(spi21));

static const struct spi_config spi_cfg = {
	.frequency = 4000000,
	.operation = SPI_WORD_SET(8) | SPI_TRANSFER_MSB | SPI_OP_MODE_MASTER,
	.slave = 0,
};

static uint8_t fb[FB_MAX];
static uint8_t prev[FB_MAX];   /* what the panel currently shows */
static K_MUTEX_DEFINE(lock);
static bool asleep = true;
static bool ram_primed;          /* prev[] holds what the panel shows */
static enum eink_wait_mode wait_mode = EINK_WAIT_LAZY;
static int poll_ms = 10;
/* Expected BUSY time per refresh type, learned from the last refresh (ms). */
static uint32_t expect_ms[2] = { 1500, 300 };   /* [EINK_FULL], [EINK_PARTIAL] */
static uint32_t last_ms, count;

uint8_t *eink_framebuffer(size_t *len)
{
	if (len) {
		*len = FB_SIZE;
	}
	return fb;
}
int eink_row_bytes(void) { return ROW_BYTES; }
int eink_width(void) { return W; }
int eink_height(void) { return H; }

int eink_set_geometry(int w, int h)
{
	if (w < 8 || h < 8 || ((w + 7) / 8) * h > FB_MAX) {
		return -EINVAL;
	}
	k_mutex_lock(&lock, K_FOREVER);
	W = w;
	H = h;
	memset(fb, 0xFF, sizeof(fb));
	memset(prev, 0xFF, sizeof(prev));
	asleep = true;          /* force a full controller re-init with the new size */
	ram_primed = false;
	k_mutex_unlock(&lock);
	return 0;
}
bool eink_is_asleep(void) { return asleep; }
uint32_t eink_last_refresh_ms(void) { return last_ms; }
uint32_t eink_refresh_count(void) { return count; }

void eink_set_wait_mode(enum eink_wait_mode m, int ms)
{
	wait_mode = m;
	poll_ms = ms < 1 ? 1 : ms;
}

enum eink_wait_mode eink_get_wait_mode(int *ms)
{
	if (ms) {
		*ms = poll_ms;
	}
	return wait_mode;
}

/* ---- low level SPI ------------------------------------------------------ */

/* One CS-framed SPI transfer, split into chunks the SPIM EasyDMA is happy with. */
static int spi_tx(const uint8_t *buf, size_t len)
{
	int rc = 0;

	gpio_pin_set_dt(&cs_gpio, 1);   /* manual CS, active low */
	while (len && rc == 0) {
		size_t n = len > 4096 ? 4096 : len;
		struct spi_buf b = { .buf = (void *)buf, .len = n };
		struct spi_buf_set s = { .buffers = &b, .count = 1 };

		rc = spi_write(spi_dev, &spi_cfg, &s);
		buf += n;
		len -= n;
	}
	gpio_pin_set_dt(&cs_gpio, 0);
	return rc;
}

static int cmd(uint8_t c)
{
	gpio_pin_set_dt(&dc_gpio, 0);
	return spi_tx(&c, 1);
}

static int data(const uint8_t *d, size_t len)
{
	gpio_pin_set_dt(&dc_gpio, 1);
	return spi_tx(d, len);
}

static int cmd_d(uint8_t c, const uint8_t *d, size_t len)
{
	int rc = cmd(c);

	if (rc == 0 && len) {
		rc = data(d, len);
	}
	return rc;
}

static int cmd_b(uint8_t c, uint8_t b)
{
	return cmd_d(c, &b, 1);
}

/* ---- BUSY handling ------------------------------------------------------ */

/*
 * BUSY is wired to P2.08. Port P2 has NO GPIOTE on the nRF54L15, so it cannot
 * raise an interrupt: the only way to know when the panel is done is to read
 * the pin. Two strategies:
 *   POLL: read every poll_ms from the start (CPU wakes 1000/poll_ms times per second)
 *   LAZY: sleep for ~80% of the expected duration first, then poll (few wake-ups)
 */
static int wait_idle(int timeout_ms, uint32_t expect)
{
	int64_t end = k_uptime_get() + timeout_ms;

	if (wait_mode == EINK_WAIT_LAZY && expect > 50) {
		k_msleep(expect * 8 / 10);
	}
	while (gpio_pin_get_dt(&busy_gpio) > 0) {
		if (k_uptime_get() > end) {
			return -ETIMEDOUT;
		}
		k_msleep(poll_ms);
	}
	return 0;
}

/* ---- init sequence ------------------------------------------------------ */

static void hw_reset(void)
{
	gpio_pin_set_dt(&rst_gpio, 1);   /* RST asserted (active low pin) */
	k_msleep(10);
	gpio_pin_set_dt(&rst_gpio, 0);
	k_msleep(10);
}

static int set_ram_window(void)
{
	uint8_t y[] = { 0, 0, (H - 1) & 0xFF, (H - 1) >> 8 };
	uint8_t cy[] = { 0, 0 };
	int rc;

	if (X_IN_PIXELS) {
		uint8_t x[] = { 0, 0, (W - 1) & 0xFF, (W - 1) >> 8 };
		uint8_t cx[] = { 0, 0 };

		rc = cmd_d(CMD_RAM_X_RANGE, x, sizeof(x));
		rc |= cmd_d(CMD_RAM_Y_RANGE, y, sizeof(y));
		rc |= cmd_d(CMD_RAM_X_COUNTER, cx, sizeof(cx));
	} else {
		uint8_t x[] = { 0, ROW_BYTES - 1 };
		uint8_t cx = 0;

		rc = cmd_d(CMD_RAM_X_RANGE, x, sizeof(x));
		rc |= cmd_d(CMD_RAM_Y_RANGE, y, sizeof(y));
		rc |= cmd_d(CMD_RAM_X_COUNTER, &cx, 1);
	}
	rc |= cmd_d(CMD_RAM_Y_COUNTER, cy, sizeof(cy));
	return rc;
}

/* Display update control 1: full waveform ignores the RED plane (bypass as 0, as the
 * GDEY042T81 reference init does); partial compares BW against RED (previous frame). */
static int set_update_ctrl(bool partial)
{
	uint8_t v[2] = { partial ? 0x00 : 0x40, 0x00 };

	return cmd_d(CMD_DISP_UPDATE_1, v, sizeof(v));
}

static int controller_init(bool partial)
{
	uint8_t drv[] = { (H - 1) & 0xFF, (H - 1) >> 8, X_IN_PIXELS ? 0x02 : 0x00 };
	static const uint8_t boost[] = { 0xAE, 0xC7, 0xC3, 0xC0, 0x80 };   /* SSD1677 soft start */
	int rc;

	hw_reset();
	rc = wait_idle(BUSY_TIMEOUT_CMD_MS, 0);
	if (rc) {
		LOG_ERR("BUSY stuck high after reset (check FPC / VDD_IO)");
		return rc;
	}
	rc = cmd(CMD_SW_RESET);
	k_msleep(5);
	rc |= wait_idle(BUSY_TIMEOUT_CMD_MS, 0);
	if (X_IN_PIXELS) {
		rc |= cmd_b(CMD_TEMP_SENSOR, 0x80);
		rc |= cmd_d(0x0C, boost, sizeof(boost));
	}
	rc |= cmd_d(CMD_DRIVER_OUTPUT, drv, sizeof(drv));
	rc |= cmd_b(CMD_DATA_ENTRY, 0x03);          /* X increment, Y increment */
	rc |= cmd_b(CMD_BORDER, partial ? 0x80 : 0x05);
	rc |= cmd_b(CMD_TEMP_SENSOR, 0x80);         /* internal temperature sensor */
	rc |= set_update_ctrl(partial);
	rc |= set_ram_window();
	rc |= wait_idle(BUSY_TIMEOUT_CMD_MS, 0);
	return rc;
}

int eink_init(void)
{
	int rc;

	if (!device_is_ready(spi_dev) || !gpio_is_ready_dt(&dc_gpio) ||
	    !gpio_is_ready_dt(&rst_gpio) || !gpio_is_ready_dt(&busy_gpio) ||
	    !gpio_is_ready_dt(&cs_gpio)) {
		return -ENODEV;
	}
	gpio_pin_configure_dt(&dc_gpio, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&rst_gpio, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&cs_gpio, GPIO_OUTPUT_INACTIVE);
	gpio_pin_configure_dt(&busy_gpio, GPIO_INPUT);

	memset(fb, 0xFF, sizeof(fb));   /* white */

	k_mutex_lock(&lock, K_FOREVER);
	rc = controller_init(false);
	asleep = (rc != 0);
	ram_primed = false;
	k_mutex_unlock(&lock);
	LOG_INF("e-ink %dx%d init %s", W, H, rc ? "FAILED" : "ok");
	return rc;
}

int eink_wake(void)
{
	int rc = 0;

	k_mutex_lock(&lock, K_FOREVER);
	if (asleep) {
		rc = controller_init(false);
		asleep = (rc != 0);
	}
	k_mutex_unlock(&lock);
	return rc;
}

int eink_sleep(void)
{
	int rc = 0;

	k_mutex_lock(&lock, K_FOREVER);
	if (!asleep) {
		rc = cmd_b(CMD_DEEP_SLEEP, 0x01);   /* mode 1: keep RAM */
		asleep = true;
	}
	k_mutex_unlock(&lock);
	return rc;
}

int eink_refresh(enum eink_refresh mode)
{
	int rc = 0;
	int64_t t0;

	k_mutex_lock(&lock, K_FOREVER);

	if (mode == EINK_PARTIAL && !ram_primed) {
		mode = EINK_FULL;   /* no previous image in RED RAM yet */
	}
	if (asleep) {
		rc = controller_init(mode == EINK_PARTIAL);
		if (rc) {
			goto out;
		}
		asleep = false;
	} else {
		rc = cmd_b(CMD_BORDER, mode == EINK_PARTIAL ? 0x80 : 0x05);
		rc |= set_update_ctrl(mode == EINK_PARTIAL);
	}

	/* BW RAM = new image, RED RAM = previous image (partial) or new image (full).
	 * We keep our own copy of the previous frame so this does not depend on the
	 * controller RAM surviving deep sleep / hardware reset. */
	rc |= set_ram_window();
	rc |= cmd(CMD_WRITE_RAM_BW);
	rc |= data(fb, FB_SIZE);
	rc |= set_ram_window();
	rc |= cmd(CMD_WRITE_RAM_RED);
	rc |= data(mode == EINK_FULL ? fb : prev, FB_SIZE);
	rc |= cmd_b(CMD_DISP_UPDATE_2, mode == EINK_FULL ? UPDATE_FULL : UPDATE_PARTIAL);
	rc |= cmd(CMD_MASTER_ACTIVATE);
	if (rc) {
		LOG_ERR("SPI error %d", rc);
		goto out;
	}

	t0 = k_uptime_get();
	evlog_add(EV_EINK_BEGIN, mode);
	rc = wait_idle(BUSY_TIMEOUT_FULL_MS, expect_ms[mode]);
	evlog_add(EV_EINK_END, mode);
	last_ms = (uint32_t)(k_uptime_get() - t0);
	if (rc == 0) {
		expect_ms[mode] = last_ms;
	}

	if (rc == 0) {
		memcpy(prev, fb, FB_SIZE);
		ram_primed = true;
		count++;
	} else {
		LOG_ERR("refresh timeout");
	}
out:
	k_mutex_unlock(&lock);
	return rc;
}
