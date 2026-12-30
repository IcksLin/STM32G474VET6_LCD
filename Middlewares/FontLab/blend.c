#include "blend.h"
#include "blend_pixel.h"

#include <stddef.h>

int fl_blend_init(fl_blend *b, uint16_t *dst, uint16_t width, uint16_t height,
                  uint32_t stride, uint16_t color)
{
    if(!b || !dst || !width || !height || stride < width)
    {
        return -1;
    }
#if SIZE_MAX <= UINT32_MAX
    /* 在 32 位主机上拒绝字节偏移无法表示的缓冲区。 */
    if((uint64_t)(height - 1u) * stride + width > SIZE_MAX / sizeof(*dst))
    {
        return -1;
    }
#endif
    b->dst = dst;
    b->stride = stride;
    b->width = width;
    b->height = height;
    b->color = color;
    fl_blend_set_dma2d(b, NULL, NULL, 0);
    return 0;
}

void fl_blend_set_dma2d(fl_blend *b, fl_dma2d_fn submit, void *ctx, uint16_t min_len)
{
    if(b)
    {
        b->submit = submit;
        b->dma_ctx = ctx;
        b->min_len = min_len;
    }
}

int fl_blend_sw(uint16_t *dst, const uint8_t *alpha, uint16_t len, uint16_t color)
{
    if(len && (!dst || !alpha))
    {
        return -1;
    }
    for(uint32_t i = 0; i < len; ++i)
    {
        uint8_t a = alpha[i];
        if(a == 255u)
        {
            /* 实心部分无需读取背景。 */
            dst[i] = color;
        }
        else if(a)
        {
            dst[i] = fl_mix565(dst[i], color, a);
        }
    }
    return 0;
}

int fl_blend_span(void *ctx, int32_t x, int32_t y, const uint8_t *alpha, uint16_t len)
{
    fl_blend *b = (fl_blend *)ctx;
    uint16_t *dst;

    if(!b || !b->dst || (len && !alpha))
    {
        return -1;
    }
    /* 先排除 INT32_MIN 等完全不可见的段，避免 -x 或 x + len 溢出。 */
    if(!len || y < 0 || y >= b->height || x >= b->width || x <= -(int32_t)len)
    {
        return 0;
    }
    if(x < 0)
    {
        alpha += -x;
        len = (uint16_t)((int32_t)len + x);
        x = 0;
    }
    if(len > b->width - x)
    {
        len = (uint16_t)(b->width - x);
    }

    dst = b->dst + (size_t)y * b->stride + (size_t)x;
    if(b->submit && len >= b->min_len)
    {
        int status = b->submit(b->dma_ctx, dst, alpha, len, b->color);
        if(status != FL_DMA2D_DECLINED)
        {
            return status <= 0 ? status : -1;
        }
    }
    return fl_blend_sw(dst, alpha, len, b->color);
}
