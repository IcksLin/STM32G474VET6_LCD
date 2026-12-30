/* Compile twice with FL_COMPACT_EDGES=0/1. Each sample uses a fresh, coloured
 * background, nontrivial stride and guard rows. No hardware access or timing. */
#include "fb_scene.h"
#include "edge_storage.h"
#include "flc4.h"
#include "font_data.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { WIDTH=128, STRIDE=WIDTH+5, P=FL_ONE };
_Static_assert(sizeof(fl_edge)==(FL_COMPACT_EDGES ? 12 : 20), "unexpected fl_edge layout");
_Static_assert(FB_POOL==256, "compare the same edge capacity");
static fl_workspace ws;
static fl_edge pool[FB_POOL];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];
static fl_draw_buffers buffers = {&ws, pool, FB_POOL, scratch, sizeof(scratch)};
static uint16_t pixels[(FB_ROWS+2)*STRIDE];

/* Same nearest-Q15 coefficients and optical centre as edge_sweep.c. */
static const struct {
    const char *label;
    int32_t c,s;
} angles[] = {
    {"0",32768,0}, {"1",32763,572}, {"5",32643,2856}, {"11.25",32138,6393},
    {"30",28378,16384}, {"45",23170,23170}, {"90",0,32768}
};

/* Test endpoints even outside the viewport, where a raster comparison alone
 * cannot distinguish an exact representation from a clipped one. */
static int storage_limits(void)
{
    static const int32_t start[] = {-128*P-1,-128*P,-1,0,1,896*P-1,896*P};
    static const int32_t delta[] = {-128*P-1,-128*P,-1025,-1024,-1,0,1,1023,1024,128*P-1,128*P};
    static const uint16_t links[] = {0,255,256,4094,UINT16_MAX};
    for (unsigned i=0; i<sizeof(start)/sizeof(*start); ++i)
    for (unsigned j=0; j<sizeof(start)/sizeof(*start); ++j)
    for (unsigned k=0; k<sizeof(delta)/sizeof(*delta); ++k)
    for (unsigned l=0; l<sizeof(delta)/sizeof(*delta); ++l) {
        fl_point a={start[i],start[j]}, b={a.x+delta[k],a.y+delta[l]};
        fl_edge e;
        int fits=a.x>=-128*P && a.x<896*P && a.y>=-128*P && a.y<896*P &&
                 delta[k]>=-128*P && delta[k]<128*P && delta[l]>=-128*P && delta[l]<128*P;
        int rc=fl_edge_store(&e,a,b);
        if (rc!=(FL_COMPACT_EDGES && !fits ? FL_CAPACITY : FL_OK)) return 1;
        if (rc) continue;
        for (unsigned m=0; m<sizeof(links)/sizeof(*links); ++m) {
            fl_edge_set_link(&e,links[m]);
            fl_point u=fl_edge_start(&e), v=fl_edge_end(&e);
            if (u.x!=a.x || u.y!=a.y || v.x!=b.x || v.y!=b.y ||
                fl_edge_link(&e)!=links[m]) return 1;
        }
    }
    return 0;
}

static int render(const fl_font *font, const char *kind, uint32_t cp, int px,
                  unsigned index, fl_point pen)
{
    uint32_t seed=cp*31u+index*123u+px;
    for (unsigned i=0; i<sizeof(pixels)/sizeof(*pixels); ++i)
        pixels[i]=(uint16_t)(seed+40503u*i);
    fl_draw_info info;
    int rc=fl_draw_transformed_rgb565(font,cp,px,pen,FB_TOL,&buffers,WIDTH,FB_ROWS,
                                      pixels+STRIDE,STRIDE,0xfde0,&info,
                                      angles[index].c,angles[index].s);
    if (rc) {
        fprintf(stderr,"%s U+%04" PRIX32 " %dpx angle=%s error=%d\n",
                kind,cp,px,angles[index].label,rc);
        return 1;
    }
    uint64_t hash=UINT64_C(14695981039346656037);
    unsigned changed=0;
    for (unsigned i=0; i<sizeof(pixels)/sizeof(*pixels); ++i) {
        int modified = pixels[i]!=(uint16_t)(seed+40503u*i);
        if (i<STRIDE || i>=(FB_ROWS+1)*STRIDE || i%STRIDE>=WIDTH) {
            if (modified) {
                fprintf(stderr,"stride/canary changed at pixel %u, %s U+%04" PRIX32 "\n",i,kind,cp);
                return 1;
            }
            continue;
        }
        changed+=modified;
        /* FNV-1a over little-endian RGB565 bytes, independent of host endianness. */
        hash=(hash ^ (pixels[i]&255u))*UINT64_C(1099511628211);
        hash=(hash ^ (pixels[i]>>8))*UINT64_C(1099511628211);
    }
    printf("%s,U+%04" PRIX32 ",%d,%s,%016" PRIx64 ",%" PRId32 ",%u,%u,%u,%" PRIu32 ",%u\n",
           kind,cp,px,angles[index].label,hash,info.advance,changed,info.bands,info.stream_rows,
           info.prepares,info.peak_edges);
    return 0;
}

/* Build one independent FLV1 rectangle in whole pixel design units (em=256).
 * Large horizontal edges vanish before packing. A very wide rectangle thus
 * isolates the starting x limit of each vertical edge, independently of dy. */
static void coord(uint8_t *data, unsigned *pos, int value)
{
    unsigned u=(unsigned)(value<0 ? -2*value-1 : 2*value);
    do {
        data[(*pos)++]=(uint8_t)((u&127) | (u>127 ? 128 : 0));
        u>>=7;
    } while (u);
}

static int exercise_limits(void)
{
    static const struct {
        const char *name;
        int x,y,w,h;
        unsigned angle;
    } cases[] = {
        {"fit_left",   -128*P, 51*P, 173, 32, 0},
        {"wide_left",  -128*P-1, 51*P, 173, 32, 0},
        {"fit_right",    33*P-1, 63*P, 863, 43, 0},
        {"wide_right",   33*P, 63*P, 863, 43, 0},
        {"fit_dy",       13*P, 80*P, 56, 127, 0},
        {"wide_dy",      13*P, 80*P, 56, 128, 0},
        {"wide_y",       24*P, 91*P, 57, 300, 0},
        {"wide_dx",     -24*P, 16*P, 180, 12, 1},
        {"wide_diagonal",23*P, 40*P, 200, 140, 5}
    };
    for (unsigned i=0; i<sizeof(cases)/sizeof(*cases); ++i) {
        uint8_t data[64] = {
            'F','L','V','1', 1,0,0,0, 16,0,0,0, 0,0,0,0, 65,0,0,0, 24,0,0,0,
            0,1,128,0, 1,0,0, 2
        };
        unsigned n=32;
        coord(data,&n,cases[i].w);
        data[n++]=0;
        data[n++]=2;
        data[n++]=0;
        coord(data,&n,cases[i].h);
        data[n++]=2;
        coord(data,&n,-cases[i].w);
        data[n++]=0;
        data[n++]=4;
        data[12]=(uint8_t)n;
        fl_font glyph;
        if (fl_open(&glyph,data,n)) return 1;
        fl_point pen={cases[i].x,cases[i].y};
        if (render(&glyph,cases[i].name,65,256,cases[i].angle,pen)) return 1;
    }
    return 0;
}

int main(void)
{
    if (storage_limits()) {
        fprintf(stderr,"edge endpoint or link boundary error in %zu B layout\n", sizeof(fl_edge));
        return 1;
    }
    fl_font font;
    if (fl4_open(&font,fb_font_data,fb_font_size) || font.count!=FB_FONT_GLYPHS) return 1;
    puts("kind,cp,ppem,angle,fnv1a64,advance,changed,bands,replays,prepares,peak");
    if (exercise_limits()) return 1;
    for (int px=16; px<=64; px*=2) {
        for (unsigned k=0; k<sizeof(angles)/sizeof(*angles); ++k) {
            int c=angles[k].c, s=angles[k].s, bx=-px*2048, by=px*1556;
            fl_point pen = {
                WIDTH*P/2 + (int32_t)(((int64_t)c*bx - (int64_t)s*by) / 32768),
                FB_ROWS*P/2 + (int32_t)(((int64_t)s*bx + (int64_t)c*by) / 32768)
            };
            for (unsigned i=0; i<font.count; ++i) {
                if (render(&font,"glyph",fl4_code(&font,i),px,k,pen)) return 1;
            }
        }
    }
    return ferror(stdout) ? 1 : 0;
}
