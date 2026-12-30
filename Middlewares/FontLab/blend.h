#ifndef FL_BLEND_H
#define FL_BLEND_H

#include <stdint.h>

enum
{
    FL_DMA2D_DONE = 0,       // 本段已同步混合，输入缓冲区可立即重用。
    FL_DMA2D_DECLINED = 1    // 未读写目标，可由软件处理。
};

/**
 * @brief 为一段裁剪后的 A8 覆盖率执行同步 DMA2D 混合。
 * @param ctx 自定义外设上下文。
 * @param dst 连续 RGB565 背景像素，也是写回地址。
 * @param alpha 每像素 0..255 覆盖率，仅在回调期间有效。
 * @param len 段长，单位为像素。
 * @param color 固定前景色 RGB565。
 * @return FL_DMA2D_DONE 表示完成，FL_DMA2D_DECLINED 表示拒绝，负值表示失败。
 * @note 适配器负责地址可达性、对齐、缓存一致性和等待完成。发生错误时须先
 *       停止外设对输入和目标的访问。若可能已写入，禁止返回拒绝，避免重复混合。
 */
typedef int (*fl_dma2d_fn)(void *ctx, uint16_t *dst, const uint8_t *alpha,
                          uint16_t len, uint16_t color);

typedef struct
{
    uint16_t *dst;           // 调用方持有的 RGB565 缓冲区，原点位于左上角。
    uint32_t stride;         // 相邻两行首像素的间距，单位为像素。
    uint16_t width;          // 可见宽度，单位为像素。
    uint16_t height;         // 可见高度，单位为像素。
    uint16_t color;          // RGB565 前景色，可在字形之间修改。
    uint16_t min_len;        // 裁剪后长度低于此值的段直接用软件混合。
    fl_dma2d_fn submit;      // 为空时仅走软件路径。
    void *dma_ctx;           // 由外设适配器解释的上下文。
} fl_blend;

/**
 * @brief 绑定 RGB565 目标，默认只使用软件混合。
 * @param b 混合器对象。
 * @param dst 至少容纳 (height - 1) * stride + width 个 uint16_t 的缓冲区。
 * @param width 可见宽度，单位为像素。
 * @param height 可见高度，单位为像素。
 * @param stride 行距，单位为像素，不能小于 width。
 * @param color 前景色 RGB565。
 * @return 0 表示成功，-1 表示参数无效，初始化失败时不修改 b。
 */
int fl_blend_init(fl_blend *b, uint16_t *dst, uint16_t width, uint16_t height,
                  uint32_t stride, uint16_t color);

/**
 * @brief 设置可选 DMA2D 后端，过短的段由软件处理以避免外设启动开销。
 * @param b 已初始化的混合器。
 * @param submit 同步回调，NULL 表示关闭外设路径。
 * @param ctx 传给回调的上下文。
 * @param min_len 启用外设的最小段长，单位为像素，0 表示所有非空段。
 */
void fl_blend_set_dma2d(fl_blend *b, fl_dma2d_fn submit, void *ctx, uint16_t min_len);

/**
 * @brief 将 A8 覆盖率对应的 RGB565 前景直接混入背景，按各通道整数值四舍五入。
 * @param dst 连续的背景和输出像素，无裁剪。
 * @param alpha 与目标不重叠的 A8 覆盖率数组。
 * @param len 元素数，0 时允许空指针。
 * @param color 前景色 RGB565。
 * @return 成功返回 0，非空段指针无效返回 -1。
 */
int fl_blend_sw(uint16_t *dst, const uint8_t *alpha, uint16_t len, uint16_t color);

/**
 * @brief 可直接作为 fl_span_fn 使用，裁剪后原地混合一行连续像素。
 * @param ctx 已初始化的 fl_blend 指针。
 * @param x 首像素横坐标，单位为像素，可为负值。
 * @param y 行坐标，单位为像素，可为负值。
 * @param alpha 与目标不重叠的 A8 覆盖率数组。
 * @param len 原始段长，单位为像素。
 * @return 成功或完全裁掉返回 0，参数错误返回 -1，外设负错误码原样返回。
 * @note 只有 FL_DMA2D_DECLINED 触发软件回退，未知正值按错误 -1 处理。
 */
int fl_blend_span(void *ctx, int32_t x, int32_t y, const uint8_t *alpha, uint16_t len);

#endif
