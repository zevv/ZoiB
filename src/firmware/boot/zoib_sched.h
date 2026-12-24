#ifndef ZOIB_SCHED_H
#define ZOIB_SCHED_H

#include "zsched.h"

/* Supplied by the platform (or a host fixture). */
uint64_t zoib_clock_now(void);
zoib_result zoib_sched_enable(void);

zoib_result zoib_sched_arm_at(struct zsched_work *item, uint64_t deadline);
zoib_result zoib_sched_cancel(struct zsched_work *item);
/* One foreground pass after the stock walker; nested calls do nothing. */
void zoib_sched_dispatch(void);
/* Platform wrapper for the outer foreground poll CALL. */
void zoib_sched_poll(void);

#endif
