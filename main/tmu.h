#ifndef __TMU_H__
#define __TMU_H__

#include <time.h>

void tmuRemote_init(void);

void tmu_set(const char* buffer, int length);

void tmu_updateRTC(void);

void tmu_processRTC(const struct tm *lnow);

void tmu_init(void);

#endif /*__TMU_H__*/
