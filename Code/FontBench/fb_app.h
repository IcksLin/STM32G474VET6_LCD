#ifndef FB_APP_H
#define FB_APP_H
void FontBench_Init(void);
void FontBench_Frame(void);
#ifdef SHOW_APP
void FontBench_Exit(void);
void FontBench_Skip(unsigned step);
#endif
#endif
