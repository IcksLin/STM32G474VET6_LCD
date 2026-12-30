#ifndef SERIAL_DRAW_H
#define SERIAL_DRAW_H

#include "fontlab.h"

typedef struct
{
    fl_workspace *ws;          /* 调用期间独占的扫描工作区，无需初始化。 */
    fl_edge *edges;            /* 可复用的边池，capacity 为零时可填 NULL。 */
    uint16_t capacity;         /* 边池容量，单位为 fl_edge。零表示全程逐行重放。 */
    uint8_t *scratch;          /* FLC4 单字解包缓冲，其他格式可填 NULL。 */
    size_t scratch_size;       /* 解包缓冲容量，单位 B。 */
} fl_draw_buffers;

typedef struct
{
    int32_t advance;           /* 单字水平字进，单位 Q12 像素。 */
    uint16_t peak_edges;       /* 成功绘制的各带中最大非水平边数，不含失败试探。 */
    uint16_t bands;            /* 实际绘制的条带数，整字为 1，逐行重放时每行算一带。 */
    uint16_t stream_rows;      /* 无边池直接积分的行数，包含无边池模式中的空行。 */
    uint32_t glyph_bytes;      /* FLC4 本次解包的字节数，其他格式为 0。 */
    uint32_t prepares;         /* 含预检与试探的准备调用次数，逐行接口每次计 1。 */
} fl_draw_info;

/**
 * @brief 串行绘制 RGB565 单字，边池不足时自动分带，单行超额时直接积分。
 * @param font 由 fl_open 或 fl4_open 打开的只读字库。
 * @param cp Unicode 标量。
 * @param ppem 每 em 的像素数，1..1024。
 * @param origin 相对目标窗口左上角的基线笔尖，单位 Q12 像素。
 * @param tolerance 每轴细分容差，单位 Q12 像素，范围 1..FL_ONE。
 * @param buffers 调用方提供的独占工作区、可选边池和 FLC4 单字解包区。
 * @param width 可见窗口宽度，单位像素，1..FL_SIDE。
 * @param height 可见窗口高度，单位像素，1..FL_SIDE。
 * @param dst 窗口左上角，至少有 (height-1)*stride+width 个可读写像素。
 * @param stride 目标行距，单位像素，不能小于 width。
 * @param color RGB565 前景色。
 * @param info 可为 NULL，非空时仅成功后写入字进和本次统计。
 * @return FL_OK 或负错误码。仅 FLC4 单字解包区不足时返回 FL_CAPACITY。
 * @note 所有缓冲区、统计、参数和字体数据必须互不重叠，调用期间输入保持不变。
 *       FLC4 每字只解包一次。无边池时先完整预检一次，再按行遍历轮廓。
 *       首个成功带已验证完整轮廓，随即绘制并按需准备后续各带。
 *       单行超额只对该行重放。预检失败不写目标像素。
 */
int fl_draw_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                   uint16_t tolerance, const fl_draw_buffers *buffers,
                   uint16_t width, uint16_t height, uint16_t *dst, uint32_t stride,
                   uint16_t color, fl_draw_info *info);

/**
 * @brief 先按 ppem 缩放，再绕基线笔尖旋转矢量轮廓。其余参数同 fl_draw_rgb565。
 * @param cos_q15 余弦乘 32768，允许 -32768..32768。
 * @param sin_q15 正弦乘 32768。屏幕 y 向下，正角顺时针。
 * @note 系数由调用者计算，禁止同时为零。字进返回未旋转的 Q12 标量。
 *       (32768, 0) 使用普通绘制路径。分带和逐行回退保持同一原点。
 */
int fl_draw_transformed_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                               uint16_t tolerance, const fl_draw_buffers *buffers,
                               uint16_t width, uint16_t height, uint16_t *dst, uint32_t stride,
                               uint16_t color, fl_draw_info *info, int32_t cos_q15, int32_t sin_q15);

#endif
