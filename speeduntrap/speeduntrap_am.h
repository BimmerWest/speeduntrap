#ifndef SPEEDUNTRAP_AM_H
#define SPEEDUNTRAP_AM_H

/* AudioManagement DSI — registerSource 0x16 (WPRing) then focus/audible. */
int su_am_start(void);
int su_am_ready(void);
int su_am_request_focus(void);
void su_am_release_focus(void);

#endif
