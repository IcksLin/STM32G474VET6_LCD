/* Link-time probes for the three non-nested calls in serial_draw.c. No branch
 * or timer read per point, edge, scanline or pixel. No HAL dependency in FontLab. */
#include "fb_bench.h"
#include "flc4.h"
#include "serial_row.h"
#include <string.h>

FbTrace fb_trace;

extern __typeof__(fl4_extract) __real_fl4_extract;
extern __typeof__(fl_prepare_window) __real_fl_prepare_window;
extern __typeof__(fl_raster_rgb565) __real_fl_raster_rgb565;

int __wrap_fl4_extract(const fl_font *font, uint32_t cp, uint8_t *dst,
                       size_t capacity, fl_font *single)
{
    uint32_t t=fb_now();
    int rc=__real_fl4_extract(font,cp,dst,capacity,single);
    fb_trace.extract_cycles+=fb_now()-t;
    fb_trace.extracts++;
    return rc;
}

int __wrap_fl_prepare_window(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                             uint16_t tolerance, uint16_t top, uint16_t rows, uint16_t width,
                             fl_edge *storage, uint16_t capacity, fl_shape *shape, const fl_rotation *rotation)
{
    uint32_t t=fb_now();
    int rc=__real_fl_prepare_window(font,cp,ppem,origin,tolerance,top,rows,width,storage,
                                   capacity,shape,rotation);
    fb_trace.prepare_cycles+=fb_now()-t;
    if (!rc) {
        fb_trace.edges+=shape->count;
        fb_trace.segments+=shape->segments;
    }
    return rc;
}

int __wrap_fl_raster_rgb565(const fl_shape *shape, fl_workspace *ws, uint16_t width,
                            uint16_t height, uint16_t *dst, uint32_t stride, uint16_t color)
{
    uint32_t t=fb_now();
    int rc=__real_fl_raster_rgb565(shape,ws,width,height,dst,stride,color);
    fb_trace.raster_cycles+=fb_now()-t;
    return rc;
}

void fb_accumulate(FbTrace *total, const FbTrace *part)
{
    total->extract_cycles+=part->extract_cycles;
    total->prepare_cycles+=part->prepare_cycles;
    total->raster_cycles+=part->raster_cycles;
    total->extracts+=part->extracts;
    total->edges+=part->edges;
    total->segments+=part->segments;
}

/* Same timestamps, same glyphs, same 280x80 region. CPU-only, before LCD init.
 * The timed region excludes memcmp. Caching changes no pixel. The last pass
 * changes the outline geometry intentionally to quantify the effect of tilt. */
int fb_replay(void)
{
    enum { SAMPLES=16 };
    FbRenderer r=fb_renderer;
    for (unsigned i=0;i<5;i++) {
        unsigned scene=i<2 ? 2 : 4;
        FbReplay replay={.scene=scene};
        r.cache=(i==0 || i==2) ? NULL : fb_renderer.cache;
        r.upright=i==4;
        if (r.cache) r.cache->source=NULL;
        fb_trace=(FbTrace){0};
        for (unsigned k=0;k<SAMPLES;k++) {
            unsigned ms=(2*k+1)*FB_DURATION_MS/(2*SAMPLES);
            FbFrame frame;
            uint32_t start=fb_now();
            int rc=fb_render(&r,fb_mem.page[0],scene,ms,&frame);
            replay.draw_cycles+=fb_now()-start;
            if (rc) return rc;
            replay.frames++;
            replay.glyphs+=frame.glyphs;
            if (i==1 || i==3) {
                FbTrace saved=fb_trace;
                FbRenderer cold=r;
                cold.cache=NULL;
                rc=fb_render(&cold,fb_mem.page[1],scene,ms,&frame);
                fb_trace=saved;
                if (rc) return rc;
                if (memcmp(fb_mem.page[0],fb_mem.page[1],sizeof fb_mem.page[0])) return FL_OUTPUT;
            }
        }
        replay.trace=fb_trace;
        g_fontbench.replay[i]=replay;
    }
    fb_renderer.cache->source=NULL;
    return 0;
}
