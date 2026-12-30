#include "serial_draw.h"
#include "flc4.h"
#include "serial_row.h"

/* 首个完整遍历成功后，所有命令、坐标和曲线已验证。只要字库和变换
 * 保持不变，后续分带只会改变入池的边数，无需再预生成一遍各带。 */

static int draw(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                uint16_t tolerance, const fl_draw_buffers *buffers,
                uint16_t width, uint16_t height, uint16_t *dst, uint32_t stride,
                uint16_t color, fl_draw_info *info, const fl_rotation *rotation)
{
    if(!font || !font->bytes || font->length < 4 || !buffers || !buffers->ws ||
       (buffers->capacity && !buffers->edges) || !dst || !ppem || ppem > 1024 ||
       !tolerance || tolerance > FL_ONE ||
       !width || !height || width > FL_SIDE || height > FL_SIDE || stride < width)
    {
        return FL_ARGUMENT;
    }
#if SIZE_MAX <= UINT32_MAX
    if((uint64_t)(height - 1u) * stride + width > SIZE_MAX / sizeof(*dst))
    {
        return FL_ARGUMENT;
    }
#endif
    fl_draw_info stats = {0};
    fl_font single;
    if(font->bytes[3] == '4')
    {
        int rc = fl4_extract(font, cp, buffers->scratch, buffers->scratch_size, &single);
        if(rc)
        {
            return rc;
        }
        font = &single;
        stats.glyph_bytes = single.length;
    }

    fl_shape shape;
    uint16_t top = 0, rows = 0;   /* 0 表示初次整字，不裁剪。 */
    while(top < height)
    {
        uint16_t *line = dst + (size_t)top * stride;
        int rc = FL_CAPACITY;
        if(buffers->capacity)
        {
            ++stats.prepares;
            rc = fl_prepare_window(font, cp, ppem, origin, tolerance, top, rows, width,
                                   buffers->edges, buffers->capacity, &shape, rotation);
            if(rc == FL_CAPACITY)
            {
                /* 先剔除窗口外边。仍然不足时只缩短即将绘制的当前带。 */
                if(!rows)
                {
                    rows = height;
                    continue;
                }
                if(rows > 1)
                {
                    rows = (uint16_t)((rows + 1u) / 2u);
                    continue;
                }
            }
            else if(rc)
            {
                return rc;
            }
        }
        if(rc == FL_CAPACITY)
        {
            /* 所有试探都可能中途返回，第一行重放前仍须完整验证一次。 */
            if(!top)
            {
                ++stats.prepares;
                rc = fl_row_rgb565(font, cp, ppem, origin, tolerance, 0, buffers->ws,
                                   width, NULL, color, &stats.advance, rotation);
                if(rc) return rc;
            }
            rows = 1;
            ++stats.prepares;
            ++stats.stream_rows;
            rc = fl_row_rgb565(font, cp, ppem, origin, tolerance, top, buffers->ws,
                               width, line, color, &stats.advance, rotation);
        }
        else
        {
            if(!rows) rows = height;
            stats.advance = shape.advance;
            if(stats.peak_edges < shape.count) stats.peak_edges = shape.count;
            rc = fl_raster_rgb565(&shape, buffers->ws, width, rows, line, stride, color);
        }
        if(rc) return rc;
        ++stats.bands;
        top = (uint16_t)(top + rows);
        uint16_t left = (uint16_t)(height - top);
        rows = 2u * rows < left ? (uint16_t)(2u * rows) : left;
    }
    if(info)
    {
        *info = stats;
    }
    return FL_OK;
}

int fl_draw_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                   uint16_t tolerance, const fl_draw_buffers *buffers,
                   uint16_t width, uint16_t height, uint16_t *dst, uint32_t stride,
                   uint16_t color, fl_draw_info *info)
{
    return draw(font, cp, ppem, origin, tolerance, buffers, width, height, dst, stride, color, info, NULL);
}

int fl_draw_transformed_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                               uint16_t tolerance, const fl_draw_buffers *buffers,
                               uint16_t width, uint16_t height, uint16_t *dst, uint32_t stride,
                               uint16_t color, fl_draw_info *info, int32_t cos_q15, int32_t sin_q15)
{
    if(cos_q15 < -32768 || cos_q15 > 32768 || sin_q15 < -32768 || sin_q15 > 32768 ||
       (!cos_q15 && !sin_q15))
    {
        return FL_ARGUMENT;
    }
    const fl_rotation rotation = {cos_q15, sin_q15};
    return draw(font, cp, ppem, origin, tolerance, buffers, width, height, dst, stride, color, info,
                cos_q15 == 32768 && !sin_q15 ? NULL : &rotation);
}
