#include "show_ui.h"
#include "mv_pump.h"
#include "tarot_app.h"
#include "fb_app.h"
#include "fb_bench.h"
#include "main.h"
#include "lcd_hw.h"
#include <string.h>

/* SWD ABI. Only command may be written by the test host. Times in us. */
typedef struct { uint32_t frames, elapsed, render, transfer_work; } ReelStats;
volatile struct {
    uint32_t magic, command, ms, mode, cursor, chapter, frames, fps10;
    uint32_t dma_errors, retries, stack, ram10, flash, changes, actions, loops;
    ReelStats reel[MV_CHAPTERS];
} g_show;

static Navigation nav;
static Action event;
static uint32_t key_mark, epoch, menu_mark;
static unsigned full, show_fps, draw_page;
static struct {
    Shot shot;
    unsigned row, ready, page, active;
    uint32_t mark, error, compute, work;
} tx;

void Show_Poll(void)
{
    static ShowKey keys[5];
    uint32_t now=HAL_GetTick();
    if (now==key_mark) return;
    key_mark=now;
    uint32_t mask=~GPIOA->IDR;
    static const Action actions[]={PREV,ENTER,NEXT,BACK,NEXT};
    for (int i=0;i<5;++i) {
        int down=i==4 ? !(GPIOD->IDR&GPIO_PIN_15) : !!(mask&(GPIO_PIN_4<<i));
        Action a=Key_Update(keys+i,down,now,actions[i],i==4);
        if (a && (!event || a==HOLD || a==BACK)) event=a;
    }
}

static void wait_dma(void)
{
    uint32_t t=HAL_GetTick();
    while (LCD_HW_IsBusy()) {
        Show_Poll();
        if (HAL_GetTick()-t>45) {
            ++g_show.retries;
            if (LCD_HW_Abort()) Error_Handler();
            break;
        }
    }
}

static void launch_menu(void)
{
    uint32_t now=HAL_GetTick();
    if (!full && now-menu_mark<65u) {
        __WFI();
        return;
    }
    menu_mark=now;
    uint16_t *p=show_mem.bench.page[0];
    for (int y=0;y<(full?240:80);y+=80) {
        if (Menu_Panel(nav.cursor,now,y,p)) Error_Handler();
        if (LCD_HW_WriteLandscapeRGB565(0,y,280,80,p)) {
            ++g_show.retries;
            return;
        }
        wait_dma();
    }
    full=0;
}

/* The foreground dispatches SPI transactions. The interrupt only finishes
 * a transfer. CPU rendering, upsampling and wire time overlap in steady state.
 * When ready==1 the prepared strip is distinct from the one on the wire. */
void mv_pump(void)
{
    if (!tx.active) return;
    uint32_t begin=DWT->CYCCNT;
    Show_Poll();
    if (tx.row<240) {
        uint16_t *p=show_mem.mv.strips[tx.page];
        if (!tx.ready) {
            Film_Strip(&tx.shot,tx.row,p);
            tx.ready=1;
        }
        if (!LCD_HW_IsBusy()) {
            if (LCD_HW_WriteLandscapeRGB565(0,tx.row,280,MV_ROWS,p)) {
                tx.active=0;
                ++g_show.retries;
            } else {
                tx.page^=1;
                tx.row+=MV_ROWS;
                tx.ready=0;
            }
        }
    }
    tx.work+=DWT->CYCCNT-begin;
}

static uint32_t mark,last,count;
static void drain_film(void)
{
    if (!tx.active) return;
    while (tx.active && tx.row<240) {
        if (HAL_GetTick()-tx.mark>100u) {
            ++g_show.retries;
            tx.active=0;
            if (LCD_HW_Abort()) Error_Handler();
            return;
        }
        if (tx.ready && LCD_HW_IsBusy()) Show_Poll();
        else mv_pump();
    }
    wait_dma();
    if (tx.active && tx.error==LCD_HW_ErrorCount()) {
        uint32_t now=DWT->CYCCNT;
        volatile ReelStats *r=&g_show.reel[tx.shot.chapter];
        ++r->frames;
        r->elapsed+=(now-last)/(SystemCoreClock/1000000u);
        last=now;
        r->render+=tx.compute/(SystemCoreClock/1000000u);
        r->transfer_work+=tx.work/(SystemCoreClock/1000000u);
        ++g_show.frames;
        uint32_t delta=now-mark;
        if (delta>=SystemCoreClock) {
            g_show.fps10=((uint64_t)(g_show.frames-count)*SystemCoreClock*10u+delta/2)/delta;
            mark=now;
            count=g_show.frames;
        }
    }
    tx.active=0;
}

static void film(void)
{
    uint32_t now=HAL_GetTick(), t=now-epoch;
    if (t>=MV_PERIOD*MV_CHAPTERS) {
        epoch+=MV_PERIOD*MV_CHAPTERS;
        t-=MV_PERIOD*MV_CHAPTERS;
        ++g_show.loops;
    }
    unsigned id=t/MV_PERIOD;
    uint16_t *dst=show_mem.mv.half[draw_page];
    uint32_t work=tx.work, start=DWT->CYCCNT;
    Film_Render(id,t%MV_PERIOD,dst,show_mem.mv.work);
    uint32_t compute=(DWT->CYCCNT-start)-(tx.work-work);
    drain_film();
    tx.shot=(Shot){id,t%MV_PERIOD,show_fps?g_show.fps10:0,dst};
    tx.row=tx.ready=tx.work=0;
    tx.mark=HAL_GetTick();
    tx.compute=compute;
    tx.error=LCD_HW_ErrorCount();
    tx.active=1;
    draw_page^=1;
    g_show.chapter=id;
    mv_pump();
}

static void route(Action action)
{
    ++g_show.actions;
    ShowMode old=nav.mode;
    Action local=Navigate(&nav,action);
    if (old!=nav.mode) {
        if (old==MOVIE) drain_film();
        if (old==BENCH) FontBench_Exit();
        wait_dma();
        if (LCD_HW_SetLandscapeDiv(4)) Error_Handler();
        if (nav.mode==TAROT) Tarot_Init();
        if (nav.mode==BENCH) FontBench_Init();
        if (nav.mode==MOVIE) {
            epoch=HAL_GetTick();
            show_fps=draw_page=0;
            g_show.fps10=0;
            mark=last=DWT->CYCCNT;
            count=g_show.frames;
        }
        ++g_show.changes;
    } else if (nav.mode==MOVIE) {
        if (local==ENTER) show_fps^=1;
        else {
            unsigned id=(g_show.chapter+(local==PREV?MV_CHAPTERS-1:1))%MV_CHAPTERS;
            epoch=HAL_GetTick()-id*MV_PERIOD;
        }
    } else if (nav.mode==TAROT) {
        if (local==ENTER) Tarot_Center();
        else Tarot_Tap();
    } else if (nav.mode==BENCH) FontBench_Skip(local==PREV?FB_SCENES-1:1);
    full=1;
    g_show.mode=nav.mode;
    g_show.cursor=nav.cursor;
}

void Show_Init(void)
{
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef pins={.Mode=GPIO_MODE_INPUT,.Pull=GPIO_PULLUP,.Pin=GPIO_PIN_15};
    HAL_GPIO_Init(GPIOD,&pins);
    pins.Pin=GPIO_PIN_4|GPIO_PIN_5|GPIO_PIN_6|GPIO_PIN_7;
    HAL_GPIO_Init(GPIOA,&pins);
    if (fb_baseline() || LCD_HW_Init()) Error_Handler();
    g_show.flash=g_fontbench.flash_used_bytes;
    full=1;
    g_show.magic=0x50484f31u;
}

void Show_Frame(void)
{
    static uint32_t perf;
    Show_Poll();
    if (!event && g_show.command) {
        uint32_t cmd=g_show.command;
        if (cmd>=NEXT && cmd<=BACK) event=(Action)cmd;
        g_show.command=0;
    }
    if (event) {
        Action a=event;
        event=IDLE;
        route(a);
    }
    switch(nav.mode) {
        case HOME: launch_menu(); break;
        case MOVIE: film(); break;
        case TAROT: Tarot_Frame(); break;
        case BENCH: FontBench_Frame(); break;
    }
    uint32_t now=HAL_GetTick();
    g_show.ms=now;
    if (now-perf>=250) {
        g_show.dma_errors=LCD_HW_ErrorCount();
        g_show.ram10=fb_ram_permille();
        g_show.stack=g_fontbench.stack_high_bytes;
        perf=now;
    }
}
