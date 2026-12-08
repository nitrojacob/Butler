#ifndef __TMU_H__
#define __TMU_H__

#include <time.h>

void tmu_set(const char* buffer, int length);

void tmu_updateRTC(void);

void tmu_processRTC(const struct tm *lnow);

/* @return 1 if RTC present; 0 otherwise */
int tmu_init(void);

#endif /*__TMU_H__*/
