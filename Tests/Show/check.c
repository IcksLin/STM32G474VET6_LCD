/* Run the actual navigation and all six renderers against guarded buffers. */
#include "show_ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void keys(void)
{
    Navigation n={HOME,0};
    ShowKey k={0};
    /* Bounce, single short release, then a hold across the HAL tick wrap. */
    assert(Key_Update(&k,1,0,NEXT,1)==IDLE);
    assert(Key_Update(&k,0,4,NEXT,1)==IDLE);
    assert(Key_Update(&k,1,10,NEXT,1)==IDLE);
    assert(Key_Update(&k,1,30,NEXT,1)==IDLE);
    assert(Key_Update(&k,0,65,NEXT,1)==IDLE);
    assert(Key_Update(&k,0,84,NEXT,1)==IDLE);
    Navigate(&n,Key_Update(&k,0,85,NEXT,1));
    assert(n.cursor==1 && n.mode==HOME);
    uint32_t t=UINT32_MAX-300;
    assert(Key_Update(&k,1,t,NEXT,1)==IDLE);
    assert(Key_Update(&k,1,t+20,NEXT,1)==IDLE);
    assert(Key_Update(&k,1,t+619,NEXT,1)==IDLE);
    Navigate(&n,Key_Update(&k,1,t+620,NEXT,1));
    assert(n.mode==TAROT);
    assert(Key_Update(&k,1,t+700,NEXT,1)==IDLE);
    assert(Key_Update(&k,0,t+701,NEXT,1)==IDLE);
    assert(Key_Update(&k,0,t+721,NEXT,1)==IDLE);
    assert(Navigate(&n,NEXT)==NEXT && n.mode==TAROT && n.cursor==1);
    Navigate(&n,HOLD);
    Navigate(&n,PREV);
    Navigate(&n,PREV);
    Navigate(&n,ENTER);
    assert(n.mode==BENCH && n.cursor==2);
    Navigate(&n,BACK);
    Navigate(&n,NEXT);
    Navigate(&n,HOLD);
    assert(n.mode==MOVIE && n.cursor==0);
    Navigate(&n,HOLD);
    assert(n.mode==HOME);
}

#define GUARDED(name,type,len) static struct { uint64_t a; type pixels[len]; uint64_t b; } name
GUARDED(work,uint64_t,42000/8);
GUARDED(frame,uint16_t,140*120);
GUARDED(strip,uint16_t,MV_ROWS*280);

static void check_frame(unsigned id,unsigned ms)
{
    uint16_t *ref=show_mem.mv.half[0];
    for (int fill=0;fill<=1;fill++) {
        uint64_t guard=fill?UINT64_MAX:0;
        memset(&frame,fill*255,sizeof frame);
        memset(&work,fill*255,sizeof work);
        Film_Render(id,ms,frame.pixels,work.pixels);
        assert(frame.a==guard && frame.b==guard && work.a==guard && work.b==guard);
        if (!fill) memcpy(ref,frame.pixels,sizeof frame.pixels);
        else assert(!memcmp(ref,frame.pixels,sizeof frame.pixels));
        Shot s={id,ms,fill?337:0,frame.pixels};
        for (int y=0;y<240;y+=MV_ROWS) {
            memset(&strip,fill*255,sizeof strip);
            Film_Strip(&s,y,strip.pixels);
            assert(strip.a==guard && strip.b==guard);
        }
        assert(!memcmp(ref,frame.pixels,sizeof frame.pixels));
    }
}

int main(int argc,char **argv)
{
    keys();
    unsigned step=argc==2 && !strcmp(argv[1],"--sweep")?1:43;
    static const int boundaries[]={0,1,219,220,249,250,251,509,510,1990,2249,2250,7780,7999};
    for (unsigned id=0;id<MV_CHAPTERS;++id) {
        for (unsigned ms=0;ms<MV_PERIOD;ms+=step) check_frame(id,ms);
        for (unsigned i=0;i<sizeof boundaries/sizeof boundaries[0];i++) check_frame(id,boundaries[i]);
    }
    puts("PASS: key timing, navigation, frame repeatability, scratch and strip guards");
    return 0;
}
