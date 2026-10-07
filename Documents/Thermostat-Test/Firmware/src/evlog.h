/*
 * Tiny lock-free-ish event log with microsecond timestamps.
 * Used to correlate PIR edges with e-ink refresh windows and sensor reads
 * (the "audible chirp" investigation).
 */
#ifndef EVLOG_H_
#define EVLOG_H_

#include <stdint.h>
#include <stddef.h>

enum evlog_type {
	EV_PIR_ACTIVE,
	EV_PIR_IDLE,
	EV_EINK_BEGIN,     /* refresh command issued (BUSY goes high) */
	EV_EINK_END,       /* BUSY released */
	EV_SENS_BEGIN,
	EV_SENS_END,
	EV_MARK,           /* user marker */
};

struct evlog_entry {
	int64_t t_us;
	uint8_t type;
	uint32_t arg;
};

void evlog_add(enum evlog_type type, uint32_t arg);   /* ISR safe */
void evlog_clear(void);
size_t evlog_count(void);
bool evlog_get(size_t idx, struct evlog_entry *out);
const char *evlog_type_name(uint8_t type);
int64_t evlog_now_us(void);

#endif
