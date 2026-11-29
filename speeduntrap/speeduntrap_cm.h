#ifndef SPEEDUNTRAP_CM_H
#define SPEEDUNTRAP_CM_H

#include <stdint.h>

/* ConnectionMaster.DMMNBTConnectionMaster — OEM HighSync, not foreign 0x53. */
int su_cm_start(void);
int su_cm_ready(void);
int su_cm_build(uint16_t conn);
void su_cm_remove(void);

#endif
