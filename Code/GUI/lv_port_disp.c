/**
 * @file lv_port_disp.c
 * @brief ST7789 横屏。LVGL 绘制下一块的同时，SPI1 DMA 直接发送上一块。
 */
#include "lv_port_disp.h"
#include "lcd_hw.h"

#if LV_DRAW_BUF_STRIDE_ALIGN > 2 || (defined(LV_COLOR_16_SWAP) && LV_COLOR_16_SWAP)
#error "LCD DMA requires tightly packed, native-endian RGB565"
#endif

#define LV_PORT_DISP_HOR_RES   LCD_HW_HEIGHT
#define LV_PORT_DISP_VER_RES   LCD_HW_WIDTH
#define LV_PORT_DISP_BUF_LINES 16U

static lv_display_t *s_disp;
static uint16_t disp_buf[2][LV_PORT_DISP_HOR_RES * LV_PORT_DISP_BUF_LINES]
    __attribute__((aligned(LV_DRAW_BUF_ALIGN)));

static void lv_port_disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
  /* PARTIAL 模式按脏矩形宽度设置行距。成功后由中断交回此缓冲。 */
  int32_t width = lv_area_get_width(area);
  int32_t height = lv_area_get_height(area);
  if (area->x1 < 0 || area->y1 < 0 || width <= 0 || height <= 0 ||
      area->x2 >= (int32_t)LV_PORT_DISP_HOR_RES || area->y2 >= (int32_t)LV_PORT_DISP_VER_RES ||
      (uint32_t)width * (uint32_t)height > LV_PORT_DISP_HOR_RES * LV_PORT_DISP_BUF_LINES ||
      LCD_HW_WriteLandscapeRGB565((uint16_t)area->x1, (uint16_t)area->y1,
                                 (uint16_t)width, (uint16_t)height, (const uint16_t *)px_map) != 0) {
    lv_display_flush_ready(disp);
  }
}

void LvPortDisp_FlushComplete(void)
{
  lv_display_flush_ready(s_disp);
}

/* LVGL 在下一次提交前调用此函数，返回后会自行清除 flushing 标志。 */
static void lv_port_disp_wait(lv_display_t *disp)
{
  (void)disp;
  uint32_t start = lv_tick_get();
  while (LCD_HW_IsBusy()) {
    if (lv_tick_elaps(start) > 100U) {
      (void)LCD_HW_Abort();
      break;
    }
  }
}

void LvPortDisp_Init(void)
{
  s_disp = lv_display_create(LV_PORT_DISP_HOR_RES, LV_PORT_DISP_VER_RES);
  lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(s_disp, lv_port_disp_flush);
  lv_display_set_flush_wait_cb(s_disp, lv_port_disp_wait);
  lv_display_set_buffers(s_disp, disp_buf[0], disp_buf[1], sizeof(disp_buf[0]),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  LCD_HW_SetTxCompleteCallback(LvPortDisp_FlushComplete);
}
