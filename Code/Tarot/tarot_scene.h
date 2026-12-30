#ifndef TAROT_SCENE_H
#define TAROT_SCENE_H

#include <stdint.h>

enum { TAROT_W=280, TAROT_H=240, TAROT_CARDS=8, TAROT_STRIP=16 };

/* One instance. Build a frame from one pose snapshot, then draw strips in
 * any order; DMA can transmit the previous strip while the next is built. */
int TarotScene_Init(void);
void TarotScene_Reveal(uint32_t now);
void TarotScene_Deal(uint32_t now, unsigned next);
int TarotScene_Begin(uint32_t now, float x, float y, int connected, int ready);
void TarotScene_Strip(uint16_t *pixels, int top, int lines);
unsigned TarotScene_Card(void);
int TarotScene_Busy(void);
#endif
