#ifndef TAROT_APP_H
#define TAROT_APP_H

void Tarot_Init(void);
void Tarot_Frame(void);
#ifdef SHOW_APP
void Tarot_Tap(void);
void Tarot_Center(void);
#endif

#endif
