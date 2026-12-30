/**
 * @file    lcd_hw.c
 * @brief   ST7789 硬件层实现：GPIO/SPI 控制、初始化序列与 RGB565 区域写入。
 * @note    用户自建代码，非 CubeMX 生成。
 */

#include "lcd_hw.h"

#include "spi.h"

#define LCD_CS_PIN  GPIO_PIN_11       /**< 片选引脚。 */
#define LCD_DC_PIN  GPIO_PIN_12       /**< 数据/命令选择引脚。 */
#define LCD_BL_PIN  GPIO_PIN_13       /**< 背光控制引脚。 */

#define LCD_X_OFFSET 0U      /**< 控制器横坐标偏移。 */
#define LCD_Y_OFFSET 20U     /**< 控制器纵坐标偏移（240x320 面板上的可见区偏移）。 */
#define LCD_TIMEOUT  10U     /**< 短命令的阻塞超时，单位毫秒。 */
#define LCD_MADCTL_LANDSCAPE 0xA0U /* MV | MY，物理坐标为 (y, 279 - x)。 */
#define LCD_MADCTL_UNKNOWN   0xFFU

/** @brief 像素 DMA 传输完成回调。 */
static LCD_HW_TxCompleteCallback lcd_tx_complete_cb;
/** @brief 非零表示像素 DMA 正在传输，期间片选保持有效。 */
static volatile uint8_t lcd_dma_active;
static volatile uint8_t lcd_need_recovery;
static volatile uint32_t lcd_errors;
static uint32_t lcd_default_div;
static uint32_t lcd_landscape_div;
static uint8_t lcd_initialized;

/* 只在主循环更新。RAMWR 会将两个地址计数器复位到窗口起点。 */
static struct {
  uint16_t x, y, width, height;
  uint8_t madctl;
} lcd_window;

/**
 * @brief 设置 LCD 片选信号电平
 * @param state 要输出的 GPIO 电平
 */
static void lcd_cs(GPIO_PinState state)
{
  HAL_GPIO_WritePin(GPIOD, LCD_CS_PIN, state);
}

/**
 * @brief 通过 SPI 向 LCD 写入命令字节或数据字节
 * @param is_data 非零表示数据，零表示命令
 * @param data 待发送字节缓冲区
 * @param size 待发送字节数
 * @return HAL_OK 发送成功，其他值表示发送失败
 */
static HAL_StatusTypeDef lcd_write(uint8_t is_data, const uint8_t *data, uint16_t size)
{
  HAL_StatusTypeDef status;

  if (data == NULL || size == 0U) return HAL_ERROR;
  lcd_cs(GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOD, LCD_DC_PIN, is_data ? GPIO_PIN_SET : GPIO_PIN_RESET);
  status = HAL_SPI_Transmit(&hspi1, (uint8_t *)data, size, LCD_TIMEOUT);
  lcd_cs(GPIO_PIN_SET);
  return status;
}

/**
 * @brief 向 LCD 发送一条命令及其可选参数
 * @param command LCD 控制器命令码
 * @param data 命令参数缓冲区，无参数时可为 NULL
 * @param size 命令参数字节数
 * @return HAL_OK 发送成功，其他值表示发送失败
 */
static HAL_StatusTypeDef lcd_command(uint8_t command, const uint8_t *data, uint16_t size)
{
  HAL_StatusTypeDef status = lcd_write(0U, &command, 1U);
  if (status == HAL_OK && size != 0U) status = lcd_write(1U, data, size);
  return status;
}

/* 前一笔命令或 DMA 已等到 FIFO 空、BSY 清零。停用 SPI 后方可修改帧长和分频。 */
static void lcd_spi_format(uint32_t size, uint32_t divisor)
{
  if (hspi1.Init.DataSize == size && hspi1.Init.BaudRatePrescaler == divisor) return;
  __HAL_SPI_DISABLE(&hspi1);
  MODIFY_REG(hspi1.Instance->CR1, SPI_CR1_BR, divisor);
  MODIFY_REG(hspi1.Instance->CR2, SPI_CR2_DS | SPI_CR2_FRXTH,
             size | (size == SPI_DATASIZE_8BIT ? SPI_RXFIFO_THRESHOLD_QF : SPI_RXFIFO_THRESHOLD_HF));
  hspi1.Init.DataSize = size;
  hspi1.Init.BaudRatePrescaler = divisor;
}

/* 切换横竖屏时同步 HAL 和实际 DMA 宽度。普通帧之间保留 DMA 配置。 */
static void lcd_dma_format(uint8_t landscape)
{
  DMA_HandleTypeDef *dma = hspi1.hdmatx;
  uint32_t mem = landscape ? DMA_MDATAALIGN_HALFWORD : DMA_MDATAALIGN_BYTE;
  uint32_t dev = landscape ? DMA_PDATAALIGN_HALFWORD : DMA_PDATAALIGN_BYTE;
  if (dma->Init.MemDataAlignment == mem && dma->Init.PeriphDataAlignment == dev) return;
  __HAL_DMA_DISABLE(dma);
  MODIFY_REG(dma->Instance->CCR, DMA_CCR_MSIZE | DMA_CCR_PSIZE, mem | dev);
  dma->Init.MemDataAlignment = mem;
  dma->Init.PeriphDataAlignment = dev;
}

static HAL_StatusTypeDef lcd_axis(uint8_t command, uint16_t start, uint16_t count)
{
  uint16_t end = (uint16_t)(start + count - 1U);
  uint8_t area[] = {(uint8_t)(start >> 8), (uint8_t)start, (uint8_t)(end >> 8), (uint8_t)end};
  return lcd_command(command, area, sizeof(area));
}

static HAL_StatusTypeDef lcd_set_window(uint16_t x, uint16_t y,
                                        uint16_t width, uint16_t height, uint8_t landscape)
{
  uint8_t madctl = landscape ? LCD_MADCTL_LANDSCAPE : 0U;
  if (madctl != lcd_window.madctl) {
    if (lcd_command(0x36U, &madctl, 1U) != HAL_OK) return HAL_ERROR;
    lcd_window.madctl = madctl;
    lcd_window.width = lcd_window.height = 0U;
  }
  if (lcd_window.x != x || lcd_window.width != width) {
    uint16_t col = (uint16_t)(x + (landscape ? LCD_Y_OFFSET : LCD_X_OFFSET));
    if (lcd_axis(0x2AU, col, width) != HAL_OK) return HAL_ERROR;
    lcd_window.x = x;
    lcd_window.width = width;
  }
  if (lcd_window.y != y || lcd_window.height != height) {
    uint16_t row = (uint16_t)(y + (landscape ? LCD_X_OFFSET : LCD_Y_OFFSET));
    if (lcd_axis(0x2BU, row, height) != HAL_OK) return HAL_ERROR;
    lcd_window.y = y;
    lcd_window.height = height;
  }
  return lcd_command(0x2CU, NULL, 0U);
}

/**
 * @brief 初始化 ST7789 控制器并开启 LCD 背光
 * @return 0 初始化成功，-1 表示 SPI 通信失败
 */
int LCD_HW_Init(void)
{
  static const uint8_t b2[] = {0x0CU, 0x0CU, 0x00U, 0x33U, 0x33U};
  static const uint8_t d0[] = {0xA4U, 0xA1U};
  static const uint8_t e0[] = {0xD0U,0x04U,0x0DU,0x11U,0x13U,0x2BU,0x3FU,
                               0x54U,0x4CU,0x18U,0x0DU,0x0BU,0x1FU,0x23U};
  static const uint8_t e1[] = {0xD0U,0x04U,0x0CU,0x11U,0x13U,0x2CU,0x3FU,
                               0x44U,0x51U,0x2FU,0x1FU,0x1FU,0x20U,0x23U};
  static const struct { uint8_t command; uint8_t value; } single[] = {
    {0x36U,0x00U}, {0x3AU,0x05U}, {0xB7U,0x35U}, {0xBBU,0x19U},
    {0xC0U,0x2CU}, {0xC2U,0x01U}, {0xC3U,0x12U}, {0xC4U,0x20U},
    {0xC6U,0x0FU}
  };
  uint32_t i;

  if (lcd_dma_active || hspi1.hdmatx == NULL) return -1;
  if (!lcd_initialized) lcd_default_div = hspi1.Init.BaudRatePrescaler;
  lcd_initialized = 0U;
#if defined(LCD_HW_SPI_DIV4) && LCD_HW_SPI_DIV4
  lcd_landscape_div = SPI_BAUDRATEPRESCALER_4;
#else
  lcd_landscape_div = lcd_default_div;
#endif
  lcd_spi_format(SPI_DATASIZE_8BIT, lcd_default_div);
  lcd_window.madctl = LCD_MADCTL_UNKNOWN;
  /* PB3 SCK、PB5 MOSI。CubeMX 默认低速沿不适合连续高速写屏。 */
  SET_BIT(GPIOB->OSPEEDR, GPIO_OSPEEDR_OSPEED3 | GPIO_OSPEEDR_OSPEED5);
  lcd_cs(GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOD, LCD_DC_PIN, GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOD, LCD_BL_PIN, GPIO_PIN_RESET);

  for (i = 0U; i < sizeof(single) / sizeof(single[0]); ++i) {
    if (lcd_command(single[i].command, &single[i].value, 1U) != HAL_OK) return -1;
  }
  if (lcd_command(0xB2U, b2, sizeof(b2)) != HAL_OK ||
      lcd_command(0xD0U, d0, sizeof(d0)) != HAL_OK ||
      lcd_command(0xE0U, e0, sizeof(e0)) != HAL_OK ||
      lcd_command(0xE1U, e1, sizeof(e1)) != HAL_OK ||
      lcd_command(0x21U, NULL, 0U) != HAL_OK ||
      lcd_command(0x11U, NULL, 0U) != HAL_OK) return -1;
  HAL_Delay(120U);
  if (lcd_command(0x29U, NULL, 0U) != HAL_OK) return -1;
  lcd_window.madctl = 0U;
  lcd_window.width = lcd_window.height = 0U;
  HAL_GPIO_WritePin(GPIOD, LCD_BL_PIN, GPIO_PIN_SET);
  lcd_initialized = 1U;
  return 0;
}

int LCD_HW_SetLandscapeDiv(unsigned div)
{
  if (!lcd_initialized || lcd_dma_active || (div != 4U && div != 8U)) return -1;
  lcd_landscape_div = div == 4U ? SPI_BAUDRATEPRESCALER_4 : SPI_BAUDRATEPRESCALER_8;
  return 0;
}

uint8_t LCD_HW_IsBusy(void)
{
  return lcd_dma_active;
}

uint32_t LCD_HW_ErrorCount(void)
{
  return lcd_errors;
}

int LCD_HW_Abort(void)
{
  if (!lcd_initialized) return -1;
  /* 先阻止旧 DMA 中断发布完成，再停止传输。硬复位 SPI 清空可能残留的 FIFO。 */
  uint32_t irq_enabled = NVIC_GetEnableIRQ(DMA1_Channel1_IRQn);
  HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
  if (lcd_dma_active) ++lcd_errors;
  lcd_cs(GPIO_PIN_SET);
  CLEAR_BIT(hspi1.Instance->CR2, SPI_CR2_TXDMAEN);
  if (hspi1.hdmatx->State == HAL_DMA_STATE_BUSY) (void)HAL_DMA_Abort(hspi1.hdmatx);
  HAL_NVIC_ClearPendingIRQ(DMA1_Channel1_IRQn);
  __HAL_RCC_SPI1_FORCE_RESET();
  __HAL_RCC_SPI1_RELEASE_RESET();
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  lcd_need_recovery = (HAL_SPI_Init(&hspi1) != HAL_OK);
  lcd_window.madctl = LCD_MADCTL_UNKNOWN;
  lcd_dma_active = 0U;
  if (irq_enabled) HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
  return lcd_need_recovery ? -1 : 0;
}

static int lcd_submit(uint16_t x, uint16_t y, uint16_t width, uint16_t height,
                      const uint16_t *pixels, uint8_t landscape)
{
  uint16_t cols = landscape ? LCD_HW_HEIGHT : LCD_HW_WIDTH;
  uint16_t rows = landscape ? LCD_HW_WIDTH : LCD_HW_HEIGHT;
  if (!lcd_initialized || lcd_dma_active || !pixels || !width || !height ||
      x >= cols || y >= rows || width > cols - x || height > rows - y ||
      (landscape && ((uintptr_t)pixels & 1U))) return -1;

  uint32_t count = (uint32_t)width * height * (landscape ? 1U : 2U);
  if (count > UINT16_MAX) return -1;
  if (lcd_need_recovery && LCD_HW_Abort() != 0) return -1;
  uint32_t divisor = landscape ? lcd_landscape_div : lcd_default_div;
  lcd_spi_format(SPI_DATASIZE_8BIT, divisor);
  if (lcd_set_window(x, y, width, height, landscape) != HAL_OK) goto error;

  /* MSB first 的 16 位 SPI 直接发送 RGB565，无需逐像素交换字节。 */
  if (landscape) lcd_spi_format(SPI_DATASIZE_16BIT, divisor);
  lcd_dma_format(landscape);
  lcd_cs(GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOD, LCD_DC_PIN, GPIO_PIN_SET);
  __DMB();
  lcd_dma_active = 1U;
  if (HAL_SPI_Transmit_DMA(&hspi1, (uint8_t *)pixels, (uint16_t)count) == HAL_OK) return 0;
error:
  lcd_cs(GPIO_PIN_SET);
  ++lcd_errors;
  lcd_need_recovery = 1U;
  lcd_dma_active = 0U;
  return -1;
}

int LCD_HW_WriteAreaRGB565(uint16_t x, uint16_t y, uint16_t width,
                           uint16_t height, const uint16_t *pixels)
{
  return lcd_submit(x, y, width, height, pixels, 0U);
}

int LCD_HW_WriteLandscapeRGB565(uint16_t x, uint16_t y, uint16_t width,
                                uint16_t height, const uint16_t *pixels)
{
  return lcd_submit(x, y, width, height, pixels, 1U);
}

void LCD_HW_SetTxCompleteCallback(LCD_HW_TxCompleteCallback callback)
{
  lcd_tx_complete_cb = callback;
}

void LCD_HW_HandleTxComplete(void)
{
  if (lcd_dma_active == 0U) return;
  lcd_cs(GPIO_PIN_SET);
  lcd_dma_active = 0U;
  if (lcd_tx_complete_cb != NULL) {
    lcd_tx_complete_cb();
  }
}

void LCD_HW_HandleTxError(void)
{
  if (lcd_dma_active == 0U) return;
  ++lcd_errors;
  lcd_need_recovery = 1U;
  LCD_HW_HandleTxComplete();
}
