/* C99. On an MCU, call example_init once, then example_draw on a writable
 * RGB565 background. The application owns the buffer and submits the update. */
#include "fontlab_mcu.h"
#include "font_data.h"

static fl_mcu renderer;
static fl_workspace workspace;
static fl_edge edges[256];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];

int example_init(void)
{
    const fl_draw_buffers buffers = {&workspace, edges, 256, scratch, sizeof scratch};
    return fl_mcu_init(&renderer, fb_font_data, fb_font_size, &buffers);
}

int example_draw(uint16_t *pixels, uint16_t width, uint16_t height, uint32_t stride)
{
    const fl_surface565 dst = {pixels, width, height, stride};
    fl_text_style style = fl_mcu_style(28, 0xffff);
    const char *title = "你好，世界！";
    fl_text_result metrics;
    int rc = fl_mcu_measure_utf8(&renderer, &style, title, &metrics);
    if (rc) return rc;
    int32_t x = ((int32_t)width - metrics.advance_q12 / FL_ONE) / 2;
    rc = fl_mcu_draw_utf8(&renderer, &dst, x, 34, &style, title, NULL);
    if (rc) return rc;

    style = fl_mcu_style(16, 0x5f59);
    rc = fl_mcu_draw_utf8(&renderer, &dst, 16, 64, &style, "FontLab MCU  /  RGB565", NULL);
    if (rc) return rc;
    style = fl_mcu_style(25, 0xfde0);
    style.cos_q15 = 31651;  /* 15 degrees clockwise */
    style.sin_q15 = 8481;
    return fl_mcu_draw_glyph(&renderer, &dst, (int32_t)width - 45, 63, &style, 0x5b57, NULL);
}

#ifdef FONTLAB_HOST_DEMO
#include <stdio.h>
int main(void)
{
    enum { W = 280, H = 80 };
    static uint16_t pixels[W * H];
    for (size_t i = 0; i < W * H; ++i) pixels[i] = 0x0883;
    int rc = example_init();
    if (!rc) rc = example_draw(pixels, W, H, W);
    if (rc) {
        fprintf(stderr, "FontLab draw failed (%d)\n", rc);
        return 1;
    }
    FILE *out = fopen("fontlab.ppm", "wb");
    if (!out) return 1;
    fprintf(out, "P6\n%d %d\n255\n", W, H);
    for (size_t i = 0; i < W * H; ++i) {
        unsigned p = pixels[i];
        fputc((p >> 11) * 255 / 31, out);
        fputc(((p >> 5) & 63) * 255 / 63, out);
        fputc((p & 31) * 255 / 31, out);
    }
    int failed = ferror(out);
    return fclose(out) || failed;
}
#endif
