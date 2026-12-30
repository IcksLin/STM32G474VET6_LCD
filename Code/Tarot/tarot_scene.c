/* The card is a rigid plane. Interpolate reciprocal depth and perspective
 * UVs between projected edges. Only the active face is expanded into RAM. */
#include "tarot_scene.h"
#include "fontlab_mcu.h"
#include <math.h>
#include <string.h>

enum { W=144, H=216, STARS=76, CAPTION_W=96, CAPTION_H=20 };
#define PI 3.14159265f

typedef struct { uint16_t pal[256]; uint8_t tex[H*W]; } Print;
extern const Print tarot_deck[TAROT_CARDS+1];
extern const uint8_t tarot_titles[];
extern const uint32_t tarot_titles_size;

typedef struct { float x,y,z,u,v; } Vertex;
typedef struct { Vertex p[4]; int side, shine, light; } Plane;
typedef struct { int16_t x,y; uint16_t col; int size; } Spark;
static Plane planes[3];
static Spark sky[STARS];
#ifdef SHOW_APP
#include "show_mem.h"
#define face show_mem.tarot.face
#define status show_mem.tarot.status
#define back show_mem.tarot.back
#define aura show_mem.tarot.aura
#define ws show_mem.tarot.ws
#define edges show_mem.tarot.edges
#define scratch show_mem.tarot.unpack
_Static_assert(sizeof face == W*H*2, "card storage");
_Static_assert(sizeof status == CAPTION_W*CAPTION_H*2, "caption storage");
#else
static uint16_t face[W*H];
static uint16_t back[256], aura[256], status[CAPTION_W*CAPTION_H];
static fl_workspace ws;
static fl_edge edges[80];
static uint8_t scratch[160];
#endif
static fl_mcu font;
static struct {
    uint32_t start;
    unsigned current, next;
    int phase, message;
    int ox, oy;
} scene;

static inline int min_i(int a,int b) { return a<b?a:b; }
static inline int max_i(int a,int b) { return a>b?a:b; }

/* Five fractional bits, separated channels, 0 <= t <= 32. */
static inline uint16_t mix565(uint16_t a, uint16_t b, unsigned t)
{
    const uint32_t mask = 0x07e0f81f;
    uint32_t x = (a | ((uint32_t)a << 16)) & mask;
    uint32_t y = (b | ((uint32_t)b << 16)) & mask;
    uint32_t z = (x + (((y-x)*t) >> 5)) & mask;
    return (uint16_t)(z | (z >> 16));
}

static int inscription(uint16_t *dst, unsigned stride, const char *text, int px, uint16_t colour)
{
    fl_text_style s = fl_mcu_style((uint16_t)px, colour);
    fl_text_result m;
    int rc = fl_mcu_measure_utf8(&font, &s, text, &m);
    if (rc) return rc;
    fl_surface565 surf = {dst, CAPTION_W, CAPTION_H, stride};
    int x = (CAPTION_W - (m.advance_q12 + FL_ONE/2) / FL_ONE) / 2;
    return fl_mcu_draw_utf8(&font, &surf, x, (CAPTION_H + px*3/4)/2, &s, text, NULL);
}

static void load(unsigned index)
{
    const Print *p = tarot_deck + index;
    for (unsigned i=0; i<W*H; ++i) face[i] = p->pal[p->tex[i]];
}

int TarotScene_Init(void)
{
    fl_draw_buffers b = {&ws,edges,80,scratch,sizeof scratch};
    int rc = fl_mcu_init(&font,tarot_titles,tarot_titles_size,&b);
    if (rc) return rc;
    for (int i=0; i<256; ++i) {
        back[i] = mix565(tarot_deck[0].pal[i],0x080f,9);
        aura[i] = mix565(0x4133,0x0022,(unsigned)min_i(32,(i+3)/7));
    }
    scene.current=1;
    scene.next=1;
    scene.phase=0;
    scene.message=0;
    load(1);
    return 0;
}

void TarotScene_Reveal(uint32_t now)
{
    load(0);
    scene.phase=2;
    scene.next=scene.current;
    scene.start=now-540;
}

void TarotScene_Deal(uint32_t now, unsigned next)
{
    if (!scene.phase && next>=1 && next<=TAROT_CARDS && next!=scene.current) {
        scene.phase=1;
        scene.start=now;
        scene.next=next;
    }
}

unsigned TarotScene_Card(void) { return scene.current; }
int TarotScene_Busy(void) { return scene.phase!=0; }

static void project(Plane *p, float cx, float cy, float scale, float roll, float pitch,
                    float yaw, int side, int shine)
{
    float cz=cosf(roll), sz=sinf(roll), cxr=cosf(pitch), sx=sinf(pitch);
    float cyaw=cosf(yaw), sy=sinf(yaw);
    p->side=side;
    p->shine=shine;
    p->light=side ? 0 : (int)(13.0f*(1.0f-fabsf(cyaw)));
    for (int i=0;i<4;i++) {
        float u = i==1 || i==2 ? W : 0;
        float v = i>1 ? H : 0;
        float x = (u-W/2)*scale, y=(v-H/2)*scale;
        float xx = x*cyaw + y*sx*sy, yy = y*cxr;
        float z = 1.0f/(1.0f+(y*sx*cyaw-x*sy)/435.0f);
        p->p[i]=(Vertex){cx+(xx*cz-yy*sz)*z, cy+(xx*sz+yy*cz)*z,
                         z,(cyaw<0?W-u:u)*z,v*z};
    }
}

static unsigned hash(unsigned n)
{
    n ^= n >> 16;
    n *= 0x7feb352d;
    n ^= n >> 15;
    return n;
}

static void stars(uint32_t ms, float x, float y, float burst)
{
    for (unsigned i=0;i<STARS;++i) {
        unsigned n=hash(i+71);
        int size=(n&15)==0 ? 3 : 0;
        int depth=4+(int)(n%13);
        int px=(int)((n>>8)%300)-10-(int)(x*depth);
        int py=(int)((n>>18)%256)-8-(int)(y*depth);
        unsigned k=((ms/(7+(n%5)))+n)&127u;
        unsigned lum=k<64?k:127-k;
        if (i<24 && burst>0) {
            float angle=i*2.39996f;
            float r=30+burst*(90+n%60);
            px=140+(int)(cosf(angle)*r);
            py=120+(int)(sinf(angle)*r);
            size=burst<.7f ? 2:1;
            lum=(unsigned)(63*(1-burst));
        }
        sky[i]=(Spark){(int16_t)px,(int16_t)py,
            mix565(0x10ae,(n&4)?0xff78:0xcfff,5+lum*27/64),size};
    }
}

/* The 180 degree crossing is hidden by the edge. Change texture only when
 * the projected face changes side. Timings are independent of display FPS. */
int TarotScene_Begin(uint32_t now, float x, float y, int connected, int ready)
{
    int message = !connected ? 2 : !ready;
    if (message && message!=scene.message) {
        memset(status,0,sizeof status);
        int rc=inscription(status,CAPTION_W,message==2?"NO IMU":"HOLD STILL",13,0xff15);
        if (rc) return rc;
    }
    scene.message=message;
    float time=(now%60000)*(.001f*PI);
    float turn=0, burst=0, lift=0;
    if (scene.phase) {
        uint32_t elapsed=now-scene.start;
        float t=elapsed>=1080 ? 1.0f : elapsed/1080.0f;
        float a=t<.5f ? t*2.0f : t*2.0f-1.0f;
        turn=PI*((t<.5f ? 0.0f : 1.0f) + a*a*(3-2*a));
        lift=sinf(PI*t);
        if (t>.7f) burst=(t-.7f)/.3f;
        if (t>=.25f && t<.75f && scene.phase==1) {
            load(0);
            scene.phase=2;
        }
        if (t>=.75f && scene.phase<3) {
            load(scene.next);
            scene.current=scene.next;
            scene.phase=3;
        }
        if (t>=1) scene.phase=0;
    }
    float bob=sinf(time*.6f);
    scene.ox=140-(int)(x*13);
    scene.oy=114-(int)(y*10);
    for (int i=0;i<2;i++) {
        int side=i*2-1;
        project(planes+i,140+side*(47+9*lift)-6*x,129-y*4+side*bob, .82f,
                side*(.235f+lift*.08f),y*.085f,x*.105f,side,0);
    }
    float travel=1-lift;
    float scale=1.0f-.075f*fabsf(x)-.052f*fabsf(y)-.11f*lift;
    int shine=(int)(118+175*x+82*y+128*sinf(time*.3f)+132*lift);
    project(planes+2,140+12*x*travel,119+7*y*travel+1.6f*bob-4*lift,scale,
            .095f*x*travel,.21f*y*travel,turn+.32f*x*travel*cosf(turn),0,shine);
    stars(now,x,y,burst);
    return 0;
}

static inline uint16_t sample_face(int u, int v, int light, int shine)
{
    int x=u>>16, y=v>>16;
    const uint16_t *p=face+y*W+x;
    int dx=x<W-1, dy=y<H-1 ? W : 0;
    int fx=(u>>11)&31, fy=(v>>11)&31;
    uint16_t c=mix565(mix565(p[0],p[dx],fx),mix565(p[dy],p[dy+dx],fx),fy);
    if (light) c=mix565(c,0x080b,light);
    int a=x+(y>>1)-shine;
    int dist=a<0?-a:a;
    if (dist<35) {
        int k=(35-dist);
        unsigned lum=1+(c>>12);
        unsigned strength=(unsigned)(k*k)*lum >> 10;
        c=mix565(c,a < -7 ? 0xafff : a>7 ? 0xfbbf : 0xffdb,strength);
    }
    return c;
}

static inline Vertex lerp(Vertex a, Vertex b, float k)
{
    return (Vertex){a.x+k*(b.x-a.x),0,a.z+k*(b.z-a.z),
                    a.u+k*(b.u-a.u),a.v+k*(b.v-a.v)};
}

/* Rounded front face is convex. Return its actual covered interval so that
 * neither of the two cards behind it fetches hidden texels from Flash. */
typedef struct { int left,right; } Cover;

static Cover span(uint16_t *row, const Plane *p, int y, Cover cover)
{
    Vertex ends[2];
    unsigned hits=0;
    for (int i=0;i<4;++i) {
        Vertex a=p->p[i], b=p->p[(i+1)&3];
        if ((a.y>y+.5f)==(b.y>y+.5f)) continue;
        ends[hits++]=lerp(a,b,(y+.5f-a.y)/(b.y-a.y));
        if (hits==2) break;
    }
    if (hits<2) return cover;
    int swap=ends[0].x>ends[1].x;
    Vertex a=ends[swap], b=ends[1-swap];
    int begin=max_i(0,(int)(a.x+.5f)), end=min_i(TAROT_W,(int)(b.x+.5f));
    if (begin>=end || b.x-a.x<.05f) return cover;
    if (p->side && begin>=cover.left && end<=cover.right) return cover;
    float inv=1.0f/(b.x-a.x);
    /* Perspective divide at both ends of short runs. Interpolate within
     * each run in Q16.16. Clamp the final division to a visible pixel,
     * especially when the turning card projects to a subpixel sliver. */
    int pending=1, u=0, v=0;
    for (int x=begin;x<end;) {
        int stop=end;
        if (p->side) {
            if (x<cover.left) stop=min_i(cover.left,end);
            else if (x<cover.right) {
                x=cover.right;
                pending=1;
                continue;
            }
        }
        Vertex pos;
        float f;
        if (pending) {
            pos=lerp(a,b,((x+.5f)-a.x)*inv);
            f=65536.0f/pos.z;
            u=(int)(pos.u*f)-32768; v=(int)(pos.v*f)-32768;
            pending=0;
        }
        int n=min_i(stop-x,p->side ? 24 : 12);
        int steps=n-(x+n==stop);
        pos=lerp(a,b,((x+steps+.5f)-a.x)*inv);
        f=65536.0f/pos.z;
        int u1=(int)(pos.u*f)-32768, v1=(int)(pos.v*f)-32768;
        int du=(u1-u)/max_i(1,steps), dv=(v1-v)/max_i(1,steps);
        for (int i=0;i<n;++i,++x,u+=du,v+=dv) {
            int tx=min_i(max_i(0,u),(W<<16)-1), ty=min_i(max_i(0,v),(H<<16)-1);
            int ix=tx>>16,iy=ty>>16;
            int dx=8-min_i(ix,W-1-ix),dy=8-min_i(iy,H-1-iy);
            if (dx>0 && dy>0 && dx*dx+dy*dy>72) continue;
            if (p->side) row[x]=back[tarot_deck[0].tex[iy*W+ix]];
            else {
                cover.left=min_i(cover.left,x);
                cover.right=x+1;
                row[x]=sample_face(tx,ty,p->light,p->shine);
            }
        }
        u=u1; v=v1;
    }
    return cover;
}

static void sparkle(uint16_t *row, int y, const Spark *s)
{
    int dy=s->y-y;
    if (dy<0) dy=-dy;
    if (dy>s->size) return;
    int x=s->x;
    if (x<3 || x>=TAROT_W-3) return;
    if (dy) row[x]=mix565(row[x],s->col,26-dy*6);
    else {
        row[x]=s->col;
        for (int k=1;k<=s->size;++k) {
            row[x-k]=mix565(row[x-k],s->col,26-k*6);
            row[x+k]=mix565(row[x+k],s->col,26-k*6);
        }
    }
}

void TarotScene_Strip(uint16_t *pixels,int top,int lines)
{
    for (int j=0;j<lines;++j) {
        int y=top+j,dy=y-scene.oy;
        uint16_t *row=pixels+TAROT_W*j;
        static const int dither[4][4]={{0,8,2,10},{12,4,14,6},{3,11,1,9},{15,7,13,5}};
        for(int x=0;x<TAROT_W;++x) {
            int dx=x-scene.ox;
            int r=((dx*dx+dy*dy)>>7)+dither[y&3][x&3];
            row[x]=aura[min_i(r,255)];
        }
        for (int i=0;i<STARS;++i) sparkle(row,y,&sky[i]);
        Cover cover=span(row,planes+2,y,(Cover){TAROT_W,0});
        for (int i=0;i<2;++i) span(row,planes+i,y,cover);
        if (cover.right)
            for(int x=cover.right;x<min_i(cover.right+4,TAROT_W);++x)
                row[x]=mix565(row[x],0x0002,20-(x-cover.right)*4);
        if (scene.message && y>=220) {
            for (int x=0;x<CAPTION_W;++x) {
                uint16_t c=status[(y-220)*CAPTION_W+x];
                int px=x+(TAROT_W-CAPTION_W)/2;
                row[px]=c?c:mix565(row[px],0x0022,25);
            }
        }
    }
}
