/* Two real-time, depth-tested triangle studies for the 140 x 120 display pass.
 * All clocks here are chapter-local. No mutable state survives a frame. */
#include <stdint.h>
#include <math.h>
#include <string.h>
#include "mv_pump.h"

enum { W=140, H=120, N=12, SEG=120 };
#define TAU 6.28318530718f
typedef struct { float x,y,z; } V;
typedef struct { float x,y,z; V attr; } Vertex;
typedef struct {
    uint16_t z[H*W];
    Vertex ring[2][N];
    union { V lut[128]; uint16_t haze[16][128]; };
} Storage;
_Static_assert(sizeof(Storage) <= 42000, "MV temporary storage exceeded");
typedef struct {
    Storage *mem;
    uint16_t *rgb;
    V right,down,eye;
    float cx,cy,scale,t,beat;
} View;

static inline V add(V a,V b) { return (V){a.x+b.x,a.y+b.y,a.z+b.z}; }
static inline V sub(V a,V b) { return (V){a.x-b.x,a.y-b.y,a.z-b.z}; }
static inline V mul(V p,float k) { return (V){k*p.x,k*p.y,k*p.z}; }
static inline float dot(V a,V b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
static inline V cross(V a,V b)
{
    return (V){a.y*b.z-b.y*a.z,a.z*b.x-b.z*a.x,a.x*b.y-b.x*a.y};
}
static inline V unit(V a) { return mul(a,1.0f/sqrtf(dot(a,a))); }
static inline V rotate(const View *v,V p)
{
    return (V){dot(v->right,p),dot(v->down,p),dot(v->eye,p)};
}
static void camera(View *v,float a,float b,float c)
{
    const float s=sinf(a),d=cosf(a),u=sinf(b),e=cosf(b),r=sinf(c),f=cosf(c);
    v->right=(V){f*e,f*u*s-r*d,f*u*d+r*s};
    v->down=(V){r*e,r*u*s+f*d,r*u*d-f*s};
    v->eye=(V){-u,e*s,e*d};
}
static inline Vertex project(const View *v,V p)
{
    const float w=1.0f/(1.0f-p.z*0.087f);
    return (Vertex){v->cx+v->scale*w*p.x,v->cy+v->scale*w*p.y,30000.0f*w,{0,0,0}};
}
static inline float positive(float v) { return v>0.0f?v:0.0f; }
static inline float sq(float a) { return a*a; }
static inline unsigned sat(int x) { return x<0?0u:x>255?255u:(unsigned)x; }
static inline uint16_t rgb(int r,int g,int b)
{
    return (uint16_t)(((sat(r)&248)<<8)|((sat(g)&252)<<3)|(sat(b)>>3));
}
static inline uint16_t pack(V c) { return rgb((int)c.x,(int)c.y,(int)c.z); }
static inline uint16_t plus(uint16_t a,V c)
{
    return rgb((a>>8&248)+(int)c.x,(a>>3&252)+(int)c.y,((a&31)<<3)+(int)c.z);
}

/* Finite-radius additive point spread, optionally with diffraction spikes.
 * Test against the surface at every tap so even a partially hidden star clips. */
static void sparkle(View *v,Vertex p,int radius,V ink,int rays)
{
    int x=(int)p.x,y=(int)p.y;
    float scale=1.0f/(float)(radius*radius);
    for(int j=y-radius;j<=y+radius;++j) {
        if((unsigned)j>=H) continue;
        for(int i=x-radius;i<=x+radius;++i) {
            if((unsigned)i>=W) continue;
            unsigned k=(unsigned)(j*W+i);
            if(p.z<v->mem->z[k]) continue;
            float dx=sq(i+0.5f-p.x),dy=sq(j+0.5f-p.y),r=dx+dy;
            float e=1.0f-scale*r;
            if(e<=0) continue;
            float l=sq(e)/(1.0f+0.52f*r);
            if(rays) l+=0.25f*e*(positive(1.0f-1.8f*dx)+positive(1.0f-1.8f*dy));
            v->rgb[k]=plus(v->rgb[k],mul(ink,l));
        }
    }
}

static uint32_t noise(uint32_t *seed)
{
    *seed=*seed*1664525u+1013904223u;
    return *seed>>16;
}

static void backdrop(View *v,int core)
{
    /* Build two colour lobes in scratch space reused by the copper lookup.
     * Pixel traversal needs only squared integer distance and a table fetch. */
    for(unsigned u=0;u<16;++u) {
        if((u&3u)==0) mv_pump();
        float hue=u/15.0f;
        for(unsigned j=0;j<128;++j) {
            float q=sq(1.0f-j/127.0f)*(1.0f+v->beat*0.42f);
            v->mem->haze[u][j]=rgb(4+(int)(q*(core?92:66)*hue),
                                   6+(int)(q*(core?74:54)*(1-hue)),
                                   18+(int)(q*(core?126:112)));
        }
    }
    uint16_t *out=v->rgb;
    int cx=(int)v->cx,cy=(int)v->cy;
    for(int y=0;y<H;++y) {
        if(y%6==0) mv_pump();
        int q=(y-cy)*(y-cy);
        for(int x=0;x<W;++x) {
            int dither=((x^y)&1);
            int r=((x-cx)*(x-cx)+q+(dither<<7))>>6;
            int hue=(x*6+y+dither*32)>>6;
            *out++=v->mem->haze[hue][r>127?127:r];
        }
    }
    uint32_t seed=1873;
    float sn=sinf(0.09f*v->t),cs=cosf(0.09f*v->t);
    for(unsigned i=0;i<230;++i) {
        if(i%115==0) mv_pump();
        float x=(int)(noise(&seed)%200)-100, y=(int)(noise(&seed)%200)-100;
        float k=0.18f+0.82f*(noise(&seed)&255)/255.0f;
        int u=(int)(70+cs*x-sn*y),z=(int)(60+sn*x+cs*y);
        if((unsigned)u>=W || (unsigned)z>=H) continue;
        float power=k*k*(0.65f+0.35f*v->beat);
        V ink=mul((i%3)?(V){124,193,255}:(V){253,180,194},power);
        if(i%13==0) sparkle(v,(Vertex){u+0.5f,z+0.5f,1,{0,0,0}},4,ink,1);
        else v->rgb[z*W+u]=plus(v->rgb[z*W+u],ink);
    }
}

/* Copper studio reflection ramp. Index, rim cosine and softbox half vector
 * are interpolated independently, keeping glints narrower than the triangles. */
static void copper_lut(Storage *s)
{
    static const uint8_t stops[][3]={
        {34,28,62},{255,147,69},{255,201,120},{255,239,192},
        {250,148,57},{184,75,31},{94,29,26},{56,16,29},
        {25,13,35},{134,48,23},{255,149,56},{255,224,148},
        {229,105,41},{128,45,27},{66,22,47},{178,90,65},{255,163,75}
    };
    for(int i=0;i<128;++i) {
        const uint8_t *a=stops[i/8],*b=stops[i/8+1];
        float f=(i&7)*0.125f;
        s->lut[i]=(V){a[0]+f*(b[0]-a[0]),a[1]+f*(b[1]-a[1]),a[2]+f*(b[2]-a[2])};
    }
}
static inline uint16_t copper(const Storage *s,V a)
{
    unsigned idx=(unsigned)(int)a.x;
    V base=s->lut[idx<128?idx:0];
    float rim=sq(positive(1.0f-a.y));
    float f=sq(positive(a.z));
    float shine=sq(sq(sq(sq(f))))*265.0f;
    float gain=0.48f+0.47f*a.y+0.31f*positive(a.z);
    return rgb((int)(base.x*gain+shine+rim*53),
               (int)(base.y*gain+shine+rim*175),
               (int)(base.z*gain+shine+rim*319));
}

/* The core shader receives screen-space distances to all three face edges.
 * A subpixel hot seam and wider penumbra are both limited to the visible face. */
static inline uint16_t crystal(V face,V d)
{
    float m=d.x<d.y?d.x:d.y;
    if(d.z<m) m=d.z;
    float wire=positive(0.94f-m);
    float glow=sq(positive(1.0f-0.34f*m));
    return rgb((int)(face.x+wire*135+glow*16),
               (int)(face.y+wire*169+glow*18),
               (int)(face.z+wire*176+glow*39));
}
static inline int pixel(float p,int end)
{
    int t=(int)(p+0.5f);
    return t<0?0:t>end?end:t;
}
static inline float inv_length(float x,float y) { return 1.0f/sqrtf(x*x+y*y); }

/* Affine scan conversion at pixel centres. Reciprocal depth is linear in
 * screen space. Only the visible winding is rasterized. */
static void triangle(View *v,Vertex a,Vertex b,Vertex c,const V *face)
{
    float bx=b.x-a.x,by=b.y-a.y,cx=c.x-a.x,cy=c.y-a.y;
    float area=bx*cy-cx*by;
    if(area<=0.008f) return;
    if(face) {
        a.attr=(V){area*inv_length(cx-bx,cy-by),0,0};
        b.attr=(V){0,area*inv_length(cx,cy),0};
        c.attr=(V){0,0,area*inv_length(bx,by)};
    }
    float inv=1.0f/area;
    float zx=((b.z-a.z)*cy-(c.z-a.z)*by)*inv;
    float zy=((c.z-a.z)*bx-(b.z-a.z)*cx)*inv;
    V ab=sub(b.attr,a.attr),ac=sub(c.attr,a.attr);
    V dx=mul(sub(mul(ab,cy),mul(ac,by)),inv);
    V dy=mul(sub(mul(ac,bx),mul(ab,cx)),inv);
    const Vertex *p=&a,*q=&b,*r=&c,*tmp;
    if(p->y>q->y) {tmp=p;p=q;q=tmp;}
    if(q->y>r->y) {tmp=q;q=r;r=tmp;}
    if(p->y>q->y) {tmp=p;p=q;q=tmp;}
    int first=pixel(p->y,H),last=pixel(r->y,H);
    if(first==last) return;
    float slope=(r->x-p->x)/(r->y-p->y);
    int middle=pixel(q->y,H);
    for(int half=0;half<2;++half) {
        const Vertex *l=half?q:p,*h=half?r:q;
        int y=half?middle:first,end=half?last:middle;
        if(y>=end) continue;
        float other=(h->x-l->x)/(h->y-l->y);
        float xl=p->x+(y+0.5f-p->y)*slope;
        float xr=l->x+(y+0.5f-l->y)*other;
        for(;y<end;++y,xl+=slope,xr+=other) {
            int x0=pixel(xl<xr?xl:xr,W),x1=pixel(xl<xr?xr:xl,W);
            if(x0>=x1) continue;
            float u=x0+0.5f-a.x,w=y+0.5f-a.y;
            float z=a.z+zx*u+zy*w;
            V d=add(a.attr,add(mul(dx,u),mul(dy,w)));
            int i=y*W+x0;
            for(int x=x0;x<x1;++x,++i,z+=zx,d=add(d,dx)) {
                if(z<=v->mem->z[i]) continue;
                v->mem->z[i]=(uint16_t)z;
                v->rgb[i]=face?crystal(*face,d):copper(v->mem,d);
            }
        }
    }
}

static void knot(View *v)
{
    copper_lut(v->mem);
    camera(v,0.64f*sinf(v->t*1.9f)+0.18f,v->t*1.57f,0.38f+v->t*1.70f);
    float radius=0.535f+0.061f*v->beat+0.025f*cosf(v->t*TAU);
    const float step=TAU/SEG,cs=cosf(step),sn=sinf(step);
    float x=1,y=0;
    for(int i=0;i<=SEG;++i) {
        if((i&1)==0) mv_pump();
        if(i==SEG) { x=1;y=0; }
        float u=x*x-y*y,w=2*x*y,z=w*x+u*y;
        V centre=rotate(v,(V){y+2*w,x-2*u,-z});
        V tangent=unit((V){x+4*u,4*w-y,-3*(u*x-w*y)});
        V axis=unit((V){-tangent.y,tangent.x,0});
        V p=rotate(v,axis),q=rotate(v,cross(tangent,axis));
        Vertex *ring=v->mem->ring[i&1],*prev=v->mem->ring[!(i&1)];
        float f=1,g=0;
        for(int k=0;k<N;++k) {
            V n=add(mul(p,f),mul(q,g));
            V pos=add(centre,mul(n,radius));
            Vertex a=project(v,pos);
            float facing=n.z-0.087f*dot(n,pos);
            float band=0.83f*n.y-0.29f*n.x+0.26f*n.z+0.07f*pos.y;
            a.attr=(V){64+56*band,positive(facing),-0.48f*n.x-0.54f*n.y+0.692f*n.z};
            ring[k]=a;
            float next=0.8660254f*f-0.5f*g;
            g=0.5f*f+0.8660254f*g;
            f=next;
        }
        if(i) for(int k=0;k<N;++k) {
            int j=k==N-1?0:k+1;
            triangle(v,prev[k],prev[j],ring[k],NULL);
            triangle(v,ring[k],prev[j],ring[j],NULL);
        }
        float next=x*cs-y*sn;
        y=y*cs+x*sn;
        x=next;
    }
}

/* A shared unit sphere deformed in object space gives coincident vertices
 * along subdivision boundaries without maintaining a dynamic index buffer. */
static V deformed(const View *v,V p)
{
    float a=sinf(6.2f*p.x+3.1f*p.z+v->t*4.7f);
    float b=cosf(5.7f*p.y-2.6f*p.x-v->t*3.0f);
    float pulse=0.13f+0.19f*v->beat;
    return rotate(v,mul(p,2.20f+0.17f*v->beat+0.25f*a*b+pulse*(a+b)));
}

static void facet(View *v,V a,V b,V c)
{
    V n=cross(sub(b,a),sub(c,a));
    if(n.z<0.087f*dot(a,n)) return;
    n=unit(n);
    V p=mul(add(add(a,b),c),1.0f/3.0f);
    float sky=positive(-0.68f*n.x-0.70f*n.y+0.14f*n.z);
    float blue=positive(0.63f*n.x+0.56f*n.y+0.30f*n.z);
    float fire=positive(0.81f*n.x-0.49f*n.y+0.20f*n.z+0.06f*p.x);
    float core=sq(positive(1.0f-0.31f*(p.x*p.x+p.y*p.y)));
    float light=core*(0.33f+v->beat*0.77f);
    float flash=sq(sq(sky))*135;
    V color={7+blue*79+sq(fire)*320+light*134+flash,
             12+sq(sky)*186+sq(fire)*96+light*114+flash,
             positive(35+sky*170+sq(blue)*167+light*221+flash-sq(fire)*77)};
    triangle(v,project(v,a),project(v,b),project(v,c),&color);
}
static void patch(View *v,V a,V b,V c)
{
    V x=deformed(v,unit(add(a,b))),y=deformed(v,unit(add(b,c))),z=deformed(v,unit(add(c,a)));
    facet(v,deformed(v,a),x,z);
    facet(v,deformed(v,b),y,x);
    facet(v,deformed(v,c),z,y);
    facet(v,x,y,z);
}
static void energy(View *v)
{
    static const uint8_t faces[20][3]={
        {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},{1,5,9},{5,11,4},{11,10,2},
        {10,7,6},{7,1,8},{3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},{4,9,5},{2,4,11},
        {6,2,10},{8,6,7},{9,8,1}
    };
    const float m=0.5257311f,n=0.8506508f;
    const V ico[]={{-m,n,0},{m,n,0},{-m,-n,0},{m,-n,0},{0,-m,n},{0,m,n},
                   {0,-m,-n},{0,m,-n},{n,0,-m},{n,0,m},{-n,0,-m},{-n,0,m}};
    camera(v,v->t*0.78f,0.6f+v->t*1.32f,-0.66f*v->t);
    for(int i=0;i<20;++i) {
        mv_pump();
        V a=ico[faces[i][0]],b=ico[faces[i][1]],c=ico[faces[i][2]];
        V x=unit(add(a,b)),y=unit(add(b,c)),z=unit(add(c,a));
        patch(v,a,x,z); patch(v,b,y,x);
        mv_pump();
        patch(v,c,z,y); patch(v,x,y,z);
    }
}

/* Analytic orbital planes around the mesh. A high-density line of fragments
 * forms the wire. Comets are stronger at the head and fade into the orbit. */
static void orbit(View *v,int index,int core)
{
    float angle=index*1.35f+0.24f*v->t-0.50f;
    float slant=0.31f+0.19f*sinf(v->t*0.93f+index);
    V u={cosf(angle),sinf(angle),0};
    V w={-u.y*slant,u.x*slant,sqrtf(1-slant*slant)};
    float phase=1.66f*index+v->t*(index==0?3.14f:-2.36f);
    float x=cosf(phase),y=sinf(phase);
    const int count=core?384:128;
    float da=TAU/count,s=cosf(da),t=sinf(da);
    float r=(core?3.03f:3.30f)+index*0.20f;
    V color=index==0?(V){88,242,255}:index==1?(V){255,103,48}:(V){173,83,255};
    for(int i=0;i<count;++i) {
        if((i&127)==0) mv_pump();
        Vertex p=project(v,mul(add(mul(u,x),mul(w,y)),r));
        int px=(int)p.x,py=(int)p.y;
        if(i==0) sparkle(v,p,9,mul(color,1.8f+v->beat),1);
        if(!core && i && i<18 && (i%3)==0)
            sparkle(v,p,3,mul(color,0.98f-i*0.048f),0);
        if((unsigned)px<W && (unsigned)py<H) {
            unsigned k=(unsigned)(py*W+px);
            if(p.z>v->mem->z[k]) {
                float brightness=core?0.32f+sq(positive(1.0f-i*0.028f)):0.56f;
                if(core || (i&3)==0)
                    v->rgb[k]=plus(v->rgb[k],mul(color,brightness*p.z/35000));
            }
        }
        float next=x*s+y*t;
        y=y*s-x*t; x=next;
    }
}

/* Approximate contact shadows at the crossings of the trefoil. A receiver
 * samples two locations along the key-light direction in reciprocal depth. */
static void contacts(View *v)
{
    for(int y=4;y<H;++y) {
        if((y&7)==0) mv_pump();
        for(int x=3;x<W;++x) {
            int k=y*W+x, z=v->mem->z[k];
            if(!z || v->mem->z[k-4*W-3]<z+3400) continue;
            unsigned a=v->rgb[k],half=(a&0xf7deu)>>1,quarter=(a&0xe79cu)>>2;
            v->rgb[k]=v->mem->z[k-2*W-1]>z+2400 ? (uint16_t)half : (uint16_t)(half+quarter);
        }
    }
}

void mv_mesh(uint16_t *dst,void *scratch,int variant,unsigned ms)
{
    float t=ms*0.001f;
    float beat=sq(sq(1.0f-(ms%500)*0.002f));
    View v={(Storage *)scratch,dst,{0,0,0},{0,0,0},{0,0,0},
            70+3.5f*sinf(1.57f*t),59+2.5f*cosf(1.57f*t),
            (variant?17.2f:16.5f)+1.0f*cosf(t*2.36f)+0.90f*beat,t,beat};
    memset(v.mem->z,0,sizeof v.mem->z);
    backdrop(&v,variant);
    if(variant) energy(&v);
    else { knot(&v); contacts(&v); }
    for(int i=0;i<(variant?3:2);++i) orbit(&v,i,variant);
}
