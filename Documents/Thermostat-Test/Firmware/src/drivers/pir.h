/*
 * PIR motion sensor (Panasonic PaPIRs EKMB, digital output) on the Sensors Board.
 * Wired through J9.8 -> PIR_OUT -> BM15E P0.01. The board has a 100k/200k
 * divider (R19/R20) between the sensor output and the MCU.
 */
#ifndef PIR_H_
#define PIR_H_

#include <stdbool.h>
#include <stdint.h>

typedef void (*pir_cb_t)(bool active, int64_t t_ms);

int  pir_init(void);
void pir_set_callback(pir_cb_t cb);

bool pir_is_active(void);          /* logical state (polarity applied) */
int  pir_raw_level(void);          /* raw pin level 0/1 */
bool pir_is_warm(void);            /* stabilisation time elapsed */
int  pir_warmup_remaining_s(void);
uint32_t pir_edge_count(void);
uint32_t pir_active_count(void);   /* number of idle->active transitions */
int64_t pir_last_active_ms(void);  /* uptime of last ACTIVE edge, -1 if never */
void pir_set_enabled(bool en);     /* gate the interrupt (for A/B tests) */

#endif
