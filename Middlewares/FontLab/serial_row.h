#ifndef SERIAL_ROW_H
#define SERIAL_ROW_H

/* 轮廓准备、带预检和单行重放共用的内部接口。 */
#include "fontlab.h"

typedef struct
{
    int32_t cos_q15, sin_q15;
} fl_rotation;

/* rows 为 0 表示整字。rotation 为 NULL 时保留原缩放和取整路径。 */
int fl_prepare_rotated(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                       uint16_t tolerance, uint16_t top, uint16_t rows, fl_edge *storage,
                       uint16_t capacity, fl_shape *shape, const fl_rotation *rotation);

/* 仅供串行 RGB565 绘制。整字保留完整几何，溢出重试时可按目标宽度裁右。 */
int fl_prepare_window(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                      uint16_t tolerance, uint16_t top, uint16_t rows, uint16_t width,
                      fl_edge *storage, uint16_t capacity, fl_shape *shape, const fl_rotation *rotation);

typedef void (*fl_edge_visit)(void *ctx, fl_point a, fl_point b);

int fl_walk_row(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                uint16_t tolerance, uint16_t top, fl_edge_visit visit, void *ctx,
                int32_t *advance, const fl_rotation *rotation);

int fl_row_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                  uint16_t tolerance, uint16_t top, fl_workspace *ws, uint16_t width,
                  uint16_t *row, uint16_t color, int32_t *advance, const fl_rotation *rotation);
#endif
