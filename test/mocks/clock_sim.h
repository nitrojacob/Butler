#ifndef CLOCK_SIM_H
#define CLOCK_SIM_H

#include <time.h>

void clock_sim_reset(void);
void clock_sim_set(time_t t);
time_t clock_sim_get(void);

#endif /* CLOCK_SIM_H */
