/* See band_diff.py. The reference is the serial draw scheduler from e6cacc5.
 * The schedules may differ. Compare every pixel, including row padding, and
 * check selected rectangles against their analytic coverage as a second oracle. */
#include "serial_draw.h"
#include "flc4.h"
#include "font_data.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern __typeof__(fl_draw_rgb565) old_fl_draw_rgb565;
extern __typeof__(fl_draw_transformed_rgb565) old_fl_draw_transformed_rgb565;

#define LEN(a) (sizeof(a) / sizeof(*(a)))
enum { P=FL_ONE, STRIDE=FL_SIDE+9, OFFSET=STRIDE+3, PIXELS=STRIDE*(FL_SIDE+2),
       CAP=512, COLOR=0xfde0 };
enum oracle { DIFFERENTIAL, EMPTY, FULL, FROM_FOUR, REPLAY, REPORT };
typedef struct {
    const fl_font *font;
    uint32_t cp;
    unsigned px,w,h;
    fl_point pen;
    int32_t c,s;
} sample;
static uint16_t background[PIXELS], pixels[2][PIXELS];
static fl_workspace ws;
static fl_edge edges[CAP+2];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES+2];
static unsigned passed, errors, prepares[2], bands[2], streams[2], split[2], positive_replay[2];

static void fail(const char *name, const sample *g, unsigned cap, int version, const char *why)
{
    fprintf(stderr,"%s %s U+%04" PRIX32 " px=%u window=%ux%u cap=%u pen=(%" PRId32
            ",%" PRId32 ") rot=(%" PRId32 ",%" PRId32 ") %s\n",
            name,version ? "new" : "old",g->cp,g->px,g->w,g->h,cap,g->pen.x,g->pen.y,g->c,g->s,why);
    exit(1);
}

static void compare(const char *name, sample g, unsigned cap, int expected, enum oracle check)
{
    fl_draw_info info[2];
    unsigned room=expected==FL_CAPACITY ? 27u : FB_FONT_SCRATCH_BYTES;
    if (cap>CAP || g.w>FL_SIDE || g.h>FL_SIDE) exit(1);
    for (unsigned k=0; k<2; ++k) {
        fl_draw_buffers b={&ws,cap ? edges+1 : NULL,cap,scratch+1,room};
        uint16_t *dst=pixels[k]+OFFSET;
        uint8_t untouched[sizeof(fl_draw_info)], guard[sizeof(fl_edge)];
        memset(&info[k],0xa5,sizeof(info[k]));
        memcpy(untouched,&info[k],sizeof(untouched));
        memcpy(pixels[k],background,sizeof(background));
        memset(&ws,k ? 0xcd : 0x79,sizeof(ws));
        memset(scratch,0x4c,sizeof(scratch));
        memset(edges,0xac,sizeof(edges));
        memset(guard,0xac,sizeof(guard));
        int rc;
        if (g.c==32768 && !g.s)
            rc=(k ? fl_draw_rgb565 : old_fl_draw_rgb565)(
                g.font,g.cp,g.px,g.pen,P/32,&b,g.w,g.h,dst,STRIDE,COLOR,&info[k]);
        else
            rc=(k ? fl_draw_transformed_rgb565 : old_fl_draw_transformed_rgb565)(
                g.font,g.cp,g.px,g.pen,P/32,&b,g.w,g.h,dst,STRIDE,COLOR,&info[k],g.c,g.s);
        if (rc!=expected) {
            fprintf(stderr,"expected rc=%d, got %d\n",expected,rc);
            fail(name,&g,cap,k,"return code");
        }
        if (scratch[0]!=0x4c || scratch[room+1]!=0x4c ||
            memcmp(edges,guard,sizeof(guard)) || memcmp(edges+cap+1,guard,sizeof(guard)))
            fail(name,&g,cap,k,"pool/scratch guard changed");
        if (rc) {
            if (memcmp(pixels[k],background,sizeof(background)) ||
                memcmp(&info[k],untouched,sizeof(untouched)))
                fail(name,&g,cap,k,"failed draw published pixels or info");
            continue;
        }
        const fl_draw_info *r=info+k;
        if (!r->bands || r->bands>g.h || r->stream_rows>r->bands ||
            r->peak_edges>cap || r->prepares<r->bands ||
            (!cap && r->stream_rows!=g.h) || (check==REPLAY && !r->stream_rows) ||
            (g.font->bytes[3]=='4' ? r->glyph_bytes<28 || r->glyph_bytes>room : r->glyph_bytes!=0))
            fail(name,&g,cap,k,"invalid accounting");
        prepares[k]+=r->prepares;
        bands[k]+=r->bands;
        streams[k]+=r->stream_rows;
        split[k]+=cap && r->bands>1;
        positive_replay[k]+=cap && r->stream_rows;
    }
    if (expected) { ++errors; return; }
    if (info[0].advance!=info[1].advance || info[0].glyph_bytes!=info[1].glyph_bytes)
        fail(name,&g,cap,1,"advance or glyph length");
    for (unsigned i=0; i<PIXELS; ++i) {
        unsigned x=i%STRIDE-3, y=i/STRIDE-1;
        uint16_t want=pixels[0][i];
        if (x>=g.w || y>=g.h || check==EMPTY) want=background[i];
        else if (check==FULL || check==FROM_FOUR)
            want=(check==FULL || x>=4) ? COLOR : background[i];
        if (pixels[0][i]!=want || pixels[1][i]!=want) {
            fprintf(stderr,"pixel (%d,%d) old=%04x new=%04x expected=%04x\n",
                    (int)(i%STRIDE)-3,(int)(i/STRIDE)-1,pixels[0][i],pixels[1][i],want);
            fail(name,&g,cap,pixels[0][i]==want,"pixel or guard mismatch");
        }
    }
    if (check==REPORT)
        printf("  U+FDFD %2u px cap=%3u  prepares %" PRIu32 " -> %" PRIu32
               "  bands %u -> %u  replay rows %u -> %u\n",g.px,cap,
               info[0].prepares,info[1].prepares,info[0].bands,info[1].bands,
               info[0].stream_rows,info[1].stream_rows);
    ++passed;
}

/* Build a single FLV1 glyph. At 256 ppem the design grid is exactly one
 * pixel. The pen adds arbitrary Q12 fractions after scaling. CLOSE leaves
 * the previous encoded point as the delta base for the next contour. */
static uint8_t bytes[8192];
static unsigned pos;
static int prev_x,prev_y;
static fl_font synthetic;

static void begin(void)
{
    static const uint8_t header[]={
        'F','L','V','1',1,0,0,0,16,0,0,0,0,0,0,0,65,0,0,0,24,0,0,0,0,1,8,0
    };
    memcpy(bytes,header,sizeof(header));
    pos=sizeof(header);
    prev_x=prev_y=0;
}

static void put(unsigned b)
{
    if (pos>=sizeof(bytes)) exit(1);
    bytes[pos++]=(uint8_t)b;
}

static void delta(int v)
{
    unsigned n=v<0 ? -2*v-1 : 2*v;
    do {
        put((n&127) | (n>127 ? 128 : 0));
        n>>=7;
    } while (n);
}

static void point(int x, int y)
{
    delta(x-prev_x); delta(prev_y-y);
    prev_x=x; prev_y=y;
}

static void rect(int x, int y, int right, int bottom)
{
    put(1); point(x,y);
    put(2); point(right,y);
    put(2); point(right,bottom);
    put(2); point(x,bottom);
    put(4);
}

static sample fixture(unsigned w, unsigned h)
{
    bytes[12]=(uint8_t)pos;
    bytes[13]=(uint8_t)(pos>>8);
    if (fl_open(&synthetic,bytes,pos)!=FL_OK) exit(1);
    return (sample){&synthetic,65,256,w,h,{0,0},32768,0};
}

static void rectangles(void)
{
    /* Removing the right side can leave no positive x in the retained
     * edge pool. A nonzero winding must still extend to the last column. */
    const int widths[]={1,63,64,65,127,128};
    for (unsigned j=0; j<LEN(widths); ++j) {
        int w=widths[j];
        begin(); rect(-7,-2,w+3,21);
        compare("full-window",fixture(w,19),1,FL_OK,FULL);
        if (w>4) {
            begin(); rect(4,0,w,19);
            sample g=fixture(w,19);
            compare("right-on-boundary",g,1,FL_OK,FROM_FOUR);
            for (int t=-1; t<=1; ++t) {
                g.pen=(fl_point){t,t};
                compare("one-tick",g,1,FL_OK,DIFFERENTIAL);
                g.pen=(fl_point){t*P/3,-t*P/5};
                compare("fraction",g,1,FL_OK,DIFFERENTIAL);
            }
        }
        begin(); rect(-24,0,-1,25);
        compare("all-left",fixture(w,19),1,FL_OK,EMPTY);
        begin(); rect(w,0,w+4,25);
        compare("all-right",fixture(w,19),1,FL_OK,EMPTY);
    }
    begin();
    for (int i=0; i<70; ++i) rect(-5,-1,70+i,15);
    compare("dense-coverage",fixture(65,13),128,FL_OK,FULL);
    begin();
    for (int i=0; i<110; ++i) rect(65+i,0,70+i,13);
    rect(4,0,65,13);
    compare("many-right",fixture(65,13),2,FL_OK,FROM_FOUR);
    begin(); rect(-140,-1,900,140);
    compare("extreme-compact",fixture(128,128),1,FL_OK,FULL);
    begin(); rect(-5,-1,135,7);
    for (int i=0; i<6; ++i) rect(i,0,i+3,1);
    compare("one-row",fixture(128,1),2,FL_OK,REPLAY);
    begin(); rect(4,0,15,5); rect(7,10,31,17);
    for (int i=0; i<7; ++i) rect(5*i,8,5*i+2,9);
    compare("isolated-replay",fixture(65,17),2,FL_OK,REPLAY);
}

static void invalid_tail(void)
{
    /* The prefix has several independently drawable bands. A capacity
     * result on the first attempt must never hide a late format/range error. */
    const unsigned sizes[]={0,1,2,4,128};
    for (int bad=0; bad<3; ++bad) {
        begin();
        for (int i=0; i<8; ++i) rect(1,3*i,33,3*i+2);
        if (bad==0) put(9);
        if (bad==1) { put(1); put(128); }
        if (bad==2) rect(32765,0,32767,1);
        sample g=fixture(65,24);
        g.pen.x=4*P;
        for (unsigned k=0; k<LEN(sizes); ++k)
            compare("invalid-tail",g,sizes[k],bad==2 ? FL_RANGE : FL_FORMAT,DIFFERENTIAL);
    }
    begin(); rect(1,0,19,22);
    sample g=fixture(65,25);
    g.pen=(fl_point){INT32_MAX,INT32_MIN};
    compare("extreme-pen",g,1,FL_RANGE,DIFFERENTIAL);
    g.c=0;
    compare("invalid-rotation",g,2,FL_ARGUMENT,DIFFERENTIAL);
}

static void glyphs(void)
{
    fl_font font, single;
    if (fl4_open(&font,fb_font_data,fb_font_size) || font.count!=FB_FONT_GLYPHS) exit(1);
    for (unsigned px=16; px<=64; px*=2) {
        sample g={&font,0xfdfd,px,2*px,2*px,{px*P/4,px*5*P/4},32768,0};
        for (unsigned cap=128; cap<=CAP; cap*=2) compare("probe",g,cap,FL_OK,REPORT);
    }
    sample g={&font,0xfdfd,64,128,80,{-2*P+31,47*P-911},32138,6393};
    compare("short-scratch",g,1,FL_CAPACITY,DIFFERENTIAL);
    uint8_t decoded[FB_FONT_SCRATCH_BYTES+1];
    if (fl4_extract(&font,g.cp,decoded,sizeof(decoded)-1,&single)) exit(1);
    g.font=&single;
    const unsigned caps[]={0,1,2,7,16,31,64,128,256,512};
    for (unsigned i=0; i<LEN(caps); ++i) compare("rotated-flc2",g,caps[i],FL_OK,DIFFERENTIAL);
    /* A reserved final tag must still be rejected after an early overflow
     * and when every previously decoded edge is off the right side. */
    unsigned length=single.length+1;
    decoded[length-1]=255;
    decoded[12]=(uint8_t)length;
    decoded[13]=(uint8_t)(length>>8);
    if (fl_open(&single,decoded,length)) exit(1);
    compare("bad-flc2-visible",g,2,FL_FORMAT,DIFFERENTIAL);
    g.c=32768; g.s=0; g.pen.x=150*P;
    compare("bad-flc2-right",g,1,FL_FORMAT,DIFFERENTIAL);

    const int angles[][2]={{32768,0},{32763,572},{23170,23170},{0,32768},
                           {-23170,-23170},{0,-32768},{19661,-26214}};
    for (unsigned i=0; i<font.count; ++i) {
        const int *a=angles[i%LEN(angles)];
        fl_point pen={(int32_t)(i*791u%(92*P))-15*P,(int32_t)(i*761u%(103*P))-8*P};
        sample item={&font,fl4_code(&font,i),16u<<(i%3),1+(i*37)%128,1+(i*53)%128,
                     pen,a[0],a[1]};
        compare("subset",item,caps[(i/3)%LEN(caps)],FL_OK,DIFFERENTIAL);
    }
}

int main(void)
{
    for (unsigned i=0; i<PIXELS; ++i) background[i]=(uint16_t)(40503u*i+0x1234u);
    printf("%zu B edges, old -> current\n",sizeof(fl_edge));
    rectangles();
    invalid_tail();
    glyphs();
    if (!split[0] || !split[1] || !positive_replay[0] || !positive_replay[1]) return 1;
    printf("  %u matching draws, %u unchanged error cases, prepares %u -> %u, "
           "bands %u -> %u, replay rows %u -> %u\n",
           passed,errors,prepares[0],prepares[1],bands[0],bands[1],streams[0],streams[1]);
    return 0;
}
