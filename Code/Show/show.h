#ifndef SHOW_H
#define SHOW_H
#include <stdint.h>

typedef enum { HOME, MOVIE, TAROT, BENCH } ShowMode;
typedef enum { IDLE, NEXT, PREV, ENTER, BACK, HOLD } Action;
enum { ITEMS=3 };
typedef struct { ShowMode mode; unsigned cursor; } Navigation;
typedef struct { uint32_t changed, start; unsigned raw, stable, held; } ShowKey;
typedef struct { ShowMode id; const char *title; uint16_t accent; } MenuItem;
extern const MenuItem menu[ITEMS];
Action Key_Update(ShowKey *key, unsigned down, uint32_t ms, Action tap, int single);
Action Navigate(Navigation *nav, Action action);
void Show_Init(void);
void Show_Frame(void);
void Show_Poll(void);
#endif
