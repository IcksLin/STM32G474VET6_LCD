/* Replay framebuffer updates on the host. No STM32 HAL or simulated timings. */
#include "fb_scene.h"
#include "flc4.h"
#include "font_data.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static unsigned scene;
static uint32_t ms;
#define CHECK(expr) do { if(!(expr)) { fprintf(stderr, \
    "%s:%d scene=%u ms=%lu: %s\n", __FILE__, __LINE__, scene, (unsigned long)ms, #expr); \
    return 1; } } while (0)

typedef struct {
    uint16_t before[16], image[FB_PIXELS], after[16];
} Guarded;

static fl_workspace ws;
static FbGlyphCache cache;
static fl_edge edges[FB_POOL];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];
static FbRenderer renderer = {
    .buffers = {&ws, edges, FB_POOL, scratch, sizeof(scratch)}
};
static Guarded strip;
static uint16_t display[FB_PIXELS], reference[FB_PIXELS];
static FbHistory history;

static int intact(void)
{
    for (unsigned i = 0; i < 16; ++i) {
        if (strip.before[i] != 0xa5a5 || strip.after[i] != 0xa5a5) return 0;
    }
    return 1;
}

/* Write RGB888 bytes to a host-only image for check.py, independent of CPU endianness. */
static int write_strip(FILE *fp, const uint16_t *pixels)
{
    for (unsigned y = 0; y < FB_ROWS; ++y) {
        uint8_t row[3 * FB_WIDTH];
        for (unsigned x = 0; x < FB_WIDTH; ++x) {
            uint16_t p = *pixels++;
            row[3*x]     = (uint8_t)(((p >> 11) * 255 + 15) / 31);
            row[3*x + 1] = (uint8_t)((((p >> 5) & 63) * 255 + 31) / 63);
            row[3*x + 2] = (uint8_t)(((p & 31) * 255 + 15) / 31);
        }
        CHECK(fwrite(row, 1, sizeof(row), fp) == sizeof(row));
    }
    return 0;
}

static int preview(FILE *fp)
{
    FbHud example;
    CHECK(scanf("%" SCNu32 " %" SCNu32 " %" SCNu32 " %" SCNu32 " %" SCNu32 " %" SCNu32 " %" SCNu32,
                &example.fps10,&example.draw100,&example.dma100,&example.p95100,
                &example.ram10,&example.cache10,&example.pool10) == 7);
    CHECK(fb_header(&renderer, strip.image, scene, &example, 1) == FL_OK && intact());
    CHECK(write_strip(fp, strip.image) == 0);
    CHECK(write_strip(fp, display) == 0);
    CHECK(fb_footer(&renderer, strip.image, scene, &example, 1) == FL_OK && intact());
    CHECK(write_strip(fp, strip.image) == 0);
    return 0;
}

static void patch_panel(unsigned x, unsigned y, unsigned w, unsigned h)
{
    for (unsigned r=y; r<y+h; r++)
        memcpy(display+r*FB_WIDTH+x,reference+r*FB_WIDTH+x,w*sizeof(*display));
}

static int check_ram(void)
{
    static const uint32_t samples[] = {0, 250, 500, 900, 962, 980, 1000, UINT32_MAX};
    FbHud hud = {638, 514, 878, 1675, 0, 0, 0};
    CHECK(fb_footer(&renderer, strip.image, scene, &hud, 1) == FL_OK && intact());
    uint16_t track = strip.image[10*FB_WIDTH+81];
    for (unsigned i=0; i<sizeof(samples)/sizeof(*samples); ++i) {
        hud.ram10 = hud.cache10 = hud.pool10 = samples[i];
        const FbHud fresh = {.ram10=hud.ram10};
        CHECK(fb_header(&renderer, display, scene, &fresh, 1) == FL_OK);
        CHECK(fb_header(&renderer, reference, scene, &hud, 0) == FL_OK);
        patch_panel(149,9,86,28);
        CHECK(fb_header(&renderer, strip.image, scene, &hud, 1) == FL_OK && intact());
        CHECK(!memcmp(display,strip.image,sizeof(display)));
        CHECK(fb_footer(&renderer, display, scene, &fresh, 1) == FL_OK);
        CHECK(fb_footer(&renderer, reference, scene, &hud, 0) == FL_OK);
        patch_panel(14,17,252,18);
        patch_panel(14,51,252,25);
        CHECK(fb_footer(&renderer, strip.image, scene, &hud, 1) == FL_OK && intact());
        CHECK(!memcmp(display,strip.image,sizeof(display)));
        unsigned filled = hud.ram10>=1000 ? 128 : (128*hud.ram10+500)/1000;
        for (unsigned x=0; x<128; ++x)
            CHECK((strip.image[10*FB_WIDTH+81+x]!=track) == (x<filled));
        filled = hud.cache10>=1000 ? 32 : (32*hud.cache10+500)/1000;
        for (unsigned x=0; x<32; ++x) {
            CHECK((strip.image[25*FB_WIDTH+59+x]!=track) == (x<filled));
            CHECK((strip.image[25*FB_WIDTH+189+x]!=track) == (x<filled));
        }
    }
    return 0;
}

static int replay(const FbFrame *frame)
{
    CHECK(frame->count <= FB_RECTS);
    unsigned pixels = 0;
    for (unsigned i = 0; i < frame->count; ++i) {
        const FbRect *p = &frame->rect[i];
        CHECK(p->w && p->h && p->x + p->w <= FB_WIDTH && p->y + p->h <= FB_ROWS);
        unsigned offset = p->offset;
        CHECK(offset < FB_PIXELS && offset + p->w * p->h <= FB_PIXELS);
        for (unsigned j = 0; j < p->h; ++j) {
            memcpy(display + (p->y+j)*FB_WIDTH + p->x, strip.image + offset,
                   p->w * sizeof(*display));
            offset += p->w;
            pixels += p->w;
        }
    }
    CHECK(pixels == frame->pixels);
    CHECK(!memcmp(reference, display, sizeof(display)));
    return 0;
}

static int run_scene(FILE *fp)
{
    /* Keep the previous scene's history to cover a transition without invalidation.
       Also force a full repaint midway, then check one repeated timestamp. */
    enum { STEPS = 100 };
    static const unsigned capture[FB_SCENES] = {96, 2, 11, 97, 40};
    unsigned changed = 0, partial = 0, glyphs = 0, min_pool = FB_POOL, max_pool = 0;
    for (unsigned i = 0; i <= STEPS; ++i) {
        ms = i * FB_DURATION_MS / STEPS;
        if (i == STEPS) --ms;
        if (i == 76) ms = 75 * FB_DURATION_MS / STEPS;
        int invalidate = (!scene && !i) || i == 50;
        FbFrame frame;
        memset(strip.image, (i & 1u) ? 0xa5 : 0x5a, sizeof(strip.image));
        renderer.cache = &cache;
        CHECK(fb_render(&renderer, strip.image, scene, ms, &frame) == FL_OK && intact());
        renderer.cache = NULL;
        FbFrame cold;
        CHECK(fb_render(&renderer, reference, scene, ms, &cold) == FL_OK);
        CHECK(!memcmp(reference,strip.image,sizeof(display)));
        CHECK(frame.glyphs && frame.prepares >= frame.glyphs);
        CHECK(frame.pool_peak && frame.pool_peak <= FB_POOL && frame.pool_peak == cold.pool_peak);
        CHECK(frame.cache_used == cache.used && cache.used <= sizeof cache.data && !cold.cache_used);
        if (frame.pool_peak < min_pool) min_pool = frame.pool_peak;
        if (frame.pool_peak > max_pool) max_pool = frame.pool_peak;
        if (i == 76) CHECK(!memcmp(strip.image, display, sizeof(display)));
        if (memcmp(strip.image, display, sizeof(display))) ++changed;
        glyphs += frame.glyphs;
        if (invalidate) memset(display, 0, sizeof(display));
        fb_pack(strip.image, &history, &frame, invalidate);
        CHECK(intact() && (!invalidate || frame.pixels == FB_PIXELS));
        CHECK(replay(&frame) == 0);
        if (frame.pixels < FB_PIXELS) ++partial;
        if (i == capture[scene]) CHECK(preview(fp) == 0);
    }
    CHECK(changed > STEPS / 2 && partial);
    printf("scene=%u frames=%u changed=%u incremental=%u glyphs=%u cache=%u B pool=%u..%u\n",
           scene, STEPS + 1, changed, partial, glyphs, cache.used, min_pool, max_pool);
    return 0;
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    CHECK(fl4_open(&renderer.font, fb_font_data, fb_font_size) == FL_OK);
    CHECK(renderer.font.count == FB_FONT_GLYPHS);
    size_t peak = 0;
    for (uint32_t i = 0; i < renderer.font.count; ++i) {
        fl_font glyph;
        uint32_t cp = fl4_code(&renderer.font, i);
        CHECK(fl4_extract(&renderer.font, cp, scratch, sizeof(scratch), &glyph) == FL_OK);
        if (peak < glyph.length) peak = glyph.length;
    }
    CHECK(peak == sizeof(scratch));
    printf("FLC4 glyphs=%lu bytes=%lu scratch=%zu\n",
           (unsigned long)renderer.font.count, (unsigned long)fb_font_size, peak);
    memset(&strip, 0xa5, sizeof(strip));
    CHECK(check_ram() == 0);
    FILE *fp = fopen(argv[1], "wb");
    CHECK(fp);
    fprintf(fp, "P6\n%u %u\n255\n", (unsigned)FB_WIDTH, 3u * FB_ROWS * FB_SCENES);
    for (scene = 0; scene < FB_SCENES; ++scene) {
        const FbHud initial = {0};
        CHECK(fb_header(&renderer, strip.image, scene, &initial, 1) == FL_OK && intact());
        CHECK(fb_footer(&renderer, strip.image, scene, &initial, 1) == FL_OK && intact());
        CHECK(run_scene(fp) == 0);
    }
    CHECK(fclose(fp) == 0);
    return 0;
}
