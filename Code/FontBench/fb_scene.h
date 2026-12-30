#ifndef FB_SCENE_H
#define FB_SCENE_H

#include "serial_draw.h"

enum {
    FB_WIDTH = 280, FB_ROWS = 80, FB_PIXELS = FB_WIDTH * FB_ROWS,
    FB_SCENES = 5, FB_DURATION_MS = 5000, FB_POOL = 256,
    FB_TOL = FL_ONE / 32, FB_GROUP = 8, FB_RECTS = FB_ROWS / FB_GROUP
};

/* Per-scene dictionary of unscaled FLC2 commands. Out-of-space falls back
 * to the full decoder. This cache is never used for the boot benchmarks. */
typedef struct {
    uint8_t data[10752];
    struct { uint32_t cp; uint16_t offset, bytes; } glyph[48];
    unsigned used, count, scene;
    const uint8_t *source;
} FbGlyphCache;

typedef struct {
    fl_font font;
    fl_draw_buffers buffers;
    void (*service)(void);    /* 画字间隙推进上一帧的 DMA 队列。 */
    FbGlyphCache *cache;
    int upright;              /* 仅用于关闭旋转的对照实验。 */
} FbRenderer;

typedef struct {
    uint16_t x, y, w, h;
    uint32_t offset;
} FbRect;

typedef struct {
    FbRect rect[FB_RECTS];
    uint32_t count, pixels, glyphs, split, replays, prepares;
    uint16_t pool_peak, cache_used;
} FbFrame;

typedef struct { uint16_t first, last; } FbSpan;
typedef struct { FbSpan row[FB_ROWS]; } FbHistory;

typedef struct {
    uint32_t fps10, draw100, dma100, p95100, ram10, cache10, pool10;
} FbHud;

/* 原生 RGB565，三块 280x80 分别用于顶栏、动画和底栏。 */
int fb_header(FbRenderer *r, uint16_t *dst, unsigned scene, const FbHud *hud, int full);
int fb_footer(FbRenderer *r, uint16_t *dst, unsigned scene, const FbHud *hud, int full);
int fb_render(FbRenderer *r, uint16_t *dst, unsigned scene, uint32_t ms, FbFrame *frame);
void fb_pack(uint16_t *dst, FbHistory *history, FbFrame *frame, int invalidate);
#endif
