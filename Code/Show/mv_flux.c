/* Two 16-beat scenes. All coordinates and exposure derive from local time.
 * State is rebuilt in the shared frame arena, never in persistent buffers. */
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "mv_pump.h"

enum { W = 140, H = 120, HW = W / 2, HH = H / 2, HUES = 12, TAU = 512 };
typedef struct {
    uint16_t depth;
    int16_t twist;
    uint8_t fog, core;
} Ring;

typedef struct {
    uint16_t inv[512], octant[257];
    int16_t warp[512];
    uint8_t rail[256], hoop[256], color[256];
    Ring rings[4096];
} Tube;

typedef struct {
    uint16_t ramp[HUES][256];
    float sin_table[TAU];
    union {
        Tube tube;
        uint32_t light[2][HH * HW];
    } temp;
} Arena;

_Static_assert(sizeof(Arena) <= 42000, "flux arena");

static inline int limit(int x, int high) { return x < 0 ? 0 : x > high ? high : x; }
static inline float sn(const Arena *a, int p) { return a->sin_table[(unsigned)p & 511u]; }
static inline float cs(const Arena *a, int p) { return sn(a, p + 128); }
static inline float smooth(float t)
{
    if (t <= 0.f) return 0.f;
    if (t >= 1.f) return 1.f;
    return t * t * (3.f - 2.f * t);
}

static inline uint32_t noise(uint32_t i)
{
    i ^= i >> 16;
    i *= 0x7feb352du;
    i ^= i >> 15;
    return i;
}

static inline uint16_t rgb(int r, int g, int b)
{
    return (uint16_t)(((unsigned)r >> 3 << 11) | ((unsigned)g >> 2 << 5) | ((unsigned)b >> 3));
}

static void tables(Arena *a)
{
    static const uint8_t stop[][3] = {
        {  0, 128, 255}, {  0, 229, 255}, {  0, 251, 178}, {145, 255,  38},
        {255, 200,  36}, {255,  86,  12}, {255,  13,  63}, {255,  17, 149},
        {193,  24, 255}, {104,  38, 255}, { 52,  72, 255}, { 90, 141, 255}
    };
    for (int c = 0; c < HUES; ++c) {
        if ((c & 3) == 0) mv_pump();
        int r = stop[c][0], g = stop[c][1], b = stop[c][2];
        for (int i = 0; i < 160; ++i)
            a->ramp[c][i] = rgb((r*i)/160, (g*i)/160, (b*i)/160);
        for (int i = 160; i < 256; ++i) {
            int v = 255 - i;
            a->ramp[c][i] = rgb(255 - (255-r)*v/95, 255 - (255-g)*v/95, 255 - (255-b)*v/95);
        }
    }
    /* sin/cos recurrence over a quadrant. All frequencies below are in turns/512. */
    float x = 1.f, y = 0.f;
    for (int i = 0; i < 128; ++i) {
        a->sin_table[i] = y; a->sin_table[i+128] = x;
        a->sin_table[i+256] = -y; a->sin_table[i+384] = -x;
        float next = x * .999924702f - y * .012271538f;
        y = x * .012271538f + y * .999924702f;
        x = next;
    }
}

/* Saturating add in the three independent 5/6/5 lanes. */
static inline void add(uint16_t *p, uint16_t c)
{
    const uint32_t lanes = 0x07e0f81fu;
    uint32_t u = *p;
    uint32_t v = ((u | u << 16) & lanes) + (((uint32_t)c | (uint32_t)c << 16) & lanes);
    uint32_t carry = (v & 0x08010020u) >> 5;
    v |= carry * 31u | ((carry & 0x00400000u) >> 1);
    v &= lanes;
    *p = (uint16_t)(v | (v >> 16));
}

static inline void spark(uint16_t *dst, int x, int y, const uint16_t *ramp, int power)
{
    /* Splat in Q4 with independent fractional coordinates. */
    if ((unsigned)x >= (W-1)*16u || (unsigned)y >= (H-1)*16u) return;
    uint16_t *p = dst + (y >> 4) * W + (x >> 4);
    int fx = x & 15, fy = y & 15;
    int top = power * (16 - fy), bot = power * fy;
    add(p,       ramp[(top * (16 - fx)) >> 8]);
    add(p+1,     ramp[(top * fx) >> 8]);
    add(p+W,     ramp[(bot * (16 - fx)) >> 8]);
    add(p+W+1,   ramp[(bot * fx) >> 8]);
}

static void rings(Arena *a, int t, float beat)
{
    Tube *q = &a->temp.tube;
    q->inv[0] = 0;
    for (int i = 1; i < 512; ++i) q->inv[i] = (uint16_t)(32768 / i);
    for (int i = 0; i <= 256; ++i) {
        /* atan(v) ~ v * (pi/4 + .273 * (1-v)), v in [0, 1]. */
        q->octant[i] = (uint16_t)((i * (512*256 + 178*(256-i)) + 32768) >> 16);
    }
    for (int i = 0; i < 512; ++i) {
        q->warp[i] = (int16_t)(72.f * sn(a, 3*i + t/11) + 54.f * sn(a, 2*i - t/7));
    }
    static const uint8_t scheme[4][8] = {
        { 1, 9, 0, 1, 8, 10, 1, 0}, { 7, 9, 1, 8, 7, 10, 8, 1},
        { 4, 6, 7, 5, 4,  6, 9, 5}, { 1, 0, 2, 9, 1,  2, 0, 1}
    };
    for (int i = 0; i < 256; ++i) {
        int u = i > 128 ? 256-i : i;
        q->rail[i] = (uint8_t)(8 + 1152/(9+u) + (u < 4 ? 68 : 0)
                               + (u > 21 && u < 28 ? 41 : 0));
        q->hoop[i] = (uint8_t)(27000 / (130 + u*u) + (u > 22 && u < 30 ? 48 : 0));
        q->color[i] = scheme[t/2000][(i + (i >> 2)) & 7];
    }
    /* Squared screen radius / 4 indexes depth and twist. Widths near the
     * vanishing point become subpixel, so fade into a small luminous aperture. */
    float bend = 153.f + 82.f * sn(a, t/8);
    float zoom = 196.f + 17.f * beat + 19.f * cs(a, t/6);
    for (int i = 0; i < 4096; ++i) {
        if ((i & 255) == 0) mv_pump();
        float r = sqrtf(4.f * (float)i + 9.f);
        float depth = zoom / (r + 2.f);
        float hole = r - (10.f + beat * 1.5f);
        q->rings[i] = (Ring){
            (uint16_t)(depth * 1024.f),
            (int16_t)(depth * bend + 235.f * sn(a,(int)(r*3.f)-t/6)),
            (uint8_t)limit((int)(hole * 17.f), 255),
            (uint8_t)limit((int)(1300.f/(5.f+hole*hole)), 255)
        };
    }
}

static void tunnel(uint16_t *dst, Arena *a, int t, float beat)
{
    rings(a, t, beat);
    const Tube *q = &a->temp.tube;
    int cx = 4*(W/2) + (int)(60.f * sn(a,t/7) + 19.f * sn(a,t/3));
    int cy = 4*(H/2) + (int)(42.f * cs(a,t/5) - 12.f * sn(a,t/2));
    /* Increasing phase moves each fixed-depth rib out from the vanishing point. */
    int scroll = 65536 + t*4 + (int)(100.f * sn(a,t/4));
    int roll = t/2 + (int)(280.f * sn(a,t/6));
    int power = 228 + (int)(68.f * beat);
    for (int y = 0; y < H; ++y) {
        if ((y & 1) == 0) mv_pump();
        int dy = y*4 - cy, ay = dy < 0 ? -dy : dy;
        for (int x = 0; x < W; ++x) {
            int dx = x*4 - cx, ax = dx < 0 ? -dx : dx;
            int lo = ax < ay ? ax : ay, hi = ax < ay ? ay : ax;
            int j = (lo * q->inv[hi] + 64) >> 7;
            int angle = q->octant[j];
            if (ay > ax) angle = 1024-angle;
            if (dx < 0) angle = 2048-angle;
            if (dy < 0) angle = 4096-angle;
            const Ring *r = q->rings + ((dx*dx + dy*dy + 32) >> 6);
            int depth = r->depth + ((r->depth * q->warp[(angle >> 3) & 511]) >> 10);
            unsigned v = (unsigned)(depth + scroll) >> 2;
            unsigned u = (unsigned)(angle + r->twist + roll);
            unsigned cell = u >> 8, band = v >> 8;
            int side = u & 255, z = v & 255;
            int val = q->rail[side] + q->hoop[z];
            if (side > 42 && side < 214) {
                unsigned mat = cell * 5 + band * 13;
                if ((mat & 3) == 0) {
                    if (z > 48 && z < 198) {
                        val += (side & 32) ? 28 : 10;
                        if (side > 64 && side < 192 && (z & 31) < 14) val += 52;
                    }
                } else if ((mat & 3) == 1) {
                    if (((side + (z >> 1)) & 63) < 12 && z > 131 && z < 216) val += 92;
                } else if (z > 37 && z < 55 && (side & 32)) val += 78;
                if ((mat & 7) == 6 && side > 105 && side < 151) val += 91;
            }
            int color = q->color[((cell & 15) + ((band+1)>>1)*3) & 255];
            if (z < 26 || z > 227) color = q->color[(band+3+(z>227)) & 255];
            val = ((val * power * r->fog) >> 16) + r->core;
            if (r->fog < 116) color = q->color[0];
            dst[y*W+x] = a->ramp[color][limit(val,255)] | 3u;
        }
    }
    /* Restrained radial glints move independently of the rolling tube. */
    for (unsigned i = 0; i < 113; ++i) {
        if ((i & 31u) == 0) mv_pump();
        uint32_t rnd = noise(i+127);
        unsigned age = (rnd + (unsigned)t * (2 + (i & 1u))) & 2047u;
        float r = .00032f * (float)(age*age) + 115.f;
        int angle = (int)(rnd >> 16) - t/20;
        float dx = cs(a,angle), dy = sn(a,angle);
        const uint16_t *p = a->ramp[q->color[i]];
        int n = 1 + (int)(age >> 8);
        for (int k = 0; k < n; ++k) {
            spark(dst,cx*4+(int)(r*dx),cy*4+(int)(r*dy),p,196 - k*22);
            r -= 14.f;
        }
    }
}

/* Three independent 10-bit lanes, with guard bits to filter all colours together. */
static inline uint32_t expand(uint32_t p)
{
    return ((p & 0xf800u) << 11) | ((p & 0x07c0u) << 5) | (p & 31u);
}

static inline uint16_t bloom_color(uint32_t p)
{
    int r = (int)(p >> 26), g = (p >> 14) & 127u, b = (p >> 4) & 63u;
    return (uint16_t)(limit(r,31) << 11 | limit(g,63) << 5 | limit(b,31));
}

/* Half-resolution separable 5x5 blur, then bilinear additive reconstruction. */
static void bloom(uint16_t *dst, Arena *a)
{
    uint32_t *b = a->temp.light[0], *tmp = a->temp.light[1];
    for (int y = 0; y < HH; ++y) {
        if ((y & 7) == 0) mv_pump();
        const uint16_t *p = dst + y*2*W;
        for (int x = 0; x < HW; ++x, p+=2)
            b[y*HW+x] = expand(p[0]) + expand(p[1]) + expand(p[W]) + expand(p[W+1]);
    }
    const uint32_t mask = (255u << 22) | (255u << 11) | 255u;
    for (int y = 0; y < HH; ++y) {
        if ((y & 7) == 0) mv_pump();
        const uint32_t *p = b + y*HW;
        for (int x = 0; x < HW; ++x) {
            uint32_t v = p[limit(x-2,HW-1)] + p[limit(x-1,HW-1)] + p[x]
                         + p[limit(x+1,HW-1)] + p[limit(x+2,HW-1)];
            tmp[y*HW+x] = (v >> 2) & mask;
        }
    }
    for (int y = 0; y < HH; ++y) {
        if ((y & 15) == 0) mv_pump();
        const uint32_t *p0 = tmp + HW*limit(y-2,HH-1), *p1 = tmp + HW*limit(y-1,HH-1);
        const uint32_t *p2 = tmp + HW*y, *p3 = tmp + HW*limit(y+1,HH-1), *p4 = tmp + HW*limit(y+2,HH-1);
        for (int x = 0; x < HW; ++x)
            b[y*HW+x] = ((p0[x] + p1[x] + p2[x] + p3[x] + p4[x]) >> 2) & mask;
    }
    for (int y = 0; y < HH; ++y) {
        if ((y & 3) == 0) mv_pump();
        uint16_t *p = dst + y*2*W;
        const uint32_t *row = b + y*HW;
        const uint32_t *next = y < HH-1 ? row + HW : row;
        for (int x = 0; x < HW; ++x, p+=2) {
            int right = x < HW-1 ? x+1 : x;
            uint32_t tl = row[x], tr = row[right], bl = next[x], br = next[right];
            add(p,     bloom_color(tl*4));
            add(p+1,   bloom_color((tl+tr)*2));
            add(p+W,   bloom_color((tl+bl)*2));
            add(p+W+1, bloom_color(tl+tr+bl+br));
        }
    }
}

typedef struct { float x, y, z; } V3;
typedef struct {
    int t, phase;
    float heart, knot, pitch, yaw, roll, pulse, zoom;
    float cp, sp, cy, sy, cr, sr;
} Camera;

static inline V3 mix(V3 u, V3 v, float t)
{
    return (V3){u.x + t * (v.x-u.x), u.y + t * (v.y-u.y), u.z + t * (v.z-u.z)};
}

static Camera camera(const Arena *a, int t)
{
    Camera c;
    c.t = t;
    c.phase = (t*97) >> 10;
    c.heart = smooth(((float)t - 2080.f) / 740.f);
    c.knot = smooth(((float)t - 4550.f) / 890.f);
    float h = c.heart - c.knot, g = 1.f - c.heart, k = c.knot;
    float p = 1.f - (float)(t % 500) * .002f;
    c.pulse = p*p;
    c.pitch = g*(42.f + 35.f*sn(a,t/4)) + h*13.f*sn(a,t/6) + k*34.f*sn(a,t/5);
    c.yaw = (g*19.f + h*21.f + k*58.f)*cs(a,t/4);
    c.roll = g*16.f*cs(a,t/4) + h*6.f*cs(a,t/7) + k*(float)(t-5200)*.09375f;
    c.cp = cs(a,(int)c.pitch); c.sp = sn(a,(int)c.pitch);
    c.cy = cs(a,(int)c.yaw);   c.sy = sn(a,(int)c.yaw);
    c.cr = cs(a,(int)c.roll);  c.sr = sn(a,(int)c.roll);
    c.zoom = 1.f - .08f*h - .04f*g + .055f*c.pulse + .066f*sn(a,t/5)
             + .35f*smooth((t-7510.f)/490.f);
    return c;
}

/* Four arms of a galaxy, a hollow cardiac surface, then a rotating trefoil.
 * Every seed retains its identity through the shape transitions. */
static V3 particle(const Arena *a, const Camera *c, unsigned i, uint32_t n)
{
    int seed = (int)(n & 511u);
    float dust = ((int)(n >> 16 & 255u) - 128) * (1.f / 128.f);
    float fuzz = ((int)(n >> 24) - 128) * (1.f / 128.f);
    float scatter = (i % 7u) ? 1.f : 3.4f;
    int p = seed + c->phase;
    V3 v = {0};
    if (c->heart < 1.f) {
        float u = (float)seed / 512.f;
        int angle = (int)(i & 3u)*128 + c->phase + (int)(u*(353.f-118.f*u)
                  + dust*12.f*scatter + 31.f*sn(a,(int)(u*128.f)-c->t/8));
        float r = 2.f + 63.f*u + 3.7f*fuzz*scatter;
        v.x = r*sn(a,angle);
        v.y = r*cs(a,angle);
        v.z = dust*scatter*3.f + 6.f*sn(a,angle*3+c->t/4)*u;
    }
    if (c->heart > 0.f && c->knot < 1.f) {
        float x = sn(a,p);
        int f = 4*p + (int)(i % 5)*102 + c->t/4;
        float shell = .93f + .077f*sn(a,f) + dust*.049f*scatter;
        shell += .055f*c->pulse;
        V3 heart = {52.5f*shell*x*x*x,
                    shell*(-42.f*cs(a,p)+16.f*cs(a,2*p)+6.f*cs(a,3*p)+3.f*cs(a,4*p))-7.f,
                    13.f*cs(a,f) + 5.f*fuzz*scatter};
        v = mix(v,heart,c->heart);
    }
    if (c->knot > 0.f) {
        int f = 5*p + (int)(i % 3)*171 + c->t/5;
        float ribbon = 5.f + 2.3f*fuzz*scatter;
        V3 knot = {16.f*(sn(a,p)+2.f*sn(a,2*p)) + ribbon*sn(a,f),
                   16.f*(cs(a,p)-2.f*cs(a,2*p)) + ribbon*cs(a,f),
                   -21.f*sn(a,3*p) + 5.f*dust*scatter + 8.f*cs(a,f)};
        v = mix(v,knot,c->knot);
    }
    float y = v.y*c->cp - v.z*c->sp, z = v.y*c->sp + v.z*c->cp;
    float x = v.x*c->cy + z*c->sy;
    float scale = (156.f*c->zoom) / (156.f + z*c->cy - v.x*c->sy);
    return (V3){(x*c->cr-y*c->sr)*scale, (y*c->cr+x*c->sr)*scale, scale};
}

static void constellations(uint16_t *dst, Arena *a, int t)
{
    static const uint8_t hues[3][8] = {
        { 1, 8, 11, 7,  1, 9, 0, 4 },
        { 7, 6,  7, 5,  8, 7, 6, 4 },
        { 2, 1,  9, 0, 11, 1, 2, 8 }
    };
    Camera now = camera(a,t), prev = camera(a,t > 37 ? t-37 : 0);
    int cx = W*8 + (int)(74.f*sn(a,t/7)), cy = H*8 + (int)(41.f*cs(a,t/6));
    memset(dst,0,sizeof(*dst)*W*H);
    /* A slowly advancing volume of out-of-focus stars gives scale to the object. */
    for (unsigned i = 0; i < 280; ++i) {
        if ((i & 127u) == 0) mv_pump();
        uint32_t n = noise(i+503u);
        int p = (int)(n >> 17) + t/37;
        int r = (int)(((unsigned)t/5 + n) & 2047u);
        int x = cx + (int)(r*sn(a,p)), y = cy + (int)(r*cs(a,p));
        int intensity = 43 + (int)(n & 63u) + (int)(26.f*sn(a,p+t/2));
        spark(dst,x,y,a->ramp[(n & 4u) ? 11 : 8],intensity);
    }
    for (unsigned i = 0; i < 1560; ++i) {
        if ((i & 31u) == 0) mv_pump();
        uint32_t n = noise(i+83u);
        V3 v = particle(a,&now,i,n), old = particle(a,&prev,i,n);
        int x = cx + (int)(v.x*16.f), y = cy + (int)(v.y*16.f);
        int dx = (int)((old.x-v.x)*4.f), dy = (int)((old.y-v.y)*4.f);
        float test = (n >> 8 & 255) * (1.f/256.f);
        int phase = test < now.knot ? 2 : test < now.heart ? 1 : 0;
        const uint16_t *p = a->ramp[hues[phase][(n >> 11) & 7]];
        int intensity = limit((int)((85.f + 35.f*sn(a,(int)(n >> 16)+t/2)
                       + 32.f*now.pulse + (float)((n >> 21) & 31))*v.z),245);
        spark(dst,x,y,p,intensity);
        spark(dst,x+dx,y+dy,p,intensity*5/8);
        spark(dst,x+2*dx,y+2*dy,p,intensity*3/8);
        spark(dst,x+3*dx,y+3*dy,p,intensity/4);
        if ((n & 63) == 15 && intensity > 117) {
            for (int j = 1; j <= 5; ++j) {
                int g = (2*intensity)/(j+1);
                spark(dst,x+16*j,y,p,g); spark(dst,x-16*j,y,p,g);
                spark(dst,x,y+16*j,p,g); spark(dst,x,y-16*j,p,g);
            }
        }
    }
    bloom(dst,a);
    /* Tinted radial falloff and a thin, horizontal anamorphic flare. */
    int tint = now.heart < .5f ? 9 : now.knot < .5f ? 7 : 0;
    for (int y = 0; y < H; ++y) {
        if ((y & 7) == 0) mv_pump();
        int dy = y - (cy >> 4);
        int flare = now.heart < .5f ? 244/(dy*dy+4) : 0;
        for (int x = 0; x < W; ++x) {
            int dx = x - (cx >> 4);
            int r2 = dx*dx+dy*dy;
            int exposure = 5 + 14500/(r2+536) + ((x ^ y) & 3);
            if (flare) exposure += flare*600/(dx*dx+600);
            add(dst+y*W+x,(uint16_t)(a->ramp[tint][exposure] + 1u));
        }
    }
}

void mv_flux(uint16_t *dst, void *scratch, int variant, unsigned ms)
{
    Arena *a = scratch;
    int t = (int)(ms % 8000u);
    float beat = 1.f - (float)(t % 500) * .002f;
    beat *= beat;
    tables(a);
    if (variant == 0) tunnel(dst,a,t,beat);
    else constellations(dst,a,t);
}
