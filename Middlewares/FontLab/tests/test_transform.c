/* Host regression for the fixed-point transform and the original MCU fixture. */
#include "flc4.h"
#include "edge_storage.h"
#include "outline_math.h"
#include "probe.h"
#include "serial_draw.h"
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if(!(expr)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #expr); return 1; } } while(0)

enum { WIDTH = 89, HEIGHT = 77, STRIDE = 95, CAP = 2048, FG = 0xfde0 };
static uint16_t expected[STRIDE * HEIGHT], actual[STRIDE * HEIGHT];
static fl_workspace ws;
static fl_edge edges[CAP];
static uint8_t scratch[396];
static const uint8_t fixture[] =
{
#include "bringup.inc"
};

/* Independent nearest division, including negative half-steps and +32768
 * (the negation of the smallest design y coordinate). */
static int check_scale(int32_t v, unsigned px, unsigned em, fl_scale_factor factor)
{
    int64_t n = (int64_t)v * px * FL_ONE;
    int64_t expect = (n < 0 ? n - em/2 : n + em/2) / em;
    if(fl_scaled(v, factor) == expect) return 0;
    fprintf(stderr, "scale failed at coord=%ld px=%u em=%u\n", (long)v, px, em);
    return 1;
}

static int test_scale(void)
{
    /* Every legal ppem and design coordinate in the current subset. */
    for(unsigned px = 1; px <= 1024; ++px)
    {
        fl_scale_factor factor = fl_make_factor(px, 2000);
        for(int32_t v = -32768; v <= 32768; ++v)
            if(check_scale(v, px, 2000, factor)) return 1;
    }
    /* Exercise other design grids, the half-step grids and the widest scales. */
    static const int32_t coords[] = {-32768,-32767,-3,-2,-1,0,1,2,3,32767,32768};
    static const uint16_t sizes[] = {1,17,32,127,256,1023,1024};
    for(unsigned em = 1; em <= 65535; ++em)
    for(unsigned i = 0; i < sizeof(sizes)/sizeof(*sizes); ++i)
    {
        fl_scale_factor factor = fl_make_factor(sizes[i], em);
        for(unsigned j = 0; j < sizeof(coords)/sizeof(*coords); ++j)
            if(check_scale(coords[j], sizes[i], em, factor)) return 1;
    }
    puts("Q12 scale matches integer division, em=2000 exhaustive and all 65535 em sampled");
    return 0;
}

static void fill(uint16_t *dst)
{
    for(unsigned i = 0; i < STRIDE * HEIGHT; ++i)
    {
        dst[i] = (uint16_t)(i * 40503u + 0x1234u);
    }
}

/* Geometry independent of the decoder: 3 x 7 rectangle above the baseline. */
static int test_rectangle(void)
{
    static const uint8_t rect[] =
    {
        'F','L','V','1', 1,0,0,0, 16,0,0,0, 41,0,0,0,
        65,0,0,0, 24,0,0,0, 16,0,8,0,
        1,0,0, 2,6,0, 2,0,14, 2,5,0, 4
    };
    fl_font font;
    CHECK(fl_open(&font, rect, sizeof(rect)) == FL_OK);
    fl_draw_buffers b = {&ws, edges, CAP, NULL, 0};
    const fl_point pen = {16 * FL_ONE, 16 * FL_ONE};
    fl_draw_info info;
    fill(actual);
    fill(expected);
    CHECK(fl_draw_transformed_rgb565(&font, 65, 16, pen, 128, &b, WIDTH, HEIGHT,
                                     actual, STRIDE, FG, &info, 0, 32768) == FL_OK);
    CHECK(info.advance == 8 * FL_ONE);
    for(unsigned y = 16; y < 19; ++y)
    {
        for(unsigned x = 16; x < 23; ++x)
        {
            expected[y * STRIDE + x] = FG;
        }
    }
    CHECK(!memcmp(actual, expected, sizeof(actual)));

    /* Rotate by atan2(4,3). Independent expectations use signed nearest division. */
    const int32_t c = 19661, s = 26214;
    const int32_t x[] = {0,3,3,0}, y[] = {0,0,-7,-7};
    fl_point p[4];
    for(unsigned i = 0; i < 4; ++i)
    {
        int32_t dx = x[i] * c - y[i] * s;
        int32_t dy = x[i] * s + y[i] * c;
        p[i].x = pen.x + (dx + (dx < 0 ? -4 : 4)) / 8;
        p[i].y = pen.y + (dy + (dy < 0 ? -4 : 4)) / 8;
    }
    fl_edge contour[4];
    for(unsigned i = 0; i < 4; ++i)
    {
        CHECK(fl_edge_store(&contour[i],p[i],p[(i + 1) % 4]) == FL_OK);
    }
    fl_shape shape = {contour, 4, 8 * FL_ONE, 4};
    fill(expected);
    fill(actual);
    CHECK(fl_raster_rgb565(&shape, &ws, WIDTH, HEIGHT, expected, STRIDE, FG) == FL_OK);
    CHECK(fl_draw_transformed_rgb565(&font, 65, 16, pen, 128, &b, WIDTH, HEIGHT,
                                     actual, STRIDE, FG, NULL, c, s) == FL_OK);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    CHECK(fl_draw_transformed_rgb565(&font, 65, 16, pen, 128, &b, WIDTH, HEIGHT,
                                     actual, STRIDE, FG, NULL, 0, 0) == FL_ARGUMENT);
    CHECK(fl_draw_transformed_rgb565(&font, 65, 16, pen, 128, &b, WIDTH, HEIGHT,
                                     actual, STRIDE, FG, NULL, -32769, 1) == FL_ARGUMENT);
    const fl_point far = {INT32_MAX, INT32_MIN};
    CHECK(fl_draw_transformed_rgb565(&font, 65, 16, far, 128, &b, WIDTH, HEIGHT,
                                     actual, STRIDE, FG, NULL, c, s) == FL_RANGE);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    return 0;
}

static int test_bands(void)
{
    static const int32_t angles[][2] = {
        {32768,0}, {0,32768}, {-32768,0}, {0,-32768}, {23170,23170}, {19661,-26214}
    };
    static const uint16_t capacities[] = {0, 1, 16, 64, 128, 256, 512, CAP};
    /* Includes negative pen coordinates, fractional translation and edge clipping. */
    static const fl_point pens[] = {
        {35 * FL_ONE + 891, 40 * FL_ONE + 577}, {-4 * FL_ONE, 8 * FL_ONE + 99},
        {66 * FL_ONE - 1, 85 * FL_ONE}
    };
    fl_font font;
    CHECK(fl4_open(&font, fixture, sizeof(fixture)) == FL_OK);
    unsigned tested = 0, split = 0, streamed = 0;
    for(uint32_t i = 0; i < font.count; ++i)
    {
        uint32_t cp = fl4_code(&font, i);
        for(unsigned j = 0; j < sizeof(pens) / sizeof(*pens); ++j)
        {
            fl_point pen = pens[j];
            uint16_t px = (uint16_t)(32 + j * 16);
            for(unsigned k = 0; k < sizeof(angles) / sizeof(*angles); ++k)
            {
                int32_t c = angles[k][0], s = angles[k][1];
                fl_draw_buffers b = {&ws, edges, CAP, scratch, sizeof(scratch)};
                fl_draw_info ref;
                fill(expected);
                int rc = k == 0 ?
                    fl_draw_rgb565(&font, cp, px, pen, 128, &b, WIDTH, HEIGHT,
                                   expected, STRIDE, FG, &ref) :
                    fl_draw_transformed_rgb565(&font, cp, px, pen, 128, &b, WIDTH, HEIGHT,
                                               expected, STRIDE, FG, &ref, c, s);
                CHECK(rc == FL_OK && ref.bands == 1 && ref.prepares == 1);
                for(unsigned n = 0; n < sizeof(capacities) / sizeof(*capacities); ++n)
                {
                    b.capacity = capacities[n];
                    b.edges = b.capacity ? edges : NULL;
                    fl_draw_info info;
                    fill(actual);
                    CHECK(fl_draw_transformed_rgb565(&font, cp, px, pen, 128, &b, WIDTH, HEIGHT,
                                                     actual, STRIDE, FG, &info, c, s) == FL_OK);
                    CHECK(info.advance == ref.advance && info.glyph_bytes == ref.glyph_bytes);
                    CHECK(info.peak_edges <= b.capacity && !memcmp(actual, expected, sizeof(actual)));
                    ++tested;
                    if(b.capacity && info.bands > 1) ++split;
                    if(b.capacity && info.stream_rows) ++streamed;
                }
            }
        }
    }
    CHECK(split && streamed);
    printf("transform passed=%u split=%u stream=%u\n", tested, split, streamed);
    return 0;
}

int main(void)
{
    fl_probe_report report;
    CHECK(test_scale() == 0);
    CHECK(fl_probe_run(&report) == FL_OK && report.passed == 8);
    CHECK(test_rectangle() == 0);
    CHECK(test_bands() == 0);
    return 0;
}
