/*
 * Observe-only CCS / ZBE input for speeduntrap.
 * Copies E5.01 C10/C20 STATUS; HMI keeps the FBlock.
 */

#ifndef SPEEDUNTRAP_INPUT_H
#define SPEEDUNTRAP_INPUT_H

#include "speeduntrap_ccs.h"

int su_input_start(void);
int su_input_pop(CcsEvent *ev);
/* NAV HighSync 0x33 via DSI ConnectionMaster, MOST 0x53 only as fallback. */
int su_input_speech_hold(void);
void su_input_speech_pump(void);   /* 60 ms DSI keep-alive on HighSync 0x36 */
void su_input_speech_release(void);
extern volatile int g_zbe_pending;

#endif
