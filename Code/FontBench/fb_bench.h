#ifndef FB_BENCH_H
#define FB_BENCH_H
#include "fb_scene.h"
#include "probe.h"
#include "stm32g4xx.h"

enum { FB_SAMPLES = 96, FB_STAGES = 6, FB_RUNS = 3, FB_WIRE_REPS = 4 };

/* SWD ABI v4, little endian uint32_t throughout. All *_cycles count DWT ticks.
 * Micro rows: 16/32/64 px, then extract, prepare, raster, draw128/256/512.
 * draw includes extraction, tessellation, raster and RGB565 source-over. */
typedef struct {
    uint32_t ppem, stage, capacity, n, p50_cycles, p95_cycles, max_cycles, worst_cp;
    uint32_t split, stream_rows, prepares, peak_edges;
} FbMicro;

typedef struct {
    uint32_t extract_cycles, prepare_cycles, raster_cycles, extracts, edges, segments;
} FbTrace;

typedef struct {
    uint32_t scene, frames, glyphs, draw_cycles;
    FbTrace trace;
} FbReplay;

typedef struct {
    uint32_t scene, frames, elapsed_cycles, draw_cycles, pack_cycles, dma_cycles;
    uint32_t wait_cycles, pixels, windows, glyphs, split, stream_rows, prepares;
    uint32_t p50_us, p95_us, max_us, hud_cycles;
    FbTrace trace;
} FbSceneResult;

typedef struct {
    uint32_t pool_min, pool_max, pool_sum;    /* one sample per transmitted frame */
} FbPoolStats;

typedef struct {
    uint32_t magic, version, size, hz;          /* 0x46424e31, 4, sizeof, core clock */
    uint32_t status, error, error_cp, errors;   /* 1 startup, 2 live, 3 failed */
    uint32_t font_bytes, glyphs, scratch_bytes, workspace_bytes, edge_bytes, side, carry, tolerance;
    uint32_t self_pass, self_split, self_crc, open_cycles, checked_draws;
    uint32_t wire_frames, wire8_cycles, wire4_cycles, spi_hz; /* totals, 280x240 */
    uint32_t frames, scene, fps10, dma_errors, stack_high_bytes, completed_mask;
    FbMicro micro[FB_RUNS][FB_STAGES];
    FbSceneResult scenes[FB_SCENES];          /* last complete 5s for each scene */
    FbReplay replay[5];
    uint32_t ram_bytes, static_bytes, heap_reserved_bytes, flash_bytes, flash_used_bytes;
    uint32_t cache_used_bytes[FB_SCENES];     /* payload already counted in static_bytes */
    uint32_t boot_stack_bytes, cache_capacity_bytes, pool_capacity;
    FbPoolStats pool[FB_SCENES];
} FbReport;
extern FbTrace fb_trace;
void fb_accumulate(FbTrace *total, const FbTrace *part);
int fb_replay(void);
extern volatile FbReport g_fontbench;
extern FbRenderer fb_renderer;

/* Self-test, microbenchmarks and animation run in sequence. The active member
 * changes only after the previous stage has stopped using its buffers. */
typedef union {
    fl_probe_workspace probe;
    uint16_t page[2][FB_PIXELS];
    struct {
        uint16_t ref[128*128];
        union {
            fl_edge edges[2560];
            struct {
                uint16_t pixels[128*128];
                fl_edge pool[512];
            } draw;
        } work;
        uint32_t ticks[FB_STAGES][FB_SAMPLES];
        FbMicro results[FB_STAGES]; /* spare space in the DMA page overlay */
    } test;
} FbMemory;
#ifdef SHOW_APP
#include "show_mem.h"
#define fb_mem show_mem.bench
#else
extern FbMemory fb_mem;
#endif
static inline uint32_t fb_now(void) { return DWT->CYCCNT; }
int fb_baseline(void);
uint32_t fb_ram_permille(void);
#endif
