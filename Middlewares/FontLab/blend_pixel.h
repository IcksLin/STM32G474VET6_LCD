#ifndef FL_BLEND_PIXEL_H
#define FL_BLEND_PIXEL_H

#include <stdint.h>

/* R、B 分别放在高低半字。加权、舍入和校正后最多 8064，不会跨半字进位。 */
static inline uint32_t fl_red_blue(uint32_t pixel)
{
    return (pixel | (pixel << 5)) & UINT32_C(0x001f001f);
}

/*
 * 整数通道加权和 s 不超过 63 × 255。令 v = s + 128，
 * (v + (v >> 8)) >> 8 在该范围内精确等于 (s + 127) / 255。
 * R、B 的校正量各自保留 5 位，阻断高半字向低半字的串扰。
 * G 保持原来的 5 位偏移，最后掩码丢弃这 5 位，舍入结果不变。
 * 调用方先分流透明和实心像素，避免对这些像素读取背景。
 */
static inline uint16_t fl_mix565(uint16_t bg, uint16_t color, uint8_t alpha)
{
    uint32_t a = alpha;
    uint32_t inv = 255u - a;
    uint32_t rb = fl_red_blue(bg) * inv + fl_red_blue(color) * a + UINT32_C(0x00800080);
    uint32_t g = (bg & 0x07e0u) * inv + (color & 0x07e0u) * a + (128u << 5);
    rb += (rb >> 8) & UINT32_C(0x001f001f);
    g += g >> 8;
    return (uint16_t)(((rb >> 13) & 0xf800u) | ((g >> 8) & 0x07e0u) | ((rb >> 8) & 31u));
}

#endif
