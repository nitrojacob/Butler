#include "clock_sim.h"
#include <sys/time.h>

static time_t sim_now = 0;

void clock_sim_reset(void)
{
    sim_now = 0;
}

void clock_sim_set(time_t t)
{
    sim_now = t;
}

time_t clock_sim_get(void)
{
    return sim_now;
}

time_t time(time_t *t)
{
    if (t) {
        *t = sim_now;
    }
    return sim_now;
}

int settimeofday(const struct timeval *tv, const struct timezone *tz)
{
    (void)tz;
    if (tv) {
        sim_now = tv->tv_sec;
    }
    return 0;
}
