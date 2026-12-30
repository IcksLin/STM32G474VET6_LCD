#include "serial_draw.h"
#include "flc4.h"
#include "serial_row.h"

/*
 * 从底部向上预检，首次尝试整个可见高度，以排除窗口外的边。
 * 超出容量就将当前试探高度减半，成功后下一带最多尝试两倍高度。
 * 高度 0 标记单行仍超额，实际占 1 行。顶带若有边池则直接复用。
 */
static int plan_bands(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                      uint16_t tolerance, const fl_draw_buffers *buffers, uint16_t height,
                      fl_shape *shape, fl_draw_info *stats, const fl_rotation *rotation)
{
    uint16_t bottom = height, rows = height;
    while(bottom)
    {
        uint16_t top = (uint16_t)(bottom - rows);
        ++stats->prepares;
        int rc = fl_prepare_rotated(font, cp, ppem, origin, tolerance, top, rows,
                                    buffers->edges, buffers->capacity, shape, rotation);
        if(rc == FL_CAPACITY)
        {
            if(rows > 1)
            {
                rows = (uint16_t)((rows + 1u) / 2u);
                continue;
            }
            buffers->ws->heads[top] = 0;
        }
        else if(rc)
        {
            return rc;
        }
        else
        {
            buffers->ws->heads[top] = rows;
        }
        bottom = top;
        rows = 2u * rows < bottom ? (uint16_t)(2u * rows) : bottom;
    }
    return FL_OK;
}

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

    fl_shape shape = {0};
    uint16_t rows = 0;
    int rc;
    if(buffers->capacity)
    {
        ++stats.prepares;
        rc = fl_prepare_rotated(font, cp, ppem, origin, tolerance, 0, 0,
                                buffers->edges, buffers->capacity, &shape, rotation);
        rows = height;
        if(rc == FL_CAPACITY)
        {
            rc = plan_bands(font, cp, ppem, origin, tolerance, buffers, height, &shape, &stats, rotation);
            if(!rc)
            {
                rows = buffers->ws->heads[0];
            }
        }
        if(rc)
        {
            return rc;
        }
        stats.advance = shape.advance;
    }
    if(!rows)
    {
        /* 顶行未完全解码，不能依赖容量试探判断后续命令是否合法。 */
        ++stats.prepares;
        rc = fl_row_rgb565(font, cp, ppem, origin, tolerance, 0, buffers->ws,
                           width, NULL, color, &stats.advance, rotation);
        if(rc)
        {
            return rc;
        }
    }
    uint16_t top = 0;
    while(top < height)
    {
        uint16_t *line = dst + (size_t)top * stride;
        if(top && buffers->capacity)
        {
            rows = buffers->ws->heads[top];
        }
        if(!rows)
        {
            /* 逐行路径不写 heads，后续带计划保持有效。 */
            ++stats.prepares;
            ++stats.stream_rows;
            rc = fl_row_rgb565(font, cp, ppem, origin, tolerance, top, buffers->ws,
                               width, line, color, &stats.advance, rotation);
            ++top;
        }
        else
        {
            if(top)
            {
                ++stats.prepares;
                rc = fl_prepare_rotated(font, cp, ppem, origin, tolerance, top, rows,
                                        buffers->edges, buffers->capacity, &shape, rotation);
                if(rc)
                {
                    return rc;
                }
            }
            /*
             * 当前扫描只覆盖 heads[0..rows-1]。下一带的计划存于 heads[top+rows]，
             * 必然在覆盖区之后，因而可复用同一行索引表，无需额外栈数组。
             */
            rc = fl_raster_rgb565(&shape, buffers->ws, width, rows, line, stride, color);
            if(stats.peak_edges < shape.count)
            {
                stats.peak_edges = shape.count;
            }
            top = (uint16_t)(top + rows);
        }
        if(rc)
        {
            return rc;
        }
        ++stats.bands;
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
