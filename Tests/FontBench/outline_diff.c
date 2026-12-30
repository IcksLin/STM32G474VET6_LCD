/* Linked with two outline.c objects by outline_diff.py. Compare directed Q12
 * endpoints in emission order, including points outside the visible window. */
#include "edge_storage.h"
#include "fb_scene.h"
#include "flc4.h"
#include "font_data.h"
#include "serial_row.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

extern __typeof__(fl_prepare) before_fl_prepare;
extern __typeof__(fl_prepare_band) before_fl_prepare_band;
extern __typeof__(fl_prepare_rotated) before_fl_prepare_rotated;
extern __typeof__(fl_walk_row) before_fl_walk_row;

#define LEN(a) (sizeof(a) / sizeof(*(a)))
enum { MAX_EDGES = 4095, P = FL_ONE, LIMIT = 1 << 27 };
static const fl_rotation angles[] = {
    {32768,0}, {32763,572}, {32643,2856}, {32138,6393}, {28378,16384},
    {23170,23170}, {0,32768}, {-23170,-23170}, {0,-32768}, {-32768,0}
};
static fl_edge pool[2][MAX_EDGES];
static unsigned whole, bands, rows, capacity, range, edge_count, synthetic;

/* Row replay intentionally bypasses compact storage, also for long edges. */
typedef struct {
    unsigned count;
    struct { fl_point a,b; } edges[MAX_EDGES];
} trace;
static trace row[2];

static void visit(void *ctx, fl_point a, fl_point b)
{
    trace *t = ctx;
    if (t->count >= MAX_EDGES) {
        fputs("increase row trace capacity\n", stderr);
        exit(1);
    }
    t->edges[t->count].a = a;
    t->edges[t->count++].b = b;
}

static int unequal(fl_point a, fl_point b)
{
    return a.x != b.x || a.y != b.y;
}

/* rows=0 means full outline. Use a separate mode for the single-row visitor.
 * The NULL rotation goes through the public upright entry points. */
enum { REPLAY = -1 };
static void compare(const fl_font *font, uint32_t cp, unsigned px, fl_point pen,
                    unsigned tol, const fl_rotation *rot, unsigned top, int height, unsigned cap)
{
    fl_shape s[2] = {0};
    int rc[2];
    for (unsigned i=0; i<2; ++i) {
        if (height == REPLAY) {
            row[i].count = 0;
            rc[i] = (i ? fl_walk_row : before_fl_walk_row)(
                font,cp,px,pen,tol,top,visit,&row[i],&s[i].advance,rot);
            s[i].count = row[i].count;
        } else if (rot) {
            rc[i] = (i ? fl_prepare_rotated : before_fl_prepare_rotated)(
                font,cp,px,pen,tol,top,height,pool[i],cap,&s[i],rot);
        } else if (height) {
            rc[i] = (i ? fl_prepare_band : before_fl_prepare_band)(
                font,cp,px,pen,tol,top,height,pool[i],cap,&s[i]);
        } else {
            rc[i] = (i ? fl_prepare : before_fl_prepare)(
                font,cp,px,pen,tol,pool[i],cap,&s[i]);
        }
    }
    whole += !height;
    bands += height > 0;
    rows += height == REPLAY;
    if (rc[0] != rc[1]) goto mismatch;
    /* Failed prepares do not publish a shape. */
    if (rc[0] == FL_CAPACITY) { ++capacity; return; }
    if (rc[0] == FL_RANGE) { ++range; return; }
    if (rc[0] != FL_OK || s[0].advance != s[1].advance ||
        s[0].segments != s[1].segments || s[0].count != s[1].count ||
        (height != REPLAY && (s[0].edges != pool[0] || s[1].edges != pool[1] ||
                              s[0].count > cap))) goto mismatch;
    for (unsigned k=0; k<s[0].count; ++k) {
        fl_point a[2],b[2];
        for (unsigned i=0; i<2; ++i) {
            a[i] = height == REPLAY ? row[i].edges[k].a : fl_edge_start(&pool[i][k]);
            b[i] = height == REPLAY ? row[i].edges[k].b : fl_edge_end(&pool[i][k]);
        }
        if (unequal(a[0],a[1]) || unequal(b[0],b[1])) {
            for (unsigned i=0; i<2; ++i)
                fprintf(stderr,"%s edge %u (%" PRId32 ",%" PRId32 ") -> (%" PRId32 ",%" PRId32 ")\n",
                        i ? "new" : "old",k,a[i].x,a[i].y,b[i].x,b[i].y);
            goto mismatch;
        }
    }
    edge_count += s[0].count;
    return;
mismatch:
    fprintf(stderr,"U+%04" PRIX32 " em=%u px=%u pen=(%" PRId32 ",%" PRId32
            ") tol=%u rot=(%" PRId32 ",%" PRId32 ") top=%u rows=%d cap=%u synthetic=%u\n",
            cp,(unsigned)(font->bytes[24] + 256*font->bytes[25]),px,pen.x,pen.y,tol,
            rot ? rot->cos_q15 : 0,rot ? rot->sin_q15 : 0,top,height,cap,synthetic);
    for (unsigned i=0; i<2; ++i)
        fprintf(stderr,"%s rc=%d advance=%" PRId32 " segments=%" PRIu32 " edges=%u\n",
                i ? "new" : "old",rc[i],s[i].advance,s[i].segments,s[i].count);
    exit(1);
}

static void subset(void)
{
    fl_font font, glyph;
    uint8_t scratch[FB_FONT_SCRATCH_BYTES];
    if (fl4_open(&font,fb_font_data,fb_font_size) || font.count != FB_FONT_GLYPHS) exit(1);
    for (unsigned i=0; i<font.count; ++i) {
        uint32_t cp = fl4_code(&font,i);
        if (fl4_extract(&font,cp,scratch,sizeof(scratch),&glyph)) exit(1);
        for (int px=16; px<=64; px*=2) {
            for (unsigned k=0; k<=LEN(angles); ++k) {
                const fl_rotation *rot = k ? &angles[k-1] : NULL;
                fl_point pos = {53*P+791,46*P-261}, neg = {-13*P-127,-7*P+91};
                compare(&glyph,cp,px,pos,FB_TOL,rot,0,0,MAX_EDGES);
                compare(&glyph,cp,px,neg,FB_TOL,rot,0,0,MAX_EDGES);
                unsigned top = ((i+k) % (FB_ROWS/8))*8;
                compare(&glyph,cp,px,pos,FB_TOL,rot,top,8,FB_POOL);
                if ((i+k)%13 == 0) {
                    compare(&glyph,cp,px,pos,FB_TOL,rot,top+3,REPLAY,0);
                    compare(&glyph,cp,px,neg,FB_TOL,rot,0,0,1);
                }
            }
        }
    }
}

/* Encode a single FLV1 curve and closing line. The input is in design units,
 * independent of either implementation's fixed-point scale or rotation. */
static void delta(uint8_t *data, unsigned *n, int value)
{
    unsigned u = value < 0 ? -2*value-1 : 2*value;
    do {
        data[(*n)++] = (uint8_t)((u&127) | (u>127 ? 128 : 0));
        u >>= 7;
    } while (u);
}

static void curve(unsigned em, int adv, unsigned px, fl_point pen, unsigned tol,
                  const fl_rotation *rot, fl_point a, fl_point c, fl_point b)
{
    uint8_t bytes[64] = {
        'F','L','V','1',1,0,0,0,16,0,0,0,0,0,0,0,65,0,0,0,24,0,0,0,
        (uint8_t)em,(uint8_t)(em>>8),(uint8_t)adv,(uint8_t)((uint16_t)adv>>8),1
    };
    unsigned n=29;
    delta(bytes,&n,a.x); delta(bytes,&n,a.y);
    bytes[n++]=3;
    delta(bytes,&n,c.x-a.x); delta(bytes,&n,c.y-a.y);
    delta(bytes,&n,b.x-c.x); delta(bytes,&n,b.y-c.y);
    bytes[n++]=4;
    bytes[12]=(uint8_t)n;
    fl_font glyph;
    if (fl_open(&glyph,bytes,n)) exit(1);
    ++synthetic;
    compare(&glyph,65,px,pen,tol,rot,0,0,MAX_EDGES);
    compare(&glyph,65,px,pen,tol,rot,3,8,FB_POOL);
    compare(&glyph,65,px,pen,tol,rot,5,REPLAY,0);
}

static void boundaries(void)
{
    static const unsigned em[] = {1,3,127,255,256,257,1000,1999,2000,2001,2048,4096,8192,65535};
    static const unsigned sizes[] = {1,16,31,64,127,128,255,256,511,512,1023,1024};
    static const fl_point pens[] = {
        {0,5*P}, {-1,1}, {LIMIT,-LIMIT}, {LIMIT+1,-LIMIT-1},
        {-LIMIT,LIMIT}, {INT32_MIN,INT32_MAX}, {INT32_MAX,INT32_MIN}
    };
    for (unsigned i=0; i<LEN(em); ++i)
    for (unsigned j=0; j<LEN(sizes); ++j)
    for (unsigned k=0; k<=LEN(angles); ++k) {
        const fl_rotation *r = k ? &angles[k-1] : NULL;
        curve(em[i],j%2 ? -32768 : 32767,sizes[j],pens[0],FB_TOL,r,
              (fl_point){-32768,32767},(fl_point){32767,-32768},(fl_point){-17,13});
        for (unsigned p=0; p<LEN(pens); ++p)
            curve(em[i],-1,sizes[j],pens[p],FB_TOL,r,
                  (fl_point){0,0},(fl_point){-13,7},(fl_point){15,-9});
    }
    /* em=4096, ppem=1 yields one Q12 tick per design unit. Straddle the
     * flatness and one/two subdivision thresholds with both signs. */
    static const int tolerances[] = {1,7,128,256};
    for (unsigned j=0; j<LEN(tolerances); ++j) {
        int t=tolerances[j], limits[]={4*t,16*t-6,16*t-3,16*t+6,64*t-30,64*t-15,64*t+30};
        for (unsigned k=0; k<LEN(limits); ++k)
        for (int sign=-1; sign<=1; sign+=2)
        for (int e=-3; e<=3; ++e) {
            int d=sign*(limits[k]+e);
            curve(4096,2000,1,pens[1],t,NULL,(fl_point){-7,-5},(fl_point){3,1},
                  (fl_point){13-d,0});
            /* Both subdivision levels must retain truncation at odd midpoints.
             * Vary their parity and signs while holding 2*C-A-B constant. */
            for (int a=-3; a<=4; ++a)
            for (int c=-2; c<=1; ++c) {
                fl_point start={a, -17-a}, ctrl={c, 11+c}, end={2*c-a-d, 39+2*c+a-d};
                curve(4096,2000,1,pens[0],t,NULL,start,ctrl,end);
            }
        }
    }
}

int main(void)
{
    subset();
    boundaries();
    if (!capacity || !range || !edge_count || !rows) return 1;
    printf("%zu B edges match: %u glyphs, %u synthetic curves, %u full, %u bands, "
           "%u row replays, %u directed edges, %u capacity and %u range returns\n",
           sizeof(fl_edge),FB_FONT_GLYPHS,synthetic,whole,bands,rows,edge_count,capacity,range);
    return 0;
}
