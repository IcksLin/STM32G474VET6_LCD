#include "fontlab_mcu.h"
#include "outline_math.h"

int fl_mcu_init(fl_mcu *ctx, const void *flc4, size_t size, const fl_draw_buffers *buffers)
{
    if (!ctx || !buffers || !buffers->ws || !buffers->scratch ||
        (buffers->capacity && !buffers->edges)) return FL_ARGUMENT;
    if (buffers->scratch_size < 28) return FL_CAPACITY;
    fl_font font;
    int rc = fl4_open(&font, flc4, size);
    if (rc) return rc;
    ctx->font = font;
    ctx->buffers = *buffers;
    return FL_OK;
}

fl_text_style fl_mcu_style(uint16_t ppem, uint16_t color)
{
    return (fl_text_style){ppem, color, FL_ONE / 32, 32768, 0, 0};
}

static int scalar(uint32_t cp)
{
    return cp <= 0x10ffff && (cp < 0xd800 || cp > 0xdfff);
}

/* Consume continuation bytes one at a time: a truncated string ends at its
 * first NUL, so even a four-byte lead at the end cannot read past the buffer. */
static unsigned next_utf8(const unsigned char *s, uint32_t *cp)
{
    unsigned lead = *s;
    if (lead < 0x80) {
        *cp = lead;
        return 1;
    }
    if (lead < 0xc2 || lead > 0xf4) return 0;
    unsigned n = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
    uint32_t v = lead & (0x7fu >> n);
    for (unsigned i = 1; i < n; ++i) {
        if ((s[i] & 0xc0) != 0x80) return 0;
        v = (v << 6) | (s[i] & 63);
    }
    if (!scalar(v) || (n == 3 && v < 0x800) || (n == 4 && v < 0x10000)) return 0;
    *cp = v;
    return n;
}

static int valid_style(const fl_mcu *ctx, const fl_text_style *s)
{
    return ctx && ctx->font.bytes && s && s->ppem && s->ppem <= 1024 &&
           s->tolerance && s->tolerance <= FL_ONE && scalar(s->fallback) &&
           s->cos_q15 >= -32768 && s->cos_q15 <= 32768 &&
           s->sin_q15 >= -32768 && s->sin_q15 <= 32768 && (s->cos_q15 || s->sin_q15);
}

static int valid_surface(const fl_surface565 *dst)
{
    return dst && dst->pixels && dst->width && dst->height && dst->stride >= dst->width &&
           (uint64_t)(dst->height - 1u) * dst->stride + dst->width <= SIZE_MAX / sizeof(uint16_t);
}

/* fl4_extract emits exactly one FLC2 record at offset 24. Read its little-endian
 * metrics without an alignment assumption. Use the same scaling as outline.c. */
static int64_t advance(const fl_font *single, uint16_t ppem)
{
    const uint8_t *p = single->bytes + 24;
    uint16_t em = p[0] | (uint16_t)p[1] << 8;
    int32_t a = p[2] | (uint16_t)p[3] << 8;
    if (a >= 32768) a -= 65536;
    return fl_scaled(a, fl_make_factor(ppem, em));
}

/* Accumulate on the unrotated baseline. Project once per glyph to avoid
 * accumulating the rounding error of individual rotated advances. */
static int64_t project(int32_t distance, int32_t direction)
{
    int64_t q = (int64_t)distance * direction;
    return (q + (q < 0 ? -16384 : 16384)) / 32768;
}

static int paint(const fl_mcu *ctx, const fl_font *single, uint32_t cp, const fl_surface565 *dst,
                 int32_t x, int32_t y, const fl_text_style *s, fl_text_result *r)
{
    int64_t bx = (int64_t)x * FL_ONE + project(r->advance_q12, s->cos_q15);
    int64_t by = (int64_t)y * FL_ONE + project(r->advance_q12, s->sin_q15);
    if (bx > INT32_MAX || by > INT32_MAX ||
        bx - (int64_t)(dst->width - 1) * FL_ONE < INT32_MIN ||
        by - (int64_t)(dst->height - 1) * FL_ONE < INT32_MIN) return FL_RANGE;

    /* Each tile has its own local Q12 origin. Preserve the caller's physical
     * row stride, even at a partial tile. No intermediate pixel buffer. */
    fl_draw_buffers b = ctx->buffers;
    b.scratch = NULL; /* The extracted glyph now owns this region. */
    b.scratch_size = 0;
    uint16_t peak = r->peak_edges;
    for (uint32_t top = 0; top < dst->height; top += FL_SIDE) {
        uint32_t h = dst->height - top;
        if (h > FL_SIDE) h = FL_SIDE;
        for (uint32_t left = 0; left < dst->width; left += FL_SIDE) {
            uint32_t w = dst->width - left;
            if (w > FL_SIDE) w = FL_SIDE;
            fl_point origin = {(int32_t)(bx - (int64_t)left * FL_ONE),
                               (int32_t)(by - (int64_t)top * FL_ONE)};
            fl_draw_info info;
            int rc = fl_draw_transformed_rgb565(single, cp, s->ppem, origin, s->tolerance, &b,
                         (uint16_t)w, (uint16_t)h, dst->pixels + (size_t)top * dst->stride + left,
                         dst->stride, s->color, &info, s->cos_q15, s->sin_q15);
            if (rc) return rc;
            if (info.peak_edges > peak) peak = info.peak_edges;
        }
    }
    r->peak_edges = peak;
    return FL_OK;
}

static int glyph(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t y,
                 const fl_text_style *s, uint32_t cp, fl_text_result *r)
{
    const fl_draw_buffers *b = &ctx->buffers;
    fl_font single;
    int rc = fl4_extract(&ctx->font, cp, b->scratch, b->scratch_size, &single);
    if (rc == FL_MISSING && s->fallback && s->fallback != cp) {
        cp = s->fallback;
        rc = fl4_extract(&ctx->font, cp, b->scratch, b->scratch_size, &single);
    }
    if (rc) return rc;
    int64_t step = advance(&single, s->ppem);
    int64_t next = step + r->advance_q12;
    if (step < -(1L << 27) || step > (1L << 27) ||
        next < INT32_MIN || next > INT32_MAX) return FL_RANGE;
    if (dst) {
        rc = paint(ctx, &single, cp, dst, x, y, s, r);
        if (rc) return rc;
    }
    r->advance_q12 = (int32_t)next;
    ++r->glyphs;
    return FL_OK;
}

static int line(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t y,
                const fl_text_style *s, const char *text, fl_text_result *r)
{
    if (!valid_style(ctx, s) || !text) return FL_ARGUMENT;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        uint32_t cp;
        unsigned n = next_utf8(p, &cp);
        if (!n) return FL_FORMAT;
        int rc = glyph(ctx, dst, x, y, s, cp, r);
        if (rc) return rc;
        p += n;
        r->bytes += n;
    }
    return FL_OK;
}

int fl_mcu_measure_utf8(const fl_mcu *ctx, const fl_text_style *style, const char *text,
                        fl_text_result *result)
{
    if (!result) return FL_ARGUMENT;
    *result = (fl_text_result){0};
    return line(ctx, NULL, 0, 0, style, text, result);
}

int fl_mcu_draw_utf8(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t baseline_y,
                     const fl_text_style *style, const char *text, fl_text_result *result)
{
    fl_text_result r = {0};
    int rc = valid_surface(dst) ? line(ctx, dst, x, baseline_y, style, text, &r) : FL_ARGUMENT;
    if (result) *result = r;
    return rc;
}

int fl_mcu_draw_glyph(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t baseline_y,
                      const fl_text_style *style, uint32_t codepoint, fl_text_result *result)
{
    fl_text_result r = {0};
    int rc = valid_surface(dst) && valid_style(ctx, style) && scalar(codepoint)
           ? glyph(ctx, dst, x, baseline_y, style, codepoint, &r) : FL_ARGUMENT;
    if (result) *result = r;
    return rc;
}
