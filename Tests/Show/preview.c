/* Host-only LCD sink. Stream consecutive native frames without a DMA driver. */
#include "show_ui.h"
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

enum { FPS = 30, HEIGHT = 240 };
static uint16_t lcd[FB_WIDTH * HEIGHT];
_Static_assert(HEIGHT % MV_ROWS == 0 && HEIGHT % FB_ROWS == 0, "whole strips required");

static int emit_frame(void)
{
    const uint16_t one = 1;
    if (!*(const unsigned char *)&one) {
        for (unsigned i = 0; i < FB_WIDTH * HEIGHT; ++i)
            lcd[i] = (uint16_t)((lcd[i] << 8) | (lcd[i] >> 8));
    }
    return fwrite(lcd, sizeof lcd, 1, stdout) == 1 ? 0 : 1;
}

static int menu_frame(unsigned selected, unsigned ms)
{
    uint16_t *page = show_mem.bench.page[0];
    for (int top = 0; top < HEIGHT; top += FB_ROWS) {
        int rc = Menu_Panel(selected, ms, top, page);
        if (rc) {
            fprintf(stderr, "Menu %u at y=%d failed (%d)\n", selected, top, rc);
            return 1;
        }
        memcpy(lcd + top * FB_WIDTH, page, FB_PIXELS * sizeof(*page));
    }
    return emit_frame();
}

static int film_frame(unsigned chapter, unsigned ms)
{
    uint16_t *source = show_mem.mv.half[0];
    Film_Render(chapter, ms, source, show_mem.mv.work);
    const Shot shot = {.chapter = chapter, .ms = ms, .fps10 = 0, .src = source};
    for (int y = 0; y < HEIGHT; y += MV_ROWS) {
        uint16_t *strip = show_mem.mv.strips[0];
        Film_Strip(&shot, y, strip);
        memcpy(lcd + y * FB_WIDTH, strip, MV_ROWS * FB_WIDTH * sizeof(*strip));
    }
    return emit_frame();
}

int main(int argc, char **argv)
{
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) return 1;
#endif
    if (argc == 2 && !strcmp(argv[1], "--movie")) {
        for (unsigned chapter = 0; chapter < MV_CHAPTERS; ++chapter) {
            for (unsigned i = 0; i < MV_PERIOD * FPS / 1000; ++i) {
                if (film_frame(chapter, i * 1000 / FPS)) return 1;
            }
        }
    } else if (argc == 1) {
        static const unsigned menu_ms[ITEMS] = {0, 1440, 0};
        static const unsigned shot_ms[MV_CHAPTERS] = {900, 5800, 1000, 3222, 4510, 3533};
        Navigation nav = {.mode = HOME};
        for (unsigned i = 0; i < ITEMS; ++i) {
            if (nav.cursor != i || menu_frame(nav.cursor, menu_ms[i])) return 1;
            Navigate(&nav, NEXT);
        }
        for (unsigned i = 0; i < MV_CHAPTERS; ++i)
            if (film_frame(i, shot_ms[i])) return 1;
    } else {
        fprintf(stderr, "Usage: preview [--movie] > frames.rgb565\n");
        return 2;
    }
    return fflush(stdout) != 0;
}
