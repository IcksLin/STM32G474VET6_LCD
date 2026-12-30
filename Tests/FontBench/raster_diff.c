/* Two independent raster translation units consume identical directed edges.
 * Report the first mismatching pixel, test ID, ppem and code point. */
#include "flc4.h"
#include "font_data.h"
#include "serial_draw.h"
#include "serial_meter.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int before_a8(const fl_shape *, fl_workspace *, uint16_t, uint16_t, fl_span_fn, void *);
int before_rgb(const fl_shape *, fl_workspace *, uint16_t, uint16_t, uint16_t *, uint32_t, uint16_t);
fl_counts before_count, fl_count;

enum { P = FL_ONE, STRIDE = FL_SIDE + 7, CAP = 4096, CASES = 2048 };
typedef struct {
    uint8_t alpha[FL_SIDE * FL_SIDE];
    uint16_t rgb[STRIDE * (FL_SIDE + 2)];
    unsigned calls;
    int last_y, end;
} result;

static result old, now;
static fl_edge edges[CAP], copy[CAP];
static fl_workspace ws;
static unsigned test, ppem, w, h;
static uint32_t cp;
static uint64_t pixels;
static const uint16_t ink = 0xf56a;

static void fail(const char *what)
{
    fprintf(stderr, "test=%u U+%04" PRIX32 " px=%u window=%ux%u: %s\n",
            test, cp, ppem, w, h, what);
    exit(EXIT_FAILURE);
}

#define CHECK(x) do { if (!(x)) fail(#x); } while (0)

static int span(void *context, int32_t x, int32_t y, const uint8_t *a, uint16_t n)
{
    result *r = context;
    CHECK(a && n && x >= 0 && y >= 0 && (unsigned)x+n <= w && (unsigned)y < h);
    CHECK(y > r->last_y || (y == r->last_y && x > r->end));
    for (unsigned j = 0; j < n; ++j) CHECK(a[j]);
    memcpy(r->alpha + y*FL_SIDE + x, a, n);
    r->last_y = y;
    r->end = x + n;
    ++r->calls;
    return 0;
}

static uint16_t bg(unsigned i)
{
    return (uint16_t)(i * 40503u + test * 331u);
}

static void check_rgb(void)
{
    for (unsigned i = 0; i < (h+2)*STRIDE; ++i) {
        unsigned x = i%STRIDE, row = i/STRIDE;
        uint16_t expected = (x >= w || row == 0 || row > h) ? bg(i) : old.rgb[i];
        if (now.rgb[i] != expected) {
            fprintf(stderr, "RGB565 x=%u y=%d before=%04x after=%04x\n",
                    x, (int)row-1, expected, now.rgb[i]);
            fail("RGB565 or padding mismatch");
        }
    }
}

static void compare(unsigned count, unsigned width, unsigned height)
{
    ++test;
    w = width;
    h = height;
    pixels += w*h;
    CHECK(count <= CAP && w <= FL_SIDE && h <= FL_SIDE);
    fl_shape a = {.edges=edges, .count=(uint16_t)count};
    fl_shape b = {.edges=copy, .count=(uint16_t)count};
    memcpy(copy, edges, count*sizeof(fl_edge));
    memset(old.alpha, 0, sizeof(old.alpha));
    memset(now.alpha, 0, sizeof(now.alpha));
    old.last_y = now.last_y = -1;
    old.calls = now.calls = 0;
    memset(&ws, 0x5a, sizeof(ws));
    CHECK(before_a8(&a, &ws, w, h, span, &old) == FL_OK);
    memset(&ws, 0xa5, sizeof(ws));
    CHECK(fl_raster(&b, &ws, w, h, span, &now) == FL_OK);
    for (unsigned i = 0; i < h*FL_SIDE; ++i) {
        if (old.alpha[i] != now.alpha[i]) {
            fprintf(stderr, "A8 x=%u y=%u before=%u after=%u\n",
                    i%FL_SIDE, i/FL_SIDE, old.alpha[i], now.alpha[i]);
            fail("coverage mismatch");
        }
    }
    CHECK(old.calls == now.calls);
    for (unsigned i = 0; i < (h+2)*STRIDE; ++i) old.rgb[i] = now.rgb[i] = bg(i);
    /* Reuse the edge lists after their next fields have already been modified. */
    CHECK(before_rgb(&a, &ws, w, h, old.rgb + STRIDE, STRIDE, ink) == FL_OK);
    CHECK(fl_raster_rgb565(&b, &ws, w, h, now.rgb + STRIDE, STRIDE, ink) == FL_OK);
    check_rgb();
}

static void glyphs(void)
{
    static uint8_t bytes[FB_FONT_SCRATCH_BYTES];
    fl_font font;
    unsigned splits = 0, replays = 0;
    CHECK(fl4_open(&font, fb_font_data, fb_font_size) == FL_OK);
    CHECK(font.count == FB_FONT_GLYPHS);
    for (ppem = 16; ppem <= 64; ppem *= 2) {
        fl_point pen = {(int32_t)ppem*P/4, (int32_t)ppem*5*P/4};
        for (unsigned i = 0; i < font.count; ++i) {
            fl_font single;
            fl_shape shape;
            cp = fl4_code(&font, i);
            CHECK(fl4_extract(&font, cp, bytes, sizeof(bytes), &single) == FL_OK);
            CHECK(fl_prepare(&single, cp, ppem, pen, P/32, edges, CAP, &shape) == FL_OK);
            compare(shape.count, 2*ppem, 2*ppem);
            /* Check finite-pool clipping and row replay against the old full shape. */
            fl_draw_info info;
            fl_draw_buffers buffers = {&ws, copy, 256, bytes, sizeof(bytes)};
            for (unsigned j = 0; j < (h+2)*STRIDE; ++j) now.rgb[j] = bg(j);
            CHECK(fl_draw_rgb565(&font, cp, ppem, pen, P/32, &buffers, w, h, now.rgb+STRIDE,
                                 STRIDE, ink, &info) == FL_OK);
            CHECK(info.advance == shape.advance);
            splits += info.bands > 1;
            replays += info.stream_rows;
            check_rgb();
        }
    }
    printf("glyphs=%" PRIu32 " ppem=16,32,64 cases=%u pool256_splits=%u replay_rows=%u\n",
           font.count, test, splits, replays);
    cp = ppem = 0;
}

static void directed(void)
{
    /* Full-height long diagonals through each side, opposite slopes, fractional
       vertical edges, a horizontal and a degenerate edge. */
    const fl_edge special[] = {
        {{-27*P+5,-17*P-9}, {160*P+3,151*P+81}, 0},
        {{-15*P,140*P+9}, {134*P+9,-11*P}, 0},
        {{57*P+321,-1}, {57*P+321,130*P}, 0},
        {{22*P+17,133*P}, {22*P+17,-123}, 0},
        {{-1,85*P}, {129*P,85*P}, 0},
        {{1,1}, {1,1}, 0},
        {{(1<<27)-1,-128*P}, {1-(1<<27),128*P+13}, 0}
    };
    unsigned n = sizeof(special)/sizeof(*special);
    memcpy(edges, special, sizeof(special));
    compare(n, 128, 128);
    compare(n, 1, 1);
    compare(n, 91, 55);
    for (unsigned i = 0; i < n; ++i)
        edges[n+i] = (fl_edge){edges[i].b, edges[i].a, 0};
    compare(2*n, 128, 128);
    CHECK(!old.calls && !now.calls);
    /* Branch boundaries in cut(): signed Q12 dx and distance from endpoint. */
    for (int dx = 32767; dx <= 32769; ++dx) {
        for (int offset = -1; offset <= 1; ++offset) {
            edges[0] = (fl_edge){{10*P,offset}, {10*P+dx,127*P+3}, 0};
            edges[1] = (fl_edge){{30*P,offset}, {30*P-dx,127*P+3}, 0};
            compare(2, 31, 128);
        }
    }
    /* 64 full-height contributions trigger the 64-bit dense replay. The
       later cases exceed the active-edge cache and both signed/unsigned sums. */
    for (unsigned i = 0; i < 135; ++i) {
        edges[i] = (fl_edge){{-P+7, -P}, {23*P+3, 33*P}, 0};
        if (i == 62 || i == 63 || i == 64) compare(i+1, 128, 32);
    }
    for (unsigned i = 135; i < 270; ++i)
        edges[i] = (fl_edge){{124*P+91, 37*P}, {100*P+321, -3*P}, 0};
    compare(270, 128, 32);
    CHECK(fl_count.dense && fl_count.spills && fl_count.vertical && fl_count.reused);
}

static uint32_t next(void)
{
    static uint32_t state = 0x12345678u;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static fl_point point(unsigned width, unsigned height)
{
    int32_t x = (int32_t)(next() % ((width+24)*P)) - 12*P;
    int32_t y = (int32_t)(next() % ((height+24)*P)) - 12*P;
    return (fl_point){x,y};
}

static void random_paths(void)
{
    for (unsigned i = 0; i < CASES; ++i) {
        unsigned width = 1 + next()%FL_SIDE;
        unsigned height = 1 + next()%FL_SIDE;
        unsigned n = 3 + next()%34;
        fl_point start = point(width, height), a = start;
        for (unsigned j = 0; j < n; ++j) {
            fl_point b = point(width, height);
            if (j%7 == 1) b.x = a.x;
            if (j%9 == 2) b.y = a.y + 1;
            if (j+1 == n) b = start;
            edges[j] = (fl_edge){a,b,0};
            a = b;
        }
        compare(n, width, height);
    }
}

int main(void)
{
    directed();
    printf("geometry=%u dense_rows=%" PRIu64 " spills=%" PRIu64 " carry=%u\n",
           test, fl_count.dense, fl_count.spills, (unsigned)FL_CARRY);
    random_paths();
    printf("seed=0x12345678 random_paths=%u\n", CASES);
    test = 0;
    glyphs();
    printf("A8 and RGB565 identical over %" PRIu64 " pixels per format\n", pixels);
    return 0;
}
