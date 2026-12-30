/* Two self-contained 16-beat scenes, rendered straight into native RGB565. */
#include "mv_pump.h"
#include <math.h>
#include <stdint.h>

enum { W=140, H=120, CX=W/2 };
#define PI_F 3.141592654f
#define RGB(r,g,b) (uint16_t)((((unsigned)(r)&248u)<<8) | (((unsigned)(g)&252u)<<3) | ((unsigned)(b)>>3))

static inline int clamp(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

/* 5-bit interpolation, with green in the high half word. */
static inline uint16_t mix(uint16_t a, uint16_t b, unsigned t)
{
    const uint32_t mask = 0x07e0f81fu;
    uint32_t x = (a | ((uint32_t)a << 16)) & mask;
    uint32_t y = (b | ((uint32_t)b << 16)) & mask;
    x = (x + (((y-x)*t) >> 5)) & mask;
    return (uint16_t)(x | (x >> 16));
}

static inline uint32_t hash(uint32_t x)
{
    x = (x ^ (x >> 16)) * 0x7feb352du;
    x = (x ^ (x >> 15)) * 0x846ca68bu;
    return x ^ (x >> 16);
}

static void glint(uint16_t *dst, int x, int y, int r, uint16_t colour)
{
    for (int j=-r; j<=r; j++) {
        if ((unsigned)(y+j) >= H) continue;
        for (int i=-r; i<=r; i++) {
            if ((unsigned)(x+i) >= W) continue;
            int d = i*i+j*j, a = (r*r-d)*12/(r*r);
            if (i*j == 0) a = (r*r-d)*26/(r*r);
            if (a <= 0) continue;
            uint16_t *p = dst + (y+j)*W+x+i;
            *p = d<=1 ? 0xffff : mix(*p,colour,a);
        }
    }
}

static void stars(uint16_t *dst, int h, float time, int count)
{
    for (int i=0; i<count; ++i) {
        uint32_t n = hash(i+7);
        int y = (int)((n>>8)&255)%h;
        int x = ((int)(n%W) + (int)(time*(1.0f + (n&3)))) % W;
        int t = ((n>>24)+(int)(time*76)) & 63;
        if (t>32) t = 64-t;
        uint16_t c = n&4 ? RGB(138,206,255) : RGB(255,225,210);
        if (i<7 && t>17) glint(dst,x,y,2+(t>27),c);
        else dst[y*W+x] = mix(dst[y*W+x],c,5+((t*(int)((n>>11)&7))>>3));
    }
}

/* Neon pass. The ground plane is inverse projected per scanline, the
 * mountains use the same world-space grid sampled along the camera path. */
typedef struct { int x,y; } Point;

static void triangle(uint16_t *dst, Point a, Point b, Point c, uint16_t col)
{
    Point tmp;
    if (a.y>b.y) {tmp=b; b=a; a=tmp;}
    if (a.y>c.y) {tmp=c; c=a; a=tmp;}
    if (b.y>c.y) {tmp=c; c=b; b=tmp;}
    if (a.y>=H || c.y<=0 || c.y==a.y) return;
    int longStep = (c.x-a.x)*4096/(c.y-a.y);
    for (int half=0; half<2; half++) {
        Point m = half ? b:a, n = half ? c:b;
        int y=clamp(m.y,0,H), end=clamp(n.y,0,H);
        if (y>=end) continue;
        int step = (n.x-m.x)*4096/(n.y-m.y);
        int p = a.x*4096+2048+longStep*(y-a.y);
        int q = m.x*4096+2048+step*(y-m.y);
        for (;y<end;y++,p+=longStep,q+=step) {
            int x0=clamp((p<q?p:q)>>12,0,W), x1=clamp((p<q?q:p)>>12,0,W);
            uint16_t *row = dst+y*W;
            for (int x=x0;x<x1;x++) row[x]=col;
        }
    }
}

static void wire(uint16_t *dst, Point a, Point b, uint16_t col)
{
    int dx=b.x-a.x, dy=b.y-a.y;
    int ax=dx<0?-dx:dx, ay=dy<0?-dy:dy;
    int len=ax>ay?ax:ay;
    if (!len) return;
    int sx=dx*256/len, sy=dy*256/len, x=a.x*256, y=a.y*256;
    for (int i=0;i<=len;i++,x+=sx,y+=sy) {
        if ((unsigned)(x>>8)>=W-1 || (unsigned)(y>>8)>=H-1) continue;
        uint16_t *p=dst+(y>>8)*W+(x>>8);
        int f=((ax>ay?y:x)&255)>>3, stride=ax>ay?W:1;
        p[0]=mix(p[0],col,32-(f*7>>3));
        p[stride]=mix(p[stride],col,4+(f*7>>3));
    }
}

static float track(float z, float phase)
{
    if (z>24.0f) z=24.0f;
    return 0.75f*sinf(phase+z*0.125f)+0.25f*sinf(phase*2.0f+z*0.27f);
}

static void peaks(uint16_t *dst, int horizon, float travel, float phase, int side)
{
    enum { N=24 };
    Point row[2][N];
    int head=(int)travel;
    for (int layer=26;layer>=2;--layer) {
        mv_pump();
        int idx = layer+head;
        float z=idx-travel+0.8f, scale=93.0f/z;
        float mid=CX+scale*track(z,phase);
        float ridge=0.85f+0.30f*sinf(idx*0.67f+side*1.7f)+0.24f*cosf(idx*0.34f);
        Point *near=row[layer&1], *far=row[(layer+1)&1];
        for (int j=0;j<N;j++) {
            unsigned seed=hash((uint32_t)(idx+side*129)*371u+j*313u);
            float amp=j<6?j*(0.21f*j+0.22f):7.2f;
            float height=amp*(ridge+0.46f*((seed>>24)/255.0f-0.5f));
            near[j]=(Point){(int)(mid+side*(2.35f+j)*scale+0.5f),
                            (int)(horizon+(2.9f-height)*scale+0.5f)};
            if (j && (near[j].x-CX)*side>90) {
                for (int k=j+1;k<N;k++) near[k]=near[j];
                break;
            }
        }
        if (layer==26) continue;
        uint16_t base=mix(RGB(6,5,33),RGB(102,18,125),layer);
        int brightness=clamp(40-layer,10,32);
        uint16_t grid=mix(base,RGB(37,214,255),brightness);
        uint16_t pink=mix(base,RGB(250,43,191),brightness);
        int end=0;
        while (end<N-1 && ((near[end].x-CX)*side<=71 || (far[end].x-CX)*side<=71)) ++end;
        for (int j=end-1;j>=0;j--) {
            Point a=near[j], b=near[j+1], c=far[j+1], d=far[j];
            uint16_t ink=b.y<c.y?RGB(99,36,205):RGB(8,20,102);
            triangle(dst,a,b,c,mix(base,ink,10));
            triangle(dst,a,c,d,mix(base,ink,5));
        }
        for (int j=end-1;j>=0;j--) {
            wire(dst,near[j],near[j+1],j>3?pink:grid);
            wire(dst,near[j],far[j],j>4?pink:grid);
        }
    }
}

static void synthwave(uint16_t *dst, unsigned ms)
{
    float time=ms*0.001f, phase=time*(2.0f*PI_F/8.0f);
    float beat=1.0f-(ms%500)*0.002f;
    beat*=beat;
    float travel=time*6.0f + 0.24f*sinf(phase*2);
    int h=64+(int)(4*sinf(phase*2)), sx=CX+(int)(15.0f*sinf(phase));
    int sy=h-23+(int)(3.0f*cosf(phase)), radius=30+(int)(beat*2);
    for (int y=0;y<=h;y++) {
        if (!(y&3)) mv_pump();
        int k=y*64/h;
        uint16_t sky=k<32?mix(RGB(9,5,43),RGB(86,15,130),k)
                   :mix(RGB(86,15,130),RGB(255,52,125),k-32);
        for (int x=0;x<W;x++) {
            int d=(x-sx)*(x-sx)+(y-sy)*(y-sy);
            int glow=clamp(25-d/105,0,25);
            dst[y*W+x]=mix(sky,RGB(243,48,90),glow);
        }
    }
    stars(dst,h,time,75);
    for (int y=0;y<=h;y++) {
        if (!(y&15)) mv_pump();
        int dy=y-sy;
        if (dy<-radius || dy>radius) continue;
        int t=(dy+radius)*32/radius;
        uint16_t sun=t<=32?mix(RGB(255,252,162),RGB(255,156,44),t)
                          :mix(RGB(255,156,44),RGB(255,38,155),t-32);
        int width=(int)sqrtf((float)(radius*radius-dy*dy));
        int line=dy+9;
        if (line>=0 && line%5<1+line/15) {
            for (int x=sx-width;x<=sx+width;x++)
                dst[y*W+x]=mix(dst[y*W+x],RGB(107,8,101),clamp(7+line/3,0,24));
            continue;
        }
        for (int x=sx-width;x<=sx+width;x++) dst[y*W+x]=sun;
    }
    for (int y=h+1;y<H;y++) {
        if (!(y&1)) mv_pump();
        float z=269.7f/(y-h), k=93.0f/z;
        int mid=(int)((CX+k*track(z,phase))*256.0f);
        float wz=z-0.8f+travel;
        float dz=wz-(int)(wz+0.5f);
        float d=(dz<0?-dz:dz)*(y-h)/z;
        int pitch=(int)(k*256), rail=(int)(pitch*2.35f);
        int light=clamp((int)(31.0f-d*22.0f),0,30);
        if (z>18) light=9;
        int depth=clamp(y-h,0,32);
        uint16_t beam=mix(RGB(255,56,124),RGB(225,38,251),depth);
        uint16_t base=mix(RGB(154,23,130),RGB(13,7,44),depth);
        for (int x=0;x<W;x++) {
            int u=x*256-mid;
            if (u<0) u=-u;
            int a=u%pitch;
            if (a>pitch/2) a=pitch-a;
            int l=clamp(29-a/11,0,29);
            uint16_t c=mix(base,beam,l>light?l:light);
            int r=rail-u;
            if (r<0) r=-r;
            if (r<1700) c=mix(c,RGB(255,34,154),(1700-r)/57);
            if (r<320) c=mix(c,RGB(255,233,222),(320-r)/10);
            dst[y*W+x]=c;
        }
    }
    peaks(dst,h,travel,phase,-1);
    peaks(dst,h,travel,phase,1);
}

/* Mirror garden. Camera looks along +Z from (0, 0, 0). A reflected ray
 * meets either a second sphere, the tiled ground, or the studio sky. */
typedef struct {float x,y,z;} Vec;
typedef struct { Vec centre; float radius, invRadius, c; } Ball;
enum { BALLS=3 };
typedef struct {
    Ball ball[BALLS];
    float foc, height, ca, sa;
    int horizon;
    uint16_t sky[256], floor[2][256], mirror[2][256];
    uint8_t noise[32][32];
} Studio;
_Static_assert(sizeof(Studio) <= 42000, "MV scratch too small");

static inline float dot(Vec a, Vec b)
{
    return a.x*b.x + a.y*b.y + a.z*b.z;
}

static inline Vec sub(Vec a, Vec b)
{
    return (Vec){a.x-b.x,a.y-b.y,a.z-b.z};
}

static inline Vec add_scaled(Vec a, Vec b, float k)
{
    return (Vec){a.x+k*b.x,a.y+k*b.y,a.z+k*b.z};
}

static inline Vec scale3(Vec a,float k)
{
    return (Vec){a.x*k,a.y*k,a.z*k};
}

static Ball sphere(float x,float y,float z,float radius)
{
    Vec p={x,y,z};
    return (Ball){p,radius,1.0f/radius,dot(p,p)-radius*radius};
}

static void palette(Studio *s)
{
    for (int i=0;i<256;i++) {
        uint16_t bright=mix(RGB(255,205,162),RGB(134,168,228),clamp(i/2,0,32));
        uint16_t dark=mix(RGB(128,55,139),RGB(8,12,42),clamp(i/2,0,32));
        int k=clamp(i/5,0,32);
        s->floor[0][i]=mix(dark,RGB(33,17,72),k);
        s->floor[1][i]=mix(bright,RGB(233,225,255),k);
        /* The reflected ground footprint grows sharply near grazing rays.
         * Fade its highest frequencies into the colour of the horizon. */
        uint16_t haze=mix(RGB(255,174,117),RGB(113,81,164),clamp((i-14)/2,0,32));
        for (int j=0;j<2;j++)
            s->mirror[j][i]=mix(haze,s->floor[j][i],clamp((i-32)/3,0,30));
        if (i<16) s->sky[i]=mix(RGB(255,251,239),RGB(255,148,105),i*2);
        else if (i<64) s->sky[i]=mix(RGB(255,148,105),RGB(78,64,182),(i-16)*32/48);
        else if (i<170) s->sky[i]=mix(RGB(78,64,182),RGB(7,12,48),(i-64)*32/106);
        else s->sky[i]=mix(RGB(7,12,48),RGB(110,195,255),(i-170)*32/85);
    }
    for (int y=0;y<32;y++)
        for (int x=0;x<32;x++) s->noise[y][x]=(uint8_t)hash(y*32+x);
}

static int cloud(const Studio *s,int x,int y)
{
    int i=(x>>4)&31, j=(y>>4)&31, k=(i+1)&31;
    const uint8_t *p=s->noise[j], *q=s->noise[(j+1)&31];
    int a=p[i]*16+(p[k]-p[i])*(x&15), b=q[i]*16+(q[k]-q[i])*(x&15);
    return (a*16+(b-a)*(y&15))>>8;
}

static void night(uint16_t *dst,const Studio *s,float time,float phase)
{
    int h=s->horizon;
    for (int y=0;y<h;y++) {
        if (y%3==0) mv_pump();
        int alt=h-y;
        uint16_t dusk=alt<14?mix(RGB(255,179,142),RGB(109,35,144),alt*32/14)
                            :mix(RGB(109,35,144),RGB(4,7,37),clamp((alt-14)*2,0,32));
        int bend=(int)(9.0f*sinf(phase+y*0.064f)), drift=(int)(22*time);
        for (int x=0;x<W;x++) {
            int v=x+3*y-149+bend;
            int a=cloud(s,x+drift,y*2);
            int b=cloud(s,3*x+drift*2,y*6);
            int d=v+(a-128)/5+(b-128)/10;
            if (d<0) d=-d;
            int glow=clamp(33-d/2+(a+b-256)/15,0,32);
            uint16_t tint=mix(RGB(214,45,187),RGB(29,168,238),clamp((x-y+12)/3,0,32));
            uint16_t c=mix(dusk,tint,glow);
            if (d<10) c=mix(c,RGB(189,229,255),clamp(21-d*2+(b-128)/10,0,29));
            dst[y*W+x]=c;
        }
    }
    stars(dst,h,time,185);
}

static void floorplane(uint16_t *dst,const Studio *s)
{
    for (int y=s->horizon;y<H;y++) {
        if (y%3==0) mv_pump();
        float slope=s->height/(y-s->horizon+0.5f), z=slope*s->foc;
        float shadow[BALLS],rad[BALLS];
        for (int i=0;i<BALLS;i++) {
            const Ball *b=s->ball+i;
            float gap=s->height+b->centre.y-b->radius;
            float r=b->radius+0.25f+gap*0.6f;
            float dz=z-b->centre.z;
            rad[i]=1.0f/(r*r);
            shadow[i]=1.0f-gap*0.28f-dz*dz*rad[i];
        }
        int k=clamp((int)((y-s->horizon)*350.0f/s->foc),0,255);
        uint16_t dark=s->floor[0][k], bright=s->floor[1][k];
        int fog=clamp(40-2*(y-s->horizon),0,32);
        int u=(int)((z*s->sa-slope*CX*s->ca)*4096.0f);
        int v=(int)((z*s->ca+slope*CX*s->sa)*4096.0f);
        int du=(int)(slope*s->ca*4096.0f), dv=(int)(-slope*s->sa*4096.0f);
        for (int x=0;x<W;x++,u+=du,v+=dv) {
            float world=(x-CX)*slope;
            float shade=0.0f;
            for (int i=0;i<BALLS;i++) {
                float dx=world-s->ball[i].centre.x;
                float a=shadow[i]-dx*dx*rad[i];
                if (a>shade) shade=a;
            }
            uint16_t c=(u^v)&4096?bright:dark;
            if (fog) c=mix(c,RGB(255,139,155),fog);
            if (shade>0.0f) c=mix(c,RGB(11,6,32),(int)(30*shade*shade));
            dst[y*W+x]=c;
        }
    }
}

static inline uint16_t environment(const Studio *s, Vec p, Vec ray)
{
    if (ray.y < -0.025f) {
        float t=-(s->height+p.y)/ray.y;
        float x=p.x+ray.x*t, z=p.z+ray.z*t;
        int u=(int)(2048.0f+x*s->ca+z*s->sa);
        int v=(int)(2048.0f+z*s->ca-x*s->sa);
        return s->mirror[(u^v)&1][clamp((int)(-ray.y*255.0f),0,255)];
    }
    int level=clamp((int)(ray.y*255.0f),0,255);
    uint16_t c=s->sky[level];
    float red=ray.x*0.80f+ray.y*0.35f+ray.z*0.47f;
    if (red>0.68f) c=mix(c,RGB(255,49,150),clamp((int)((red-0.68f)*99),0,32));
    if (ray.x< -0.6f) c=mix(c,RGB(19,210,255),(int)((-ray.x-0.6f)*70));
    return c;
}

static uint16_t chrome(const Studio *s, int id, Vec p, Vec n, Vec ray, float view)
{
    Vec r=add_scaled(ray,n,2.0f*view);
    uint16_t colour=0;
    float best=100.0f;
    /* Secondary intersection with both other spheres. Direction is unit
     * length, so the perpendicular distance comes from one dot product. */
    for (int i=0;i<BALLS;i++) {
        if (i==id) continue;
        const Ball *b=s->ball+i;
        Vec rel=sub(b->centre,p);
        float proj=dot(rel,r);
        if (proj<=0.0f) continue;
        float h2=proj*proj-dot(rel,rel)+b->radius*b->radius;
        if (h2<=0.0f) continue;
        float height=sqrtf(h2), t=proj-height;
        if (t>=best) continue;
        best=t;
        Vec q=add_scaled(p,r,t);
        Vec nr=scale3(sub(q,b->centre),b->invRadius);
        Vec sr=add_scaled(r,nr,2.0f*height*b->invRadius);
        colour=mix(environment(s,q,sr),RGB(13,6,36),7);
    }
    if (best==100.0f) colour=environment(s,p,r);
    /* Broad coloured softboxes plus one crisp key-light reflection. */
    float light=-0.43f*r.x+0.64f*r.y-0.636f*r.z;
    if (light>0.78f) {
        float f=(light-0.78f)*4.55f;
        colour=mix(colour,RGB(211,249,255),clamp((int)(f*f*30),0,32));
        if (light>0.989f) colour=0xffff;
    }
    if (r.x>0.78f && r.y>0.08f && r.y<0.53f && r.z<0.0f)
        colour=mix(colour,RGB(255,222,237),25);
    if (view<0.55f) {
        float rim=0.55f-view;
        colour=mix(colour,n.x<0?RGB(80,221,255):RGB(255,142,198),(int)(rim*rim*98.0f));
    }
    return colour;
}

static void draw_ball(uint16_t *dst,const Studio *s,int id,int mirror)
{
    const Ball *ball=s->ball+id;
    Vec b=ball->centre;
    if (mirror) b.y=-2.0f*s->height-b.y;
    float c=mirror?dot(b,b)-ball->radius*ball->radius:ball->c;
    float f=s->foc;
    int centreX=CX+(int)(b.x*f/b.z), centreY=s->horizon-(int)(b.y*f/b.z);
    int span=(int)(ball->radius*f/b.z*1.42f)+3;
    int x0=clamp(centreX-span,0,W), x1=clamp(centreX+span,0,W);
    int y0=clamp(centreY-span,mirror?s->horizon:0,H), y1=clamp(centreY+span,0,H);
    int shine=0;
    float brightest=0.96f;
    int pumpMask=mirror?7:id?3:1;
    for (int y=y0;y<y1;y++) {
        if (!(y&pumpMask)) mv_pump();
        float dy=s->horizon-y-0.5f;
        float yz=dy*dy+f*f, byz=dy*b.y+f*b.z;
        for (int x=x0;x<x1;x++) {
            float dx=(float)(x-CX);
            float a=dx*dx+yz, proj=dx*b.x+byz;
            float det=proj*proj-a*c;
            if (det<=0.0f) continue;
            float h=sqrtf(det), t=(proj-h)/a;
            Vec p={dx*t,dy*t,f*t};
            Vec n=scale3(sub(p,b),ball->invRadius);
            uint16_t *pixel=dst+y*W+x;
            if (mirror) {
                float edge=h*ball->invRadius/f;
                if (edge>1.0f) edge=1.0f;
                int alpha=clamp((int)((1.8f+s->height+p.y)*15.0f*edge),0,20);
                uint16_t tint=n.y>0.24f?RGB(19,14,61):RGB(103,138,240);
                *pixel=mix(*pixel,tint,alpha);
            } else {
                float norm=1.0f/sqrtf(a);
                Vec d={dx*norm,dy*norm,f*norm};
                float view=h*norm*ball->invRadius;
                uint16_t col=chrome(s,id,p,n,d,view);
                *pixel=view<0.18f?mix(*pixel,col,(int)(view*177.0f)):col;
                float spec=(-0.43f*d.x+0.64f*d.y-0.636f*d.z)
                           +2.0f*view*(-0.43f*n.x+0.64f*n.y-0.636f*n.z);
                if (spec>brightest) { brightest=spec; shine=y*W+x; }
            }
        }
    }
    if (shine) glint(dst,shine%W,shine/W,id==0?7:4,RGB(223,243,255));
}

static void studio(uint16_t *dst,Studio *s,unsigned ms)
{
    float time=ms*0.001f, phase=time*(2*PI_F/8);
    float beat=1.0f-(ms%500)*0.002f;
    float spin=0.34f*sinf(phase*2)+0.22f;
    s->foc=104.0f+9.0f*sinf(phase)+2.0f*beat*beat;
    s->height=1.62f+0.36f*sinf(phase*2+1.3f);
    s->horizon=56+(int)(5.0f*sinf(phase*2));
    s->ca=cosf(spin);
    s->sa=sinf(spin);
    float pan=0.46f*sinf(phase*2);
    s->ball[0]=sphere(pan,2.26f-s->height+0.40f*cosf(phase*4),6.5f,1.75f);
    s->ball[1]=sphere(-2.55f+pan,1.17f-s->height+0.25f*sinf(phase*4),5.4f+0.95f*cosf(phase*2),0.88f);
    s->ball[2]=sphere(2.31f+pan,1.12f-s->height+0.34f*cosf(phase*6),4.96f-0.81f*cosf(phase*2),0.74f);
    palette(s);
    night(dst,s,time,phase);
    mv_pump();
    floorplane(dst,s);
    for (int i=0;i<BALLS;i++) draw_ball(dst,s,i,1);
    for (int i=0;i<BALLS;i++) draw_ball(dst,s,i,0);
}

void mv_field(uint16_t *dst, void *scratch, int variant, unsigned ms)
{
    if (variant) studio(dst,scratch,ms);
    else synthwave(dst,ms);
}
