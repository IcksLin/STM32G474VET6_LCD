#include "show_ui.h"
#include "fontlab_mcu.h"
#include <string.h>

ShowMem show_mem;
typedef void (*Render)(uint16_t *,void *,int,unsigned);
static const struct {
    Render draw;
    int variant;
    const char *title,*tech;
    uint16_t ink;
} reels[MV_CHAPTERS]={
    {mv_field,0,"PHOTON",  "01  PERSPECTIVE", 0xfe88},
    {mv_mesh, 0,"TORUS",   "02  RASTERIZER",  0xfde8},
    {mv_flux, 0,"WARP",    "03  UV MAPPING",  0x5fff},
    {mv_field,1,"CHROME",  "04  RAY TRACING", 0xfcb4},
    {mv_mesh, 1,"CORE",    "05  TRIANGLES",   0x4fff},
    {mv_flux, 1,"STARDUST","06  PARTICLES",   0xe59f}
};

void Film_Render(unsigned index,unsigned ms,uint16_t *dst,void *work)
{
    reels[index].draw(dst,work,reels[index].variant,ms);
}

static inline uint16_t avg(unsigned a,unsigned b)
{
    return ((a&0xf7deu)>>1)+((b&0xf7deu)>>1)+(a&b&0x821u);
}

static inline uint16_t mix(unsigned a,unsigned b,unsigned t)
{
    const unsigned mask=0x07e0f81f;
    unsigned x=(a|(a<<16))&mask, y=(b|(b<<16))&mask;
    unsigned z=(x+(((y-x)*t)>>5))&mask;
    return z|(z>>16);
}

/* A pair of rows reuses the vertical average. The right and bottom samples
 * clamp to the last texel. The two DMA strips never alias the source. */
static void expand(uint16_t *dst,const uint16_t *p,const uint16_t *q)
{
    unsigned a=p[0],b=avg(a,q[0]);
    for (int i=0;i<139;++i) {
        unsigned c=p[i+1],d=avg(c,q[i+1]);
        dst[0]=a; dst[1]=avg(a,c);
        dst[280]=b; dst[281]=avg(b,d);
        a=c; b=d;
        dst+=2;
    }
    dst[0]=dst[1]=a;
    dst[280]=dst[281]=b;
}

/* Small 5x7 capitals for the native-resolution motion titles. Each column
 * has its least significant bit at the top. No font arena is live in MV. */
static const uint8_t capitals[][5]={
    {62,81,73,69,62},{0,66,127,64,0},{98,81,73,73,70},{34,65,73,73,54},
    {24,20,18,127,16},{39,69,69,69,57},{62,73,73,73,50},{1,113,9,5,3},
    {54,73,73,73,54},{38,73,73,73,62},
    {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
    {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
    {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
    {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
    {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
    {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},
    {3,4,120,4,3},{97,81,73,69,67}
};

static void label(uint16_t *row,int x,int dy,int scale,const char *s,uint16_t color,int limit)
{
    if ((unsigned)dy>=(unsigned)(scale*7)) return;
    int bit=1<<(dy/scale);
    for (;*s && x<limit;s++,x+=scale*6) {
        if (*s==' ') continue;
        const uint8_t *g=capitals[*s<'A'? *s-'0':*s-'A'+10];
        for (int j=0;j<5;++j) if (g[j]&bit) {
            int left=x+j*scale;
            for (int i=left;i<left+scale && i<limit;++i) row[i]=color;
        }
    }
}

static void grade(const Shot *s,int y,uint16_t *line)
{
    int t=s->ms, id=s->chapter;
    /* Diagonal ink shutter around each cut, and a masked title reveal. */
    int edge=t<4000?t:8000-t;
    if (edge<220) {
        int start=edge*2-y/2-28;
        if (start<0) start=0;
        if (start<280) {
            for (int x=start;x<280;x++) line[x]=0x0043;
            if (start>0) line[start]=reels[id].ink;
        }
    }
    if (t>=250 && t<2250 && y>=162 && y<224) {
        int gate=t<1250?t-250:2250-t;
        int limit=gate>260?260:gate;
        int a=y<182?y-162:(y>209?224-y:15);
        for (int x=12;x<limit;++x) {
            int k=limit-x;
            int shade=k>=52?a:a*k/52;
            line[x]=mix(line[x],0x0043,(unsigned)shade);
        }
        label(line,24,y-180,3,reels[id].title,0xffff,limit);
        label(line,24,y-208,1,reels[id].tech,reels[id].ink,limit);
        if (limit>20 && y>=180 && y<215) line[16]=line[17]=reels[id].ink;
    }
    if (s->fps10 && y>=12 && y<25) {
        unsigned n=(s->fps10+5)/10;
        char msg[]="00 FPS";
        msg[0]+=(n/10)%10; msg[1]+=n%10;
        for (int x=222;x<266;x++) line[x]=mix(line[x],0,21);
        label(line,227,y-15,1,msg,0xffff,266);
    }
}

void Film_Strip(const Shot *s,int y,uint16_t *dst)
{
    for (int j=y;j<y+MV_ROWS;j+=2,dst+=560) {
        const uint16_t *p=s->src+(j>>1)*140;
        expand(dst,p,j<238?p+140:p);
        grade(s,j,dst);
        grade(s,j+1,dst+280);
    }
}

static void rect(uint16_t *p,int top,int x,int y,int w,int h,unsigned c)
{
    for (int j=0;j<h;j++) {
        int at=y+j-top;
        if ((unsigned)at>=80) continue;
        for (int i=x;i<x+w;i++) p[at*280+i]=c;
    }
}

static int type(fl_mcu *f,uint16_t *p,int top,int x,int y,int px,const char *text,uint16_t ink)
{
    if (y+px/2<top || y-px>=top+80) return 0;
    fl_surface565 dst={p,280,80,280};
    fl_text_style st=fl_mcu_style(px,ink);
    return fl_mcu_draw_utf8(f,&dst,x,y-top,&st,text,NULL);
}

/* Panel zero contains a live crop from a renderer. The other two panels
 * only change on navigation. Call with the first FontBench page as dst. */
int Menu_Panel(unsigned selected,unsigned ms,int top,uint16_t *dst)
{
    const uint16_t base=0x0864, pale=0xadd7;
    uint16_t accent=menu[selected].accent;
    if (!top) {
        unsigned scene=menu[selected].id==TAROT?5:menu[selected].id==BENCH?0:1;
        Film_Render(scene,ms%MV_PERIOD,show_mem.mv.half[0],show_mem.mv.work);
        uint16_t *copy=show_mem.bench.page[1];
        memcpy(copy,show_mem.mv.half[0]+140*35,140*46*2);
        for (int y=0;y<80;y++) {
            for (int x=0;x<280;x++) {
                int u=x-67;
                uint16_t c=base;
                if (u>0) {
                    int i=y/2*140+u/2;
                    c=copy[i];
                    if (u&1) c=avg(c,copy[i+1]);
                    if (y&1) c=avg(c,(u&1)?avg(copy[i+140],copy[i+141]):copy[i+140]);
                    int k=(x-90)/3;
                    if (k<0) k=0;
                    if (k>32) k=32;
                    if (y>64) k=k*(80-y)/16;
                    c=mix(base,c,k);
                }
                dst[y*280+x]=c;
            }
        }
    } else for (int i=0;i<FB_PIXELS;i++) dst[i]=base;
    fl_mcu f;
    fl_draw_buffers b={&show_mem.bench.ws,show_mem.bench.edges,FB_POOL,
                       show_mem.bench.unpack,sizeof show_mem.bench.unpack};
    int rc=fl_mcu_init(&f,fb_font_data,fb_font_size,&b);
    if (rc) return rc;
    if (!top) {
        for (int i=0;i<3;i++) for (int j=0;j<10;j++)
            rect(dst,0,20+i*6-j/3,17+j,4,1,i==1?0xffff:accent);
        rc|=type(&f,dst,0,44,27,13,"STM32G474",accent);
        rc|=type(&f,dst,0,15,61,31,"Photon",0xffff);
    } else {
        for (int i=0;i<ITEMS;i++) {
            int y=80+i*40;
            int active=i==(int)selected;
            char no[]={'0',(char)('1'+i),0};
            if (active) {
                rect(dst,top,14,y,252,36,accent);
                for (int j=-6;j<=6;++j)
                    rect(dst,top,247-(j<0?-j:j),y+18+j,3,1,base);
            } else rect(dst,top,14,y+36,252,1,0x1928);
            rc|=type(&f,dst,top,26,y+23,14,no,active?base:pale);
            rc|=type(&f,dst,top,58,y+25,21,menu[i].title,active?base:0xffff);
        }
        rc|=type(&f,dst,top,17,224,13,"SW2",accent);
        rc|=type(&f,dst,top,57,224,13,"Tap next     Hold open / back",pale);
    }
    return rc;
}
