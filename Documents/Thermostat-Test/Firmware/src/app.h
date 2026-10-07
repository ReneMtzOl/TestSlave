#ifndef APP_H_
#define APP_H_

#include <stdbool.h>

/* When true the periodic dashboard loop in main.c does nothing, so that the
 * `chirp` test commands own the panel / I2C bus / PIR. */
extern volatile bool app_paused;

/* Request the button-style burst (delay, then N measure+refresh cycles). */
void app_trigger_burst(void);

#endif
