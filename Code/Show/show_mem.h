#ifndef SHOW_MEM_H
#define SHOW_MEM_H
#include "fb_scene.h"
#include "tarot_scene.h"
#include "font_data.h"

enum { MV_ROWS=8, MV_CHAPTERS=6, MV_PERIOD=8000 };

/* Only switch owners after the LCD has returned the last DMA buffer. */
typedef union {
    struct {
        uint16_t page[2][FB_PIXELS];
        FbGlyphCache store;
        uint16_t intervals[2048];
        fl_workspace ws;
        fl_edge edges[FB_POOL];
        uint8_t unpack[FB_FONT_SCRATCH_BYTES];
    } bench;
    struct {
        uint16_t face[144*216];
        uint16_t strips[2][TAROT_STRIP*TAROT_W];
        uint16_t status[96*20], back[256], aura[256];
        fl_workspace ws;
        fl_edge edges[80];
        uint8_t unpack[160];
    } tarot;
    struct {
        uint16_t half[2][140*120];
        uint64_t work[42000/8];
        uint16_t strips[2][MV_ROWS*280];
    } mv;
} ShowMem;
extern ShowMem show_mem;
#endif
