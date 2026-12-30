/* Portable API regression with the bundled FLC4 subset. Build as a host test. */
#include "fontlab_mcu.h"
#include "font_data.h"
#include <stdio.h>
#include <string.h>

#if FL_SIDE < 96
#error This test needs FL_SIDE >= 96
#endif

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "%s:%d: %s\n", \
    __FILE__, __LINE__, #expr); return 1; } } while (0)

/* Include a complete guard row above/below the target and padding on both sides.
 * Limit the host fixture size even if an application uses an unusually large tile. */
enum {
    TILE = FL_SIDE <= 1024 ? FL_SIDE : 128, W = TILE + 13, H = TILE + 17,
    STRIDE = W + 7, OFFSET = STRIDE + 3, N = STRIDE * (H + 2), CAP = 256
};
static uint16_t actual[N], expected[N];
static fl_workspace ws;
static fl_edge edges[CAP];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];
static const fl_draw_buffers buffers = {&ws, edges, CAP, scratch, sizeof(scratch)};
static const fl_surface565 small = {actual + OFFSET, 96, 80, STRIDE};
static const fl_surface565 large = {actual + OFFSET, W, H, STRIDE};
static const char mixed[] = "A\xe4\xb8\xad" "B"; /* A, U+4E2D, B */

static void reset(void)
{
    for (size_t i = 0; i < N; ++i) actual[i] = expected[i] = (uint16_t)(40503u * i + 0x1234u);
}

static int32_t offset(int32_t advance, int32_t direction)
{
    int64_t v = (int64_t)advance * direction;
    return (int32_t)(v < 0 ? -((-v + 16384) / 32768) : (v + 16384) / 32768);
}

/* Build the expected image from explicit code points with the existing FLC4
 * drawing API. In particular, do not reuse the SDK's decoder or text metrics. */
static int reference(const fl_mcu *ctx, const fl_surface565 *dst, int x, int y,
                     const fl_text_style *s, const uint32_t *cp, size_t count,
                     fl_text_result *r)
{
    *r = (fl_text_result){0};
    for (size_t i = 0; i < count; ++i) {
        fl_draw_info info = {0};
        for (int top = 0; top < dst->height; top += FL_SIDE) {
            int h = dst->height - top;
            if (h > FL_SIDE) h = FL_SIDE;
            for (int left = 0; left < dst->width; left += FL_SIDE) {
                int w = dst->width - left;
                if (w > FL_SIDE) w = FL_SIDE;
                fl_point pen = {(x - left) * FL_ONE + offset(r->advance_q12, s->cos_q15),
                                (y - top) * FL_ONE + offset(r->advance_q12, s->sin_q15)};
                CHECK(fl_draw_transformed_rgb565(&ctx->font, cp[i], s->ppem, pen, s->tolerance,
                      &buffers, (uint16_t)w, (uint16_t)h, expected + OFFSET + top * STRIDE + left,
                      STRIDE, s->color, &info, s->cos_q15, s->sin_q15) == FL_OK);
                if (info.peak_edges > r->peak_edges) r->peak_edges = info.peak_edges;
            }
        }
        r->advance_q12 += info.advance;
        ++r->glyphs;
    }
    return 0;
}

static int text(const fl_mcu *ctx)
{
    static const uint32_t cps[] = {'A', 0x4e2d, 'B'};
    static const int poses[][4] = {
        {3, 28, 32768, 0}, {-9, 10, 32768, 0}, {61, 86, 32768, 0},
        {17, 5, 0, 32768}, {23, 54, 19661, -26214}, {80, 30, -32768, 0}
    };
    fl_text_style s = fl_mcu_style(27, 0xfde0);
    CHECK(s.ppem == 27 && s.color == 0xfde0 && s.tolerance == FL_ONE / 32);
    CHECK(s.cos_q15 == 32768 && !s.sin_q15 && !s.fallback);
    fl_text_result r, m, ref;
    for (size_t i = 0; i < sizeof(poses) / sizeof(*poses); ++i) {
        reset();
        int x = poses[i][0], y = poses[i][1];
        s.cos_q15 = poses[i][2];
        s.sin_q15 = poses[i][3];
        CHECK(fl_mcu_measure_utf8(ctx, &s, mixed, &m) == FL_OK);
        CHECK(m.bytes == 5 && m.glyphs == 3 && !m.peak_edges);
        CHECK(reference(ctx, &small, x, y, &s, cps, 3, &ref) == 0);
        CHECK(m.advance_q12 == ref.advance_q12);
        CHECK(fl_mcu_draw_utf8(ctx, &small, x, y, &s, mixed, &r) == FL_OK);
        CHECK(r.bytes == m.bytes && r.glyphs == m.glyphs && r.advance_q12 == m.advance_q12);
        CHECK(r.peak_edges == ref.peak_edges && !memcmp(actual, expected, sizeof(actual)));
    }
    reset();
    s = fl_mcu_style(32, 0x7ff0);
    CHECK(reference(ctx, &large, TILE - 15, TILE + 10, &s, cps + 1, 1, &ref) == 0);
    CHECK(fl_mcu_draw_glyph(ctx, &large, TILE - 15, TILE + 10, &s, cps[1], &r) == FL_OK);
    CHECK(r.advance_q12 == ref.advance_q12 && r.glyphs == 1 && !r.bytes);
    CHECK(r.peak_edges == ref.peak_edges && !memcmp(actual, expected, sizeof(actual)));

    fl_draw_buffers b = buffers;
    b.edges = NULL;
    b.capacity = 0;
    fl_mcu stream;
    CHECK(fl_mcu_init(&stream, fb_font_data, fb_font_size, &b) == FL_OK);
    reset();
    CHECK(reference(ctx, &small, 1, 38, &s, cps, 3, &ref) == 0);
    CHECK(fl_mcu_draw_utf8(&stream, &small, 1, 38, &s, mixed, &r) == FL_OK);
    CHECK(r.advance_q12 == ref.advance_q12 && !r.peak_edges);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    return 0;
}

static int decoding(const fl_mcu *ctx)
{
    static const char *const bad[] = {
        "A\x80", "A\xc0\x80", "A\xe0\x80\x80", "A\xed\xa0\x80", "A\xf0\x80\x80\x80",
        "A\xf4\x90\x80\x80", "A\xf5\x80\x80\x80", "A\xc2", "A\xe4\xb8", "A\xf0\x90\x80", "A\xc2!"
    };
    const uint32_t cps[] = {'A', '?', '?'};
    const char missing[] = "A\xc2\xa2\xf0\x9f\x98\x80"; /* cent sign and grinning face */
    fl_text_style s = fl_mcu_style(24, 0xffff);
    fl_text_result m, r, ref;
    reset();
    CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 26, &s, "", &r) == FL_OK);
    CHECK(!r.glyphs && !r.bytes && !r.advance_q12 && !r.peak_edges);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    CHECK(reference(ctx, &small, 0, 26, &s, cps, 1, &ref) == 0);
    CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 26, &s, missing, &r) == FL_MISSING);
    CHECK(r.glyphs == 1 && r.bytes == 1 && r.advance_q12 == ref.advance_q12);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    s.fallback = '?';
    reset();
    CHECK(reference(ctx, &small, 0, 26, &s, cps, 3, &ref) == 0);
    CHECK(fl_mcu_measure_utf8(ctx, &s, missing, &m) == FL_OK);
    CHECK(m.glyphs == 3 && m.bytes == 7 && m.advance_q12 == ref.advance_q12);
    CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 26, &s, missing, NULL) == FL_OK);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        reset();
        CHECK(reference(ctx, &small, 0, 26, &s, cps, 1, &ref) == 0);
        CHECK(fl_mcu_measure_utf8(ctx, &s, bad[i], &m) == FL_FORMAT);
        CHECK(m.glyphs == 1 && m.bytes == 1 && m.advance_q12 == ref.advance_q12);
        CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 26, &s, bad[i], &r) == FL_FORMAT);
        CHECK(r.glyphs == 1 && r.bytes == 1 && r.advance_q12 == m.advance_q12);
        CHECK(r.peak_edges == ref.peak_edges && !memcmp(actual, expected, sizeof(actual)));
    }
    return 0;
}

static int errors(fl_mcu *ctx)
{
    fl_text_style s = fl_mcu_style(24, 0x07ff);
    fl_text_result r;
    fl_draw_buffers b = buffers;
    reset();
    b.scratch_size = 27;
    CHECK(fl_mcu_init(ctx, fb_font_data, fb_font_size, &b) == FL_CAPACITY);
    CHECK(fl_mcu_init(ctx, fb_font_data, fb_font_size - 1, &buffers) == FL_FORMAT);
    CHECK(fl_mcu_measure_utf8(ctx, &s, mixed, &r) == FL_OK); /* failed init left ctx usable */
    CHECK(fl_mcu_draw_glyph(ctx, &small, 0, 24, &s, 0xd800, NULL) == FL_ARGUMENT);
    CHECK(fl_mcu_draw_glyph(ctx, &small, INT32_MAX, 24, &s, 'A', NULL) == FL_RANGE);
    fl_surface565 invalid = small;
    invalid.stride = invalid.width - 1u;
    CHECK(fl_mcu_draw_utf8(ctx, &invalid, 0, 24, &s, mixed, NULL) == FL_ARGUMENT);
    CHECK(fl_mcu_measure_utf8(ctx, &s, mixed, NULL) == FL_ARGUMENT);
    s.cos_q15 = 0;
    CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 24, &s, mixed, NULL) == FL_ARGUMENT);
    s.cos_q15 = 32768;
    b.scratch_size = 28;
    CHECK(fl_mcu_init(ctx, fb_font_data, fb_font_size, &b) == FL_OK);
    CHECK(fl_mcu_draw_utf8(ctx, &small, 0, 24, &s, mixed, &r) == FL_CAPACITY);
    CHECK(!r.glyphs && !r.bytes && !r.advance_q12);
    CHECK(!memcmp(actual, expected, sizeof(actual)));
    return 0;
}

int main(void)
{
    fl_mcu ctx;
    CHECK(fl_mcu_init(&ctx, fb_font_data, fb_font_size, &buffers) == FL_OK);
    CHECK(ctx.font.count == FB_FONT_GLYPHS);
    CHECK(text(&ctx) == 0);
    CHECK(decoding(&ctx) == 0);
    CHECK(errors(&ctx) == 0);
    puts("FontLab MCU: UTF-8, metrics, rotation, tiles and error handling passed");
    return 0;
}
