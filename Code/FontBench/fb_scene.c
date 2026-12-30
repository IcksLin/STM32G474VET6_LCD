/* Stateless Q12 type animation. All geometry is time-based, never frame-based. */
#include "fb_scene.h"
#include "flc4.h"
#include <string.h>

#define RGB(r,g,b) (((r)>>3<<11) | ((g)>>2<<5) | ((b)>>3))
enum {
    BG = RGB(8,17,28), WHITE = RGB(241,246,250), MUTED = RGB(159,182,201),
    LINE = RGB(45,64,81), MINT = RGB(98,242,201), SKY = RGB(110,193,255),
    GOLD = RGB(255,199,107), CORAL = RGB(255,130,112), LILAC = RGB(193,163,255)
};

static const uint16_t tint[] = {MINT, GOLD, CORAL, SKY, LILAC};
#ifdef SHOW_APP
static const uint16_t titles[][3] = {u"01",u"02",u"03",u"04",u"05"};
#else
static const uint16_t titles[][3] = {u"平移",u"旋转",u"缩放",u"流动",u"密集"};
#endif
static const char *const modes[] = {"SLIDE", "ROTATE", "SCALE", "FLOW", "DENSE"};
static const uint16_t sine[] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602, 6393, 7179,
    7962, 8739, 9512, 10278, 11039, 11793, 12539, 13279, 14010, 14732,
    15446, 16151, 16846, 17530, 18204, 18868, 19519, 20159, 20787, 21403,
    22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571,
    30852, 31113, 31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521,
    32609, 32678, 32728, 32757, 32767
};

/* One turn = 4096. Interpolate between samples so even slow motion is smooth. */
static int sn(int phase)
{
    unsigned p = (unsigned)phase & 4095u;
    unsigned x = p & 1023u;
    if (p & 1024u) x = 1024u - x;
    unsigned i = x >> 4, f = x & 15;
    int s = i == 64 ? 32768 : (int)((sine[i]*(16-f) + sine[i+1]*f + 8) >> 4);
    return (p & 2048u) ? -s : s;
}

static int min_i(int a, int b) { return a < b ? a : b; }
static int max_i(int a, int b) { return a > b ? a : b; }

static void fill(uint16_t *dst)
{
    for (unsigned i = 0; i < FB_PIXELS; i++) dst[i] = BG;
}

static void box(uint16_t *dst, int x, int y, int w, int h, uint16_t color)
{
    for (int j = y; j < y+h; j++)
        for (int i = x; i < x+w; i++) dst[j*FB_WIDTH+i] = color;
}

typedef struct {
    FbRenderer *r;
    uint16_t *dst;
    FbFrame *frame;
    int error;
} Canvas;

static const fl_font *lookup(Canvas *c, uint32_t cp, fl_font *s)
{
    const fl_font *font=&c->r->font;
    FbGlyphCache *cache=c->r->cache;
    if (!cache || !c->frame) return font;
    for (unsigned i=0;i<cache->count;i++) {
        if (cache->glyph[i].cp==cp) {
            *s=(fl_font){cache->data+cache->glyph[i].offset,cache->glyph[i].bytes,1};
            return s;
        }
    }
    if (cache->count>=sizeof(cache->glyph)/sizeof(cache->glyph[0])) return font;
    uint32_t left=sizeof(cache->data)-cache->used;
    if (left<28 || fl4_extract(font,cp,cache->data+cache->used,left,s)) return font;
    unsigned i=cache->count++;
    cache->glyph[i].cp=cp;
    cache->glyph[i].offset=cache->used;
    cache->glyph[i].bytes=s->length;
    cache->used+=s->length;
    return s;
}

/* Each draw owns a clipped local window, but stride remains the panel width. */
static int glyph(Canvas *c, uint32_t cp, int px, int xq, int yq, int angle, uint16_t ink)
{
    int x = xq / FL_ONE;
    int radius = angle ? min_i(px+4, 64) : (px*3/5+4);
    int left = max_i(0,x-radius), right = min_i(FB_WIDTH,x+radius);
    if (c->error || right <= left) return 0;
    if (c->r->upright) angle=0;  /* Match the original clip window and glyph count. */
    int cs = sn(angle+1024), ss = sn(angle);
    /* Rotate about the optical centre, not the lower-left baseline. */
    int bx = -px*2048, by = px*1556;
    fl_point origin = {xq - left*FL_ONE + (int32_t)(((int64_t)cs*bx-(int64_t)ss*by)/32768),
                       yq + (int32_t)(((int64_t)ss*bx+(int64_t)cs*by)/32768)};
    fl_draw_info info;
    fl_font single;
    c->error = fl_draw_transformed_rgb565(lookup(c,cp,&single),cp,(uint16_t)px,origin,FB_TOL,
                    &c->r->buffers,(uint16_t)(right-left),FB_ROWS,c->dst+left,
                    FB_WIDTH,ink,&info,cs,ss);
    if (c->error) return 0;
    if (c->frame) {
        c->frame->glyphs++;
        if (info.peak_edges>c->frame->pool_peak) c->frame->pool_peak=info.peak_edges;
        c->frame->split += info.bands > 1;
        c->frame->replays += info.stream_rows;
        c->frame->prepares += info.prepares;
    }
    if (c->r->service) c->r->service();
    return info.advance;
}

/* ASCII in the HUD uses the same FLC4 runtime as the moving text. */
static void caption(Canvas *c, int x, int baseline, int size, const char *text, uint16_t ink)
{
    int pen = x*FL_ONE;
    while (*text) {
        pen += glyph(c,(uint8_t)*text++,size,pen+size*2048,baseline*FL_ONE-size*1556,0,ink);
        pen += 2048;
    }
}

static void number(Canvas *c, int end, int baseline, int size, uint32_t v, int decimals, uint16_t ink)
{
    char digits[14];
    unsigned n = sizeof(digits);
    digits[--n] = 0;
    int d = 0;
    do {
        if (decimals && d == decimals) digits[--n] = '.';
        digits[--n] = (char)('0' + v%10);
        v /= 10;
        ++d;
    } while (v || d <= decimals);
    int w = d*(size*57+50)/100 + (decimals ? size/4 : 0) + d/2;
    caption(c,end-w,baseline,size,digits+n,ink);
}

int fb_header(FbRenderer *r, uint16_t *dst, unsigned scene, const FbHud *hud, int full)
{
    if (scene >= FB_SCENES) return FL_ARGUMENT;
    Canvas c = {r,dst,NULL,0};
    uint16_t color = tint[scene];
    fill(dst);
    if (hud->fps10) number(&c,232,33,28,hud->fps10,1,color);
    else caption(&c,196,31,21,"--",color);
    if (!full) return c.error;
    for (int j=0;j<16;j++) {
        box(dst,16+(15-j)/4,15+j,4,1,color);
        box(dst,23+(15-j)/4,15+j,4,1,WHITE);
    }
    caption(&c,37,31,20,"FONTLAB",WHITE);
    caption(&c,236,31,13,"FPS",MUTED);
    box(dst,14,44,252,1,LINE);
    for (int j=0;j<2;j++)
        glyph(&c,titles[scene][j],18,(23+20*j)*FL_ONE,63*FL_ONE,0,color);
    caption(&c,61,68,13,modes[scene],MUTED);
    for (unsigned j=0;j<FB_SCENES;j++)
        box(dst,180+18*j,61,14,3,scene==j ? color : LINE);
    return c.error;
}

static void pool_meter(Canvas *c, int x, const char *label, unsigned value, uint16_t ink, int ready)
{
    if (value>1000) value=1000;
    caption(c,x,30,12,label,MUTED);
    box(c->dst,x+44,23,32,5,LINE);
    if (ready) {
        box(c->dst,x+44,23,(32*value+500)/1000,5,ink);
        number(c,x+108,30,12,value,1,ink);
        caption(c,x+110,30,12,"%",ink);
    } else caption(c,x+94,30,12,"--",MUTED);
}

int fb_footer(FbRenderer *r, uint16_t *dst, unsigned scene, const FbHud *hud, int full)
{
    if (scene >= FB_SCENES) return FL_ARGUMENT;
    Canvas c = {r,dst,NULL,0};
    fill(dst);
    if (full) {
        unsigned ram = hud->ram10 > 1000 ? 1000 : hud->ram10;
        uint16_t ink = ram>=980 ? CORAL : ram>=900 ? GOLD : MINT;
        caption(&c,15,13,12,"RAM MAX",MUTED);
        box(dst,81,5,128,7,LINE);
        box(dst,81,5,(128*ram+500)/1000,7,ink);
        number(&c,251,13,13,ram,1,ink);
        caption(&c,253,13,13,"%",ink);
        caption(&c,16,47,12,"DRAW ms",MUTED);
        caption(&c,105,47,12,"DMA ms",MUTED);
        caption(&c,194,47,12,"P95 ms",MUTED);
    }
    pool_meter(&c,15,"CACHE",hud->cache10,SKY,hud->fps10);
    pool_meter(&c,145,"EDGE",hud->pool10,MINT,hud->fps10);
    box(dst,92,38,1,34,LINE);
    box(dst,181,38,1,34,LINE);
    uint32_t values[3] = {hud->draw100,hud->dma100,hud->p95100};
    for (int i=0;i<3;i++) {
        if (hud->fps10) number(&c,76+89*i,71,21,min_i(9999,values[i]),2,WHITE);
        else caption(&c,29+89*i,71,21,"--",WHITE);
    }
    return c.error;
}

int fb_render(FbRenderer *r, uint16_t *dst, unsigned scene, uint32_t ms, FbFrame *frame)
{
    if (scene >= FB_SCENES) return FL_ARGUMENT;
    *frame = (FbFrame){0};
    if (r->cache && (r->cache->scene!=scene || r->cache->source!=r->font.bytes)) {
        r->cache->used=r->cache->count=0;
        r->cache->scene=scene;
        r->cache->source=r->font.bytes;
    }
    fill(dst);
    Canvas c = {r,dst,frame,0};
    const int mid = 40*FL_ONE;
    int t = (int)(ms % FB_DURATION_MS);
    if (scene == 0 || scene == 3) {
#ifdef SHOW_APP
        static const uint16_t scroll[] = u"VECTOR/MOTION/";
        static const uint16_t wave[] = u"WAVEFORM/";
#else
        static const uint16_t scroll[] = u"春江花月夜山水风云星河流光";
        static const uint16_t wave[] = u"明月松间照清泉石上流";
#endif
        int flow = scene == 3;
        const uint16_t *s = flow ? wave : scroll;
        int n = flow ? sizeof(wave)/2-1 : sizeof(scroll)/2-1;
        int pitch = flow ? 36 : 55;
        int move = (int)((int64_t)t*n*pitch*FL_ONE / FB_DURATION_MS);
        int start = move/(pitch*FL_ONE);
        for (int i=start;i<=start+FB_WIDTH/pitch+2;i++) {
            int x = i*pitch*FL_ONE - move;
            int phase = 364*i - t*2;
            int offset = flow ? sn(phase)*2 : 0;
            int angle = flow ? sn(phase+1024)*235/32768 : 0;
            int px = flow ? 31 + sn(phase)*3/32768 : 49;
            uint16_t color = (i%5 == 1 || i%5 == 2) ? tint[scene] : WHITE;
            glyph(&c,s[i%n],px,x,mid+offset,angle,color);
        }
    } else if (scene == 1) {
#ifdef SHOW_APP
        static const uint16_t letters[] = u"SPIN";
#else
        static const uint16_t letters[] = u"风云飞舞";
#endif
        for (int i=0;i<4;i++) {
            int phase = (t*4096)/2500 + i*380;
            int turn = (i&1) ? -phase : phase;
            glyph(&c,letters[i],47,(38+i*68)*FL_ONE,mid+sn(phase)/2,
                  turn,(i==1 || i==2) ? GOLD : WHITE);
        }
    } else if (scene == 2) {
#ifdef SHOW_APP
        static const uint16_t letters[] = u"RGB";
#else
        static const uint16_t letters[] = u"日月星";
#endif
        for (int i=0;i<3;i++) {
            int phase = t*4096/2500 - 1365*i;
            int scale = 48 + 24*sn(phase)/32768;
            glyph(&c,letters[i],scale,(52+i*88)*FL_ONE+sn(phase+1024)/2,mid,0,
                  scale>=54 ? CORAL : WHITE);
        }
    } else {
#ifdef SHOW_APP
        static const uint16_t lines[][15] = {u"ABCDEFGHIJKLMN",
                                              u"OPQRSTUVWXYZ01",u"23456789+#@%&?"};
#else
        static const uint16_t lines[][15] = {u"千里江陵一日还两岸猿声啼不住",
                                               u"轻舟已过万重山大漠孤烟直长河",
                                               u"天地玄黄宇宙洪荒日月盈昃辰宿"};
#endif
        for (int row=0;row<3;row++) {
            int move = (int)((int64_t)t*(row==1 ? 240 : 168)*FL_ONE/1000);
            if (row==1) move = -move;
            int start = move/(25*FL_ONE)-1;
            for (int i=start;i<start+15;i++) {
                int x = i*25*FL_ONE - move;
                int phase = 351*i - 3*t;
                glyph(&c,lines[row][(i+84)%14],21,x,(14+row*26)*FL_ONE+sn(phase)/4,
                      sn(phase)/256,row==1 ? LILAC : WHITE);
            }
        }
    }
    if (r->cache) frame->cache_used=r->cache->used;
    return c.error;
}

/* Dirty spans use the union of previous and current ink. Packing moves only
 * towards lower addresses. The source remains intact until each row is read. */
void fb_pack(uint16_t *dst, FbHistory *history, FbFrame *frame, int invalidate)
{
    frame->count = frame->pixels = 0;
    for (int y=0;y<FB_ROWS;y+=FB_GROUP) {
        int l=FB_WIDTH, right=0, top=y+FB_GROUP, bottom=y;
        for (int j=y;j<y+FB_GROUP;j++) {
            uint16_t *row = dst + j*FB_WIDTH;
            int a=0, b=FB_WIDTH;
            while (a<b && row[a]==BG) ++a;
            while (b>a && row[b-1]==BG) --b;
            if (a==b) { a=FB_WIDTH; b=0; }
            FbSpan old=history->row[j];
            history->row[j]=(FbSpan){(uint16_t)a,(uint16_t)b};
            if (old.last) { a=min_i(a,old.first); b=max_i(b,old.last); }
            if (invalidate) { a=0; b=FB_WIDTH; }
            if (b>a) {
                l=min_i(l,a); right=max_i(right,b);
                top=min_i(top,j); bottom=j+1;
            }
        }
        if (right<=l) continue;
        /* Merge nearby runs when a single window costs at most 48 spare pixels. */
        FbRect *p = frame->count ? frame->rect+frame->count-1 : NULL;
        if (p) {
            int x0=min_i(l,p->x), w=max_i(right,p->x+p->w)-x0, h=bottom-p->y;
            if (w*h <= p->w*p->h+(right-l)*(bottom-top)+48) {
                p->x=x0; p->w=w; p->h=h;
                continue;
            }
        }
        frame->rect[frame->count++]=(FbRect){l,top,right-l,bottom-top,0};
    }
    for (unsigned i=0;i<frame->count;i++) {
        FbRect *p=frame->rect+i;
        p->offset=p->y*FB_WIDTH+p->x;
        frame->pixels+=p->h*p->w;
        /* Keep full-width windows in place. For narrow rectangles the first
         * row is already in place. Move later rows forward in 32-bit pairs,
         * even when the two halfword-aligned spans overlap. */
        if (p->w==FB_WIDTH) continue;
        for (unsigned j=1;j<p->h;j++) {
            uint16_t *target=dst+p->offset+j*p->w;
            const uint16_t *src=dst+p->offset+j*FB_WIDTH;
            unsigned x=0;
            for (;x+1<p->w;x+=2) {
                uint32_t pair;
                memcpy(&pair,src+x,sizeof pair);
                memcpy(target+x,&pair,sizeof pair);
            }
            if (x<p->w) target[x]=src[x];
        }
    }
}
