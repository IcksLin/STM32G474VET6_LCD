/* Native replay of the firmware renderer. Writes raw RGB565 frames. */
#include "tarot_scene.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#define CHECK(e) do { if(!(e)) { fprintf(stderr, "line %d: %s\n",__LINE__,#e); exit(1); } } while (0)
static uint16_t panel[1+TAROT_W*TAROT_H+1], full[TAROT_W*TAROT_H];

static void render(FILE *out, uint32_t ms, float x, float y, int ok, int ready)
{
    CHECK(!TarotScene_Begin(ms,x,y,ok,ready));
    panel[0]=0x0ace;
    panel[TAROT_W*TAROT_H+1]=0x9876;
    for(int j=0;j<TAROT_H;j+=TAROT_STRIP) {
        TarotScene_Strip(&panel[1+j*TAROT_W],j,TAROT_STRIP);
    }
    CHECK(panel[0]==0x0ace && panel[TAROT_W*TAROT_H+1]==0x9876);
    if (out) CHECK(fwrite(panel+1,sizeof(full),1,out)==1);
    else {
        TarotScene_Strip(full,0,TAROT_H);
        CHECK(!memcmp(full,panel+1,sizeof full));
    }
}

int main(int argc,char **argv)
{
    CHECK(argc==2);
    CHECK(!TarotScene_Init());
    CHECK(TarotScene_Card()==1 && !TarotScene_Busy());
    TarotScene_Reveal(0);
    render(NULL,0,0,0,1,0);
    CHECK(TarotScene_Busy());
    render(NULL,540,0,0,1,1);
    CHECK(TarotScene_Card()==1 && !TarotScene_Busy());
    render(NULL,0,0,0,0,0);
    render(NULL,1,0,0,1,0);
    TarotScene_Deal(100,0);
    CHECK(!TarotScene_Busy());
    FILE *out=fopen(argv[1],"wb");
    CHECK(out);
    for(unsigned i=1;i<=TAROT_CARDS;++i) {
        if(i>1) TarotScene_Deal(1,i);
        render(out,1440,0,0,1,1);
        CHECK(TarotScene_Card()==i && !TarotScene_Busy());
    }
    TarotScene_Deal(UINT32_MAX-400,1);
    TarotScene_Deal(UINT32_MAX-100,2);
    render(NULL,100,.9f,-.8f,1,1);
    CHECK(TarotScene_Busy());
    render(NULL,700,-1,1,1,1);
    CHECK(!TarotScene_Busy() && TarotScene_Card()==1);
    for(unsigned i=0;i<150;++i) {
        uint32_t t=i*40;
        if(i==32) TarotScene_Deal(t,2);
        if(i==79) TarotScene_Deal(t,3);
        if(i==123) TarotScene_Deal(t,1);
        render(out,t,.82f*sinf(t*.00314159f),.59f*sinf(t*.0020944f),1,1);
    }
    CHECK(!fclose(out));
    for (int i=-1;i<=1;i++)
        for(int j=-1;j<=1;j++) {
            TarotScene_Deal(0,TarotScene_Card()%TAROT_CARDS+1);
            for (unsigned t=0;t<=1100;t+=11) render(NULL,t,(float)i,(float)j,1,1);
        }
    puts("8 faces, tilt extremes, wraparound, flip lock and DMA strip equivalence passed");
    return 0;
}
