/*
 * Top Board buttons (SW2 -> USR_BTN_1, SW4 -> USR_BTN_2) read through the TCA9534.
 * The expander INT line (P1.02, active low) wakes us; the input port is read in a
 * work item after a 20 ms debounce. Buttons are active low (pulled up on the Top Board).
 */
#ifndef BUTTONS_H_
#define BUTTONS_H_

#include <stdint.h>

/* Called from the system work queue with the IOX_* bits that were just pressed. */
typedef void (*buttons_cb_t)(uint8_t pressed_mask);

int buttons_init(buttons_cb_t cb);

/* Diagnostics */
uint32_t buttons_int_count(void);   /* INT interrupts received */
int buttons_int_level(void);        /* current logical level of INT (1 = asserted/low) */

#endif
