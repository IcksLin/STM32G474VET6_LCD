/* Host only. One row per (size, angle, code point). Uses the real FLC4, Q12
 * subdivision and adaptive 256-edge planner. Fixed 8-row strips are a model. */
#include "fb_scene.h"
#include "flc4.h"
#include "font_data.h"
#include "serial_row.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { CAP = 4096, WIDTH = 128, STRIP = 8 };
_Static_assert(FB_POOL == 256 && FB_ROWS % STRIP == 0, "check pool/strip assumptions");
static fl_workspace ws;
static fl_edge full[CAP], pool[FB_POOL];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];
static uint16_t ref[FB_ROWS * WIDTH], dst[FB_ROWS * WIDTH];
static fl_draw_buffers buffers = {&ws, pool, FB_POOL, NULL, 0};
static const struct {
    const char *degrees;
    fl_rotation r;  /* nearest Q15 cos and sin for the stated angle */
} angles[] = {
    {"0", {32768,0}}, {"1", {32763,572}}, {"5", {32643,2856}},
    {"11.25", {32138,6393}}, {"30", {28378,16384}},
    {"45", {23170,23170}}, {"90", {0,32768}}
};

static int fits(int32_t v) { return v >= INT16_MIN && v <= INT16_MAX; }
static int32_t min2(int32_t x, int32_t y) { return x<y ? x : y; }
static int32_t max2(int32_t x, int32_t y) { return x>y ? x : y; }

/* Test all four endpoint coordinates; one count per edge, even if more than
 * one coordinate is out of range. 20-bit is biased, 21/22-bit are signed. */
static void check_range(unsigned bad[3], int32_t xl, int32_t xh, int32_t yl, int32_t yh)
{
    int32_t first=min2(xl,yl), last=max2(xh,yh);
    bad[0] += first < -64*FL_ONE || last >= 192*FL_ONE;
    bad[1] += first < -256*FL_ONE || last >= 256*FL_ONE;
    bad[2] += first < -512*FL_ONE || last >= 512*FL_ONE;
}

static int sample(const fl_font *glyph, uint32_t cp, int px, unsigned index)
{
    const fl_rotation *r = &angles[index].r;
    int32_t c = r->cos_q15, s = r->sin_q15;
    /* Keep the optical center fixed as in fb_scene.c. No x clipping in prepare. */
    int bx = -px*2048, by = px*1556;
    fl_point pen = {
        WIDTH*FL_ONE/2 + (int32_t)(((int64_t)c*bx - (int64_t)s*by) / 32768),
        FB_ROWS*FL_ONE/2 + (int32_t)(((int64_t)s*bx + (int64_t)c*by) / 32768)
    };
    fl_shape shape;
    int rc = fl_prepare_rotated(glyph, cp, px, pen, FB_TOL, 0, 0, full, CAP,
                                &shape, index ? r : NULL);
    if (rc) return rc;
    unsigned dx16=0, dy16=0, both=0, vertical=0, visible=0;
    unsigned bad[3]={0}, strip_bad[3]={0};
    unsigned bad_delta19=0, bad_delta20=0;
    int32_t xmin=INT32_MAX, xmax=INT32_MIN, ymin=INT32_MAX, ymax=INT32_MIN;
    unsigned demand[FB_ROWS/STRIP] = {0};
    for (unsigned i=0; i<shape.count; ++i) {
        const fl_edge *e = full + i;
        int32_t dx=e->b.x-e->a.x, dy=e->b.y-e->a.y;
        if (!dy) return FL_FORMAT;
        vertical += dx==0;
        dx16 += fits(dx);
        dy16 += fits(dy);
        both += fits(dx) && fits(dy);
        /* 96-bit candidate: Q12 start (23+23), signed Q12 deltas (19+19),
         * and a 12-bit chain index. Preserve the original edge direction. */
        bad_delta19 += e->a.x < -1024*FL_ONE || e->a.x >= 1024*FL_ONE ||
                       e->a.y < -1024*FL_ONE || e->a.y >= 1024*FL_ONE ||
                       dx < -64*FL_ONE || dx >= 64*FL_ONE ||
                       dy < -64*FL_ONE || dy >= 64*FL_ONE;
        bad_delta20 += e->a.x < -128*FL_ONE || e->a.x >= 896*FL_ONE ||
                       e->a.y < -128*FL_ONE || e->a.y >= 896*FL_ONE ||
                       dx < -128*FL_ONE || dx >= 128*FL_ONE ||
                       dy < -128*FL_ONE || dy >= 128*FL_ONE;
        /* Same open overlap condition as outline.c line(). Edges spanning a
         * strip boundary consume a slot in each intersected strip. */
        int32_t lo = dy>0 ? e->a.y : e->b.y;
        int32_t hi = dy>0 ? e->b.y : e->a.y;
        int32_t xl = min2(e->a.x,e->b.x), xh = max2(e->a.x,e->b.x);
        check_range(bad,xl,xh,lo,hi);
        xmin=min2(xmin,xl); xmax=max2(xmax,xh);
        ymin=min2(ymin,lo); ymax=max2(ymax,hi);
        if (hi<=0 || lo>=FB_ROWS*FL_ONE) continue;
        ++visible;
        int first=max2(lo,0)/(STRIP*FL_ONE);
        int last=(min2(hi,FB_ROWS*FL_ONE)-1)/(STRIP*FL_ONE);
        for (int j=first; j<=last; ++j) {
            ++demand[j];
            /* line() translates y without cutting the original endpoints. */
            int32_t top=j*STRIP*FL_ONE;
            check_range(strip_bad,xl,xh,lo-top,hi-top);
        }
    }
    unsigned peak=0, total=0, over=0;
    for (unsigned j=0; j<FB_ROWS/STRIP; ++j) {
        if (peak<demand[j]) peak=demand[j];
        total+=demand[j];
        over+=demand[j]>FB_POOL;
    }
    fl_draw_info info;
    if (shape.count>FB_POOL) memset(dst,0x35,sizeof(dst));
    rc=fl_draw_transformed_rgb565(glyph,cp,px,pen,FB_TOL,&buffers,WIDTH,FB_ROWS,dst,
                                   WIDTH,0xfde0,&info,c,s);
    if (rc) return rc;
    if (info.peak_edges>FB_POOL || info.advance!=shape.advance ||
        (shape.count<=FB_POOL && (info.peak_edges!=shape.count || info.prepares!=1)))
        return FL_OUTPUT;
    if (shape.count>FB_POOL) {
        /* Verify that the fixed-strip model reproduces the real band filter,
         * then compare the adaptive output against unrestricted rasterization. */
        for (unsigned j=0; j<FB_ROWS/STRIP; ++j) {
            fl_shape band;
            rc=fl_prepare_rotated(glyph,cp,px,pen,FB_TOL,j*STRIP,STRIP,pool,FB_POOL,
                                  &band,index ? r : NULL);
            if (demand[j]>FB_POOL ? rc!=FL_CAPACITY : (rc || band.count!=demand[j]))
                return FL_OUTPUT;
        }
        memset(ref,0x35,sizeof(ref));
        rc=fl_raster_rgb565(&shape,&ws,WIDTH,FB_ROWS,ref,WIDTH,0xfde0);
        if (rc) return rc;
        if (memcmp(ref,dst,sizeof(ref))) return FL_OUTPUT;
    }
    printf("%d,%s,%" PRId32 ",%" PRId32 ",U+%04" PRIX32 ",%" PRIu32
           ",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%" PRIu32
           ",%u,%u,%u,%u,%u,%u,%u,%u,%" PRId32 ",%" PRId32 ",%" PRId32 ",%" PRId32 "\n",
           px,angles[index].degrees,c,s,cp,shape.segments,shape.count,
           shape.segments-shape.count,vertical,dx16,dy16,both,visible,peak,total,over,
           info.peak_edges,info.bands,info.stream_rows,info.prepares,bad[0],bad[1],bad[2],
           strip_bad[0],strip_bad[1],strip_bad[2],bad_delta19,bad_delta20,
           shape.count?xmin:0,shape.count?xmax:0,shape.count?ymin:0,shape.count?ymax:0);
    return FL_OK;
}

int main(void)
{
    fl_font font;
    if (fl4_open(&font,fb_font_data,fb_font_size) || font.count!=FB_FONT_GLYPHS) return 1;
    puts("ppem,angle,cos_q15,sin_q15,cp,segments,edges,horizontal,vertical,dx16,dy16,"
         "both16,visible,strip8_peak,strip8_sum,strip8_over256,actual_peak,bands,stream_rows,prepares,"
         "bad20,bad21,bad22,strip8_bad20,strip8_bad21,strip8_bad22,"
         "bad_delta19,bad_delta20,x_min_q12,x_max_q12,y_min_q12,y_max_q12");
    for (int px=16; px<=64; px*=2) {
        for (unsigned k=0; k<sizeof(angles)/sizeof(*angles); ++k) {
            for (unsigned i=0; i<font.count; ++i) {
                uint32_t cp=fl4_code(&font,i);
                fl_font single;
                int rc=fl4_extract(&font,cp,scratch,sizeof(scratch),&single);
                if (!rc) rc=sample(&single,cp,px,k);
                if (rc) {
                    fprintf(stderr,"U+%04" PRIX32 " ppem=%d angle=%s rc=%d\n",
                            cp,px,angles[k].degrees,rc);
                    return 1;
                }
            }
        }
    }
    return ferror(stdout) ? 1 : 0;
}
