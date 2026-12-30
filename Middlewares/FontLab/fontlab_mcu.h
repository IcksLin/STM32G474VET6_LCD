#ifndef FONTLAB_MCU_H
#define FONTLAB_MCU_H

/* Portable C99 interface. Compile the library as C, including when called from C++. */
#ifdef __cplusplus
extern "C" {
#endif

#include "flc4.h"
#include "serial_draw.h"
#include "blend.h"

#define FL_MCU_VERSION "0.2.0"

typedef struct {
    fl_font font;             /* Read-only FLC4 view, normally in Flash. */
    fl_draw_buffers buffers;  /* Borrowed storage, exclusive during each call. */
} fl_mcu;

typedef struct {
    uint16_t *pixels;         /* Native RGB565. The previous contents are the background. */
    uint16_t width, height;   /* Visible area, pixels. Larger surfaces are tiled. */
    uint32_t stride;          /* Pixels per row, >= width. */
} fl_surface565;

typedef struct {
    uint16_t ppem, color;     /* 1..1024 pixels per em, RGB565 ink. */
    uint16_t tolerance;       /* Q12, 1..FL_ONE. */
    int32_t cos_q15, sin_q15; /* Each -32768..32768, clockwise on a y-down surface. */
    uint32_t fallback;        /* 0 = stop at FL_MISSING, otherwise retry this scalar once. */
} fl_text_style;

typedef struct {
    int32_t advance_q12;      /* Signed baseline advance, before rotation. Not an ink box. */
    size_t glyphs, bytes;     /* Completed glyphs and UTF-8 bytes. Single glyph has 0 bytes. */
    uint16_t peak_edges;      /* Largest successful band. Zero for measurement. */
} fl_text_result;

/* Open once. The font and backing buffers must outlive the context, the descriptor
 * itself is copied. Init failure leaves the context unchanged. No heap or deinit. */
int fl_mcu_init(fl_mcu *ctx, const void *flc4, size_t size, const fl_draw_buffers *buffers);

/* Upright, 1/32 px tolerance, strict missing-glyph handling. */
fl_text_style fl_mcu_style(uint16_t ppem, uint16_t color);

/* Single-line, NUL-terminated UTF-8. No shaping, bidi, kerning or line breaks.
 * x and baseline_y are signed pixel coordinates relative to the surface.
 * Calls are synchronous and never submit a display transfer. The surface requires
 * at least (height-1)*stride+width uint16_t elements. Keep input, output, context
 * and work buffers disjoint. On error, completed glyphs are not rolled back.
 * result is optional for drawing and records the completed prefix on failure.
 * All functions except fl_mcu_style return FL_OK or a negative fontlab.h code. */
int fl_mcu_draw_utf8(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t baseline_y,
                     const fl_text_style *style, const char *text, fl_text_result *result);
int fl_mcu_measure_utf8(const fl_mcu *ctx, const fl_text_style *style, const char *text,
                        fl_text_result *result);
int fl_mcu_draw_glyph(const fl_mcu *ctx, const fl_surface565 *dst, int32_t x, int32_t baseline_y,
                      const fl_text_style *style, uint32_t codepoint, fl_text_result *result);

#ifdef __cplusplus
}
#endif
#endif
