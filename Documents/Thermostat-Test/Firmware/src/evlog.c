#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <stdbool.h>
#include "evlog.h"

#define EVLOG_SIZE 256

static struct evlog_entry buf[EVLOG_SIZE];
static atomic_t head;   /* total number of entries ever added */

int64_t evlog_now_us(void)
{
	return k_ticks_to_us_floor64(k_uptime_ticks());
}

void evlog_add(enum evlog_type type, uint32_t arg)
{
	atomic_val_t i = atomic_inc(&head);
	struct evlog_entry *e = &buf[i % EVLOG_SIZE];

	e->t_us = evlog_now_us();
	e->type = type;
	e->arg = arg;
}

void evlog_clear(void)
{
	atomic_set(&head, 0);
}

size_t evlog_count(void)
{
	atomic_val_t n = atomic_get(&head);

	return n > EVLOG_SIZE ? EVLOG_SIZE : (size_t)n;
}

bool evlog_get(size_t idx, struct evlog_entry *out)
{
	atomic_val_t n = atomic_get(&head);
	size_t cnt = evlog_count();

	if (idx >= cnt) {
		return false;
	}
	size_t first = (n > EVLOG_SIZE) ? (size_t)(n % EVLOG_SIZE) : 0;

	*out = buf[(first + idx) % EVLOG_SIZE];
	return true;
}

const char *evlog_type_name(uint8_t type)
{
	switch (type) {
	case EV_PIR_ACTIVE: return "PIR  -> ACTIVE";
	case EV_PIR_IDLE:   return "PIR  -> idle";
	case EV_EINK_BEGIN: return "EINK refresh begin";
	case EV_EINK_END:   return "EINK refresh end";
	case EV_SENS_BEGIN: return "SENS read begin";
	case EV_SENS_END:   return "SENS read end";
	case EV_MARK:       return "MARK";
	default:            return "?";
	}
}
