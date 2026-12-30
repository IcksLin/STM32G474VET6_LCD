#include "fb_bench.h"
#include "flc4.h"
#include <font_data.h>
#include <string.h>

#ifdef SHOW_APP
#define CACHE show_mem.bench.store
#define pool show_mem.bench.edges
#define unpack show_mem.bench.unpack
#define workspace show_mem.bench.ws
#else
FbMemory fb_mem __attribute__((aligned(8)));
static FbGlyphCache cache;
#define CACHE cache
static fl_edge pool[FB_POOL];
static uint8_t unpack[FB_FONT_SCRATCH_BYTES];
static fl_workspace workspace;
#endif
volatile FbReport g_fontbench;
FbRenderer fb_renderer = {
    .buffers = {&workspace,pool,FB_POOL,unpack,sizeof unpack},
    .cache = &CACHE
};

_Static_assert(sizeof(FbMemory) == 2*FB_PIXELS*sizeof(uint16_t), "benchmark overlay too large");
_Static_assert(FL_SIDE >= 128, "need 128px raster window");
_Static_assert(sizeof(FbReport) == 1760, "SWD layout changed");

/* No malloc in this image. Only mark unused SRAM above the linker's heap
 * reservation, leaving a guard below the active stack. Report a lower bound
 * on peak usage since entering fb_baseline (not reset/startup). */
extern char _end, _Min_Heap_Size, _estack, _sidata, _sdata, _edata;
static uintptr_t low, high;
#define STACK_MARK 0x5A31DB7Cu

static void watermark(void)
{
    g_fontbench.ram_bytes = (uintptr_t)&_estack - SRAM_BASE;
    g_fontbench.static_bytes = (uintptr_t)&_end - SRAM_BASE;
    g_fontbench.heap_reserved_bytes = (uintptr_t)&_Min_Heap_Size;
    g_fontbench.flash_bytes = *(const volatile uint16_t *)FLASHSIZE_BASE * 1024u;
    g_fontbench.flash_used_bytes = (uintptr_t)&_sidata - FLASH_BASE +
                                   ((uintptr_t)&_edata - (uintptr_t)&_sdata);
    low = (uintptr_t)&_end + (uintptr_t)&_Min_Heap_Size;
    uintptr_t sp = __get_MSP();
    high = sp - 256u;
    g_fontbench.stack_high_bytes = (uintptr_t)&_estack - sp;
    for (uintptr_t a=low; a<high; a+=4) *(volatile uint32_t *)a=STACK_MARK;
}

uint32_t fb_ram_permille(void)
{
    uintptr_t a=low;
    while (a<high && *(volatile uint32_t *)a == STACK_MARK) a+=4;
    if (a<high && (uintptr_t)&_estack-a > g_fontbench.stack_high_bytes)
        g_fontbench.stack_high_bytes=(uintptr_t)&_estack-a;
    /* The actual MSP peak replaces the linker's minimum stack reservation.
     * Buffers, pools and cache capacity are already part of .bss. */
    uint32_t used = low - SRAM_BASE + g_fontbench.stack_high_bytes;
    uint32_t size = g_fontbench.ram_bytes;
    return used>=size ? 1000u : (used*1000u+size/2u)/size;
}

#ifndef SHOW_APP
static uint32_t sample(unsigned i)
{
    static const uint16_t fixed[] = u"永一智风舞春江花月夜龙星清泉石上流A8\ufdfd";
    unsigned fixed_n=sizeof(fixed)/sizeof(fixed[0])-1;
    if (i<fixed_n) return fixed[i];
    return fl4_code(&fb_renderer.font,(i-fixed_n)*fb_renderer.font.count/(FB_SAMPLES-fixed_n));
}

static void record(FbMicro *m, unsigned stage, unsigned i, uint32_t elapsed, uint32_t cp)
{
    fb_mem.test.ticks[stage][i]=elapsed;
    if (elapsed>m->max_cycles) {
        m->max_cycles=elapsed;
        m->worst_cp=cp;
    }
}

/* Release the measurement stack frame before the independent CPU replays. */
static __attribute__((noinline)) int measure(unsigned row, unsigned px)
{
    FbMicro *results=fb_mem.test.results;
    memset(results,0,sizeof fb_mem.test.results);
    unsigned side=2*px, size=side*side*sizeof(uint16_t);
    uint16_t *ref=fb_mem.test.ref;
    fl_point origin={(int32_t)(px*FL_ONE/4),(int32_t)(px*5*FL_ONE/4)};
    fl_draw_buffers buffers=fb_renderer.buffers;
    buffers.edges=fb_mem.test.work.draw.pool;
    for (unsigned i=0; i<FB_SAMPLES; i++) {
        uint32_t cp=sample(i);
        g_fontbench.error_cp=cp;
        fl_font single;
        fl_shape shape;
        memset(ref,0x35,size);
        uint32_t start=fb_now();
        int rc=fl4_extract(&fb_renderer.font,cp,unpack,sizeof unpack,&single);
        record(&results[0],0,i,fb_now()-start,cp);
        if (rc) return rc;
        start=fb_now();
        rc=fl_prepare(&single,cp,px,origin,FB_TOL,fb_mem.test.work.edges,2560,&shape);
        record(&results[1],1,i,fb_now()-start,cp);
        if (rc) return rc;
        if (shape.count>results[1].peak_edges) results[1].peak_edges=shape.count;
        start=fb_now();
        rc=fl_raster_rgb565(&shape,&workspace,side,side,ref,side,0xfde0);
        record(&results[2],2,i,fb_now()-start,cp);
        if (rc) return rc;
        /* Edges are dead after the reference pass. Rotate capacity order to
         * avoid always giving the same pool the first draw after extraction. */
        for (unsigned k=0;k<3;k++) {
            unsigned b=(i+k)%3;
            buffers.capacity=128u<<b;
            FbMicro *m=results+3+b;
            fl_draw_info info;
            uint16_t *dst=fb_mem.test.work.draw.pixels;
            memset(dst,0x35,size);
            start=fb_now();
            rc=fl_draw_rgb565(&fb_renderer.font,cp,px,origin,FB_TOL,&buffers,
                              side,side,dst,side,0xfde0,&info);
            record(m,3+b,i,fb_now()-start,cp);
            if (rc) return rc;
            if (info.advance!=shape.advance || memcmp(ref,dst,size)) return FL_OUTPUT;
            ++g_fontbench.checked_draws;
            m->capacity=buffers.capacity;
            m->split+=info.bands>1;
            m->stream_rows+=info.stream_rows;
            m->prepares+=info.prepares;
            if (info.peak_edges>m->peak_edges) m->peak_edges=info.peak_edges;
        }
    }
    results[1].capacity=2560;
    for (unsigned j=0;j<FB_STAGES;j++) {
        uint32_t *a=fb_mem.test.ticks[j];
        for (unsigned i=1;i<FB_SAMPLES;i++) {
            uint32_t v=a[i];
            unsigned k=i;
            while (k && a[k-1]>v) { a[k]=a[k-1]; --k; }
            a[k]=v;
        }
        results[j].stage=j;
        results[j].ppem=px;
        results[j].n=FB_SAMPLES;
        results[j].p50_cycles=a[(FB_SAMPLES-1)/2];
        results[j].p95_cycles=a[(FB_SAMPLES*95-1)/100];
        g_fontbench.micro[row][j]=results[j];
    }
    return 0;
}

#endif

int fb_baseline(void)
{
    __HAL_FLASH_PREFETCH_BUFFER_ENABLE();
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT=0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
    __ISB();
    /* Called once after .bss zeroing. Assign in place: a compound literal
     * makes GCC keep a full temporary report on the stack during self-test. */
    g_fontbench.version=4;
    g_fontbench.size=sizeof(FbReport);
    g_fontbench.cache_capacity_bytes=sizeof CACHE.data;
    g_fontbench.pool_capacity=FB_POOL;
    g_fontbench.hz=SystemCoreClock;
    g_fontbench.status=1;
    g_fontbench.font_bytes=fb_font_size;
    g_fontbench.scratch_bytes=sizeof unpack;
    g_fontbench.workspace_bytes=sizeof workspace;
    g_fontbench.edge_bytes=sizeof(fl_edge);
    g_fontbench.side=FL_SIDE;
    g_fontbench.carry=FL_CARRY;
    g_fontbench.tolerance=FB_TOL;
    watermark();
    g_fontbench.magic=0x46424e31;
    if (!fb_now()) return -10;
    int rc;
#ifndef SHOW_APP
    fl_probe_report probe;
    rc=fl_probe_run_with_workspace(&probe,&fb_mem.probe);
    g_fontbench.self_pass=probe.passed;
    g_fontbench.self_split=probe.split;
    g_fontbench.self_crc=probe.actual;
    g_fontbench.error_cp=probe.codepoint;
    if (rc || probe.passed!=8) return rc ? rc : -11;
#endif
    uint32_t start=fb_now();
    rc=fl4_open(&fb_renderer.font,fb_font_data,fb_font_size);
    g_fontbench.open_cycles=fb_now()-start;
    if (rc) return rc;
    g_fontbench.glyphs=fb_renderer.font.count;
    if (fb_renderer.font.count!=FB_FONT_GLYPHS) return -12;
#ifndef SHOW_APP
    for (unsigned i=0;i<FB_RUNS;i++) {
        rc=measure(i,16u<<i);
        if (rc) return rc;
    }
    g_fontbench.error_cp=0;
    rc=fb_replay();
    if (rc) return rc;
#endif
    fb_ram_permille();
    g_fontbench.boot_stack_bytes=g_fontbench.stack_high_bytes;
    return 0;
}
