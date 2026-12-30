/* One foreground producer, one DMA consumer. Only an IRQ timestamp crosses
 * the boundary; no blocking commands and no font code run in an ISR. */
#include "fb_app.h"
#include "fb_bench.h"
#include "lcd_hw.h"
#include "main.h"
#include <string.h>

typedef struct {
    FbFrame frame;
    FbTrace trace;
    uint32_t draw, pack;
} Page;
static Page pages[2];
static FbHistory history;
static volatile uint32_t irq_end;
static struct {
    const uint16_t *src;
    const FbRect *rect;
    unsigned next, count;
    uint32_t start, end, dma, errors;
    int busy, fault;
} tx;

static FbSceneResult total;
static FbPoolStats pool_stats;
static FbHud hud;
static uint32_t pool_mark, cache_used;
static uint32_t epoch, mark, last, draw_mark, dma_mark, frame_mark;
static unsigned page, pending, scene;
static int invalidate;
enum { INTERVALS = 2048 };
#ifdef SHOW_APP
#define intervals fb_mem.intervals
_Static_assert(sizeof intervals == INTERVALS*sizeof(uint16_t), "interval window");
#else
static uint16_t intervals[INTERVALS];   /* in 10 us units */
#endif

static void done(void) { irq_end=fb_now(); }

static void fail(int rc)
{
    g_fontbench.error=(uint32_t)rc;
    ++g_fontbench.errors;
    g_fontbench.dma_errors=LCD_HW_ErrorCount();
    g_fontbench.status=3;
    Error_Handler();
}

static void service(void)
{
    if (tx.fault) return;
    if (tx.busy) {
        if (LCD_HW_IsBusy()) {
            if (fb_now()-tx.start > SystemCoreClock/10u) {
                LCD_HW_Abort();
                tx.fault=-21;
            }
            return;
        }
        if (LCD_HW_ErrorCount()!=tx.errors) { tx.fault=-22; return; }
        tx.end=irq_end;
        tx.dma+=tx.end-tx.start;
        tx.busy=0;
    }
    if (tx.next<tx.count) {
        const FbRect *p=tx.rect+tx.next++;
        tx.start=fb_now();
        if (LCD_HW_WriteLandscapeRGB565(p->x,p->y,p->w,p->h,tx.src+p->offset)) {
            tx.fault=-23;
            return;
        }
        tx.busy=1;
    }
}

static void submit(const uint16_t *src, const FbRect *rect, unsigned n)
{
    tx.src=src; tx.rect=rect; tx.count=n; tx.next=0;
    tx.dma=0; tx.errors=LCD_HW_ErrorCount();
    tx.busy=tx.fault=0;
    service();
}

static int drain(void)
{
    while (!tx.fault && (tx.busy || tx.next<tx.count)) service();
    return tx.fault;
}

/* Compact only the changed part of the dashboard. The header/footer pixels
 * are disposable once rendered, unlike a page still owned by DMA. */
static void panel(uint16_t *dst, unsigned y, unsigned x0, unsigned y0, unsigned w, unsigned h)
{
    if (w!=FB_WIDTH || y0)
        for (unsigned j=0;j<h;j++)
            memmove(dst+j*w,dst+(y0+j)*FB_WIDTH+x0,w*sizeof(*dst));
    const FbRect p={x0,y+y0,w,h,0};
    submit(dst,&p,1);
    if (drain()) fail(tx.fault);
}

static void dashboard(int full)
{
    uint32_t t=fb_now();
    uint32_t ram=fb_ram_permille();
    int update_ram=full || ram!=hud.ram10;
    hud.ram10=ram;
    uint16_t *dst=fb_mem.page[page^1u];
    int rc=fb_header(&fb_renderer,dst,scene,&hud,full);
    if (rc) fail(rc);
    if (full) panel(dst,0,0,0,FB_WIDTH,FB_ROWS);
    else panel(dst,0,149,9,86,28);
    rc=fb_footer(&fb_renderer,dst,scene,&hud,update_ram);
    if (rc) fail(rc);
    /* A steady watermark requires no extra glyphs or pixel transfers. */
    if (update_ram) panel(dst,2*FB_ROWS,0,0,FB_WIDTH,FB_ROWS);
    else {
        /* Compact top to bottom. The second source is still intact. */
        panel(dst,2*FB_ROWS,14,17,252,18);
        panel(dst,2*FB_ROWS,14,51,252,25);
    }
    total.hud_cycles+=fb_now()-t;
}

#ifndef SHOW_APP
static uint32_t wire_test(unsigned div)
{
    if (LCD_HW_SetLandscapeDiv(div)) fail(-25);
    static const FbRect rects[]={{0,0,280,80,0},{0,80,280,80,0},{0,160,280,80,0}};
    /* Same pre-filled dark page for all 3 strips. Prime MADCTL and baud rate
     * outside the interval; include RAMWR, window setup and DMA completion. */
    submit(fb_mem.page[0],rects,3);
    if (drain()) fail(tx.fault);
    uint32_t t=fb_now();
    for (unsigned i=0;i<FB_WIRE_REPS;i++) {
        submit(fb_mem.page[0],rects,3);
        if (drain()) fail(tx.fault);
    }
    return tx.end-t;
}

#endif

/* Exact nearest rank on the recorded intervals, quantized to 10 us. */
static uint32_t quantile(unsigned first, unsigned count, unsigned pct)
{
    unsigned n=count>INTERVALS ? INTERVALS : count;
    if (!n) return 0;
    unsigned lo=0, hi=65535, rank=(n*pct+99)/100;
    while (lo<hi) {
        unsigned mid=(lo+hi)/2, below=0;
        for (unsigned i=0;i<n;i++) below+=intervals[(first+i)%INTERVALS]<=mid;
        if (below>=rank) hi=mid;
        else lo=mid+1;
    }
    return lo*10;
}

static void begin_scene(void)
{
    hud=(FbHud){0};
    invalidate=1;
    dashboard(1);
    total=(FbSceneResult){.scene=scene};
    pool_stats=(FbPoolStats){.pool_min=FB_POOL};
    pool_mark=cache_used=0;
    frame_mark=draw_mark=dma_mark=0;
    mark=last=epoch=fb_now();
    g_fontbench.scene=scene;
    g_fontbench.fps10=0;
}

static void finish_scene(void)
{
    unsigned first=total.frames>INTERVALS ? total.frames-INTERVALS : 0;
    total.p50_us=quantile(first,total.frames,50);
    total.p95_us=quantile(first,total.frames,95);
    g_fontbench.scenes[scene]=total;
    g_fontbench.cache_used_bytes[scene]=cache_used;
    g_fontbench.pool[scene]=pool_stats;
    __DMB();
    g_fontbench.completed_mask |= 1u<<scene;
    scene=(scene+1)%FB_SCENES;
    begin_scene();
}

static void update_hud(void)
{
    unsigned n=total.frames-frame_mark;
    uint32_t dt=last-mark;
    if (dt<SystemCoreClock || !n) return;
    hud.fps10=(uint32_t)(((uint64_t)n*SystemCoreClock*10+dt/2)/dt);
    hud.draw100=(total.draw_cycles-draw_mark)/n/(SystemCoreClock/100000u);
    hud.dma100=(total.dma_cycles-dma_mark)/n/(SystemCoreClock/100000u);
    hud.p95100=quantile(frame_mark,n,95)/10;
    const uint32_t capacity=sizeof fb_renderer.cache->data;
    hud.cache10=(cache_used*1000u+capacity/2)/capacity;
    /* Glyphs share a single edge pool. Average the maximum used by any
     * glyph in each completed frame, never the sum of all its glyphs. */
    hud.pool10=((pool_stats.pool_sum-pool_mark)*1000u+n*FB_POOL/2)/(n*FB_POOL);
    pool_mark=pool_stats.pool_sum;
    g_fontbench.fps10=hud.fps10;
    mark=last;
    frame_mark=total.frames;
    draw_mark=total.draw_cycles;
    dma_mark=total.dma_cycles;
    dashboard(0);
}

static void retire(void)
{
    uint32_t t=fb_now();
    int rc=drain();
    total.wait_cycles+=fb_now()-t;
    if (rc) {
        /* Never count a failed window as a frame. Invalidate both the previous
         * ink bounds and the speculative page before retrying at /8. */
        g_fontbench.dma_errors=LCD_HW_ErrorCount();
        g_fontbench.error=(uint32_t)rc;
        if (++g_fontbench.errors>=3 || LCD_HW_Abort() || LCD_HW_SetLandscapeDiv(8)) fail(rc);
        g_fontbench.spi_hz=HAL_RCC_GetPCLK2Freq()/8u;
        invalidate=1;
        tx.busy=tx.fault=0;
        tx.count=tx.next=0;
        pending=0;
        return;
    }
    const Page *p=&pages[page^1u];
    uint32_t dt=tx.end-last;
    last=tx.end;
    uint32_t us=dt/(SystemCoreClock/1000000u);
    if (us>total.max_us) total.max_us=us;
    intervals[total.frames%INTERVALS]=us>655350 ? 65535 : (us+5)/10;
    total.frames++;
    total.elapsed_cycles=last-epoch;
    total.draw_cycles+=p->draw;
    total.pack_cycles+=p->pack;
    total.dma_cycles+=tx.dma;
    total.windows+=p->frame.count;
    total.pixels+=p->frame.pixels;
    total.glyphs+=p->frame.glyphs;
    uint32_t peak=p->frame.pool_peak;
    if (peak<pool_stats.pool_min) pool_stats.pool_min=peak;
    if (peak>pool_stats.pool_max) pool_stats.pool_max=peak;
    pool_stats.pool_sum+=peak;
    cache_used=p->frame.cache_used;
    total.split+=p->frame.split;
    total.stream_rows+=p->frame.replays;
    total.prepares+=p->frame.prepares;
    fb_accumulate(&total.trace,&p->trace);
    ++g_fontbench.frames;
    pending=0;
}

#ifdef SHOW_APP
void FontBench_Exit(void)
{
    if (pending) retire();
    LCD_HW_SetTxCompleteCallback(NULL);
    fb_renderer.service=NULL;
}

void FontBench_Skip(unsigned step)
{
    if (pending) retire();
    scene=(scene+step)%FB_SCENES;
    begin_scene();
}
#endif

void FontBench_Init(void)
{
#ifdef SHOW_APP
    page=pending=scene=0;
    memset(&tx,0,sizeof tx);
    memset(&history,0,sizeof history);
    memset(fb_renderer.cache,0,sizeof *fb_renderer.cache);
    LCD_HW_SetTxCompleteCallback(done);
    g_fontbench.spi_hz=HAL_RCC_GetPCLK2Freq()/4u;
#else
    int rc=fb_baseline();
    if (rc) fail(rc);
    if (LCD_HW_Init()) fail(-20);
    LCD_HW_SetTxCompleteCallback(done);
    for (unsigned i=0;i<FB_PIXELS;i++) fb_mem.page[0][i]=0x0883;
    g_fontbench.wire_frames=FB_WIRE_REPS;
    g_fontbench.wire8_cycles=wire_test(8);
#if LCD_HW_SPI_DIV4
    g_fontbench.wire4_cycles=wire_test(4);
    g_fontbench.spi_hz=HAL_RCC_GetPCLK2Freq()/4u;
#else
    g_fontbench.spi_hz=HAL_RCC_GetPCLK2Freq()/8u;
#endif
#endif
    fb_renderer.service=service;
    begin_scene();
    g_fontbench.status=2;
}

void FontBench_Frame(void)
{
    Page *p=&pages[page];
    uint16_t *dst=fb_mem.page[page];
    fb_trace=(FbTrace){0};
    uint32_t start=fb_now();
    uint32_t ms=(start-epoch)/(SystemCoreClock/1000u);
    int rc=fb_render(&fb_renderer,dst,scene,ms,&p->frame);
    if (rc) fail(rc);
    uint32_t drawn=fb_now();
    p->draw=drawn-start;
    p->trace=fb_trace;
    fb_pack(dst,&history,&p->frame,invalidate);
    p->pack=fb_now()-drawn;
    if (pending) {
        retire();
        if (invalidate) return;
    }
    if (total.elapsed_cycles>=SystemCoreClock*(FB_DURATION_MS/1000u)) {
        finish_scene();
        return;
    }
    update_hud();
    if (!p->frame.count) return;
    for (unsigned i=0;i<p->frame.count;i++) p->frame.rect[i].y+=FB_ROWS;
    submit(dst,p->frame.rect,p->frame.count);
    invalidate=0;
    pending=1;
    page^=1u;
}
