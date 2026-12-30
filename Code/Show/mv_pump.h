#ifndef MV_PUMP_H
#define MV_PUMP_H
/* Cooperative, foreground only. No display dependency for standalone renders. */
#ifdef MV_LCD
void mv_pump(void);
#else
static inline void mv_pump(void) {}
#endif
#endif
