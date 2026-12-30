#include "tarot_app.h"
#include "tarot_scene.h"
#include "tarot_motion.h"
#include "imu660ra.h"
#include "lcd_hw.h"
#include "main.h"

_Static_assert(TAROT_H % TAROT_STRIP == 0, "Use whole strips");

/* One SWD snapshot per finished frame. Counts survive a sensor reconnect. */
volatile struct {
    uint32_t ms, frames, fps10, dma_errors, sensor_ok, ready, samples, errors;
    int32_t x1000, y1000;
    uint32_t card, flicks, deals, centres, busy, max_gap_ms, sensor_hz, buttons;
} g_tarot_diag;

#ifdef SHOW_APP
#include "show_mem.h"
#include "show.h"
#define strips show_mem.tarot.strips
#else
static uint16_t strips[2][TAROT_W*TAROT_STRIP];
#endif
static TarotPose pose;
static uint32_t last_poll, poll_delay, last_sample, last_attempt, last_tick;
static uint32_t frames, samples, seed, mark;
static unsigned faults, page;
static int online, pending;

static void reconnect(void)
{
    online=Imu_Init()==IMU_OK;
    pose=(TarotPose){0};
    TarotMotion_Reset();
    last_attempt=last_poll=HAL_GetTick();
    last_sample=poll_delay=0;
    faults=0;
    if(!online) ++g_tarot_diag.errors;
}

#ifdef SHOW_APP
void Tarot_Tap(void)
{
    pending=1;
    ++g_tarot_diag.buttons;
}

void Tarot_Center(void)
{
    if(pose.ready) {
        TarotMotion_Center();
        ++g_tarot_diag.centres;
    }
}
#else
static void button(uint32_t now)
{
    static uint32_t changed, pressed;
    static int raw, stable, held;
    int down=HAL_GPIO_ReadPin(GPIOD,GPIO_PIN_15)==GPIO_PIN_RESET;
    if(down!=raw) { raw=down; changed=now; }
    if(raw!=stable && now-changed>=24u) {
        stable=raw;
        if(stable) {
            pressed=now;
            held=0;
        } else if(!held) {
            pending=1;
            ++g_tarot_diag.buttons;
        }
    }
    if(stable && !held && now-pressed>=800u) {
        held=1;
        if(pose.ready) {
            TarotMotion_Center();
            ++g_tarot_diag.centres;
        }
    }
}
#endif

static void service(void)
{
    uint32_t now=HAL_GetTick();
#ifdef SHOW_APP
    Show_Poll();
#else
    button(now);
#endif
    if(!online || now-last_poll<poll_delay) return;
    last_poll=now;
    ImuSample s;
    int rc=Imu_Read(&s);
    if(rc==IMU_WAIT) {
        poll_delay=1;
        return;
    }
    if(rc) {
        poll_delay=10;
        ++g_tarot_diag.errors;
        if(++faults>=3) {
            online=0;
            last_attempt=now;
            pose=(TarotPose){0};
        }
        return;
    }
    poll_delay=8;
    faults=0;
    uint32_t tick=DWT->CYCCNT;
    uint32_t gap=last_sample?now-last_sample:10;
    if(gap>g_tarot_diag.max_gap_ms) g_tarot_diag.max_gap_ms=gap;
    float dt=last_sample?(float)(tick-last_tick)/(float)SystemCoreClock:0.01f;
    last_sample=now;
    last_tick=tick;
    ++g_tarot_diag.samples;
    seed^=tick ^ (uint16_t)s.ax ^ ((uint32_t)(uint16_t)s.gy<<16);
    if(TarotMotion_Update(&s,dt,&pose)) {
        pending=1;
        ++g_tarot_diag.flicks;
    }
}

static unsigned draw_card(void)
{
    /* Seven alternatives, no consecutive repeats. Noise and gesture timing
     * vary the order; this shuffle is only for the visual effect. */
    seed^=DWT->CYCCNT;
    seed=seed*1664525u+1013904223u;
    return 1+(TarotScene_Card()+((seed>>8)%(TAROT_CARDS-1)))%TAROT_CARDS;
}

void Tarot_Init(void)
{
#ifdef SHOW_APP
    frames=g_tarot_diag.frames;
    samples=g_tarot_diag.samples;
    pending=0;
    page=0;
#else
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef key={.Pin=GPIO_PIN_15,.Mode=GPIO_MODE_INPUT,.Pull=GPIO_PULLUP};
    HAL_GPIO_Init(GPIOD,&key);
#endif
    if(TarotScene_Init()) Error_Handler();
    reconnect();
#ifndef SHOW_APP
    if(LCD_HW_Init()) Error_Handler();
#endif
    mark=HAL_GetTick();
    TarotScene_Reveal(mark);
}

/* The display has one outstanding DMA at most. The scene and the source
 * page are never changed by a sensor update in the middle of a transfer. */
static int wait_for_dma(void)
{
    uint32_t start=HAL_GetTick();
    while(LCD_HW_IsBusy()) {
        service();
        if(HAL_GetTick()-start>25) {
            LCD_HW_Abort();
            return -1;
        }
    }
    return 0;
}

void Tarot_Frame(void)
{
    uint32_t now=HAL_GetTick();
    if(!online && now-last_attempt>2400u) reconnect();
    service();
    now=HAL_GetTick();
    if(pending) {
        if(!TarotScene_Busy()) {
            TarotScene_Deal(now,draw_card());
            ++g_tarot_diag.deals;
        }
        pending=0;
    }
    if(TarotScene_Begin(now,pose.x,pose.y,online,pose.ready)) Error_Handler();
    uint32_t err=LCD_HW_ErrorCount();
    for(int y=0;y<TAROT_H;y+=TAROT_STRIP) {
        TarotScene_Strip(strips[page],y,TAROT_STRIP);
        service();
        if(wait_for_dma() || LCD_HW_ErrorCount()!=err ||
           LCD_HW_WriteLandscapeRGB565(0,y,TAROT_W,TAROT_STRIP,strips[page])) break;
        page^=1u;
    }
    if(!wait_for_dma() && err==LCD_HW_ErrorCount()) ++g_tarot_diag.frames;
    else LCD_HW_Abort();
    now=HAL_GetTick();
    if(now-mark>=1000u) {
        uint32_t dt=now-mark;
        g_tarot_diag.fps10=((g_tarot_diag.frames-frames)*10000u+dt/2)/dt;
        g_tarot_diag.sensor_hz=((g_tarot_diag.samples-samples)*1000u+dt/2)/dt;
        mark=now;
        frames=g_tarot_diag.frames;
        samples=g_tarot_diag.samples;
    }
    g_tarot_diag.ms=now;
    g_tarot_diag.dma_errors=LCD_HW_ErrorCount();
    g_tarot_diag.sensor_ok=online;
    g_tarot_diag.ready=pose.ready;
    g_tarot_diag.x1000=(int32_t)(pose.x*1000);
    g_tarot_diag.y1000=(int32_t)(pose.y*1000);
    g_tarot_diag.card=TarotScene_Card();
    g_tarot_diag.busy=TarotScene_Busy();
}
