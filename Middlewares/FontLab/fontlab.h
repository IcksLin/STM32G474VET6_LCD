#ifndef FONTLAB_H
#define FONTLAB_H

#include <stdint.h>
#include <stddef.h>

#define FL_ONE 4096   /* 每像素 4096 个子单位，坐标均为带符号 Q12。 */
#ifndef FL_SIDE
#define FL_SIDE 256   /* 可在编译时按最大输出窗口边长裁剪。 */
#endif
#ifndef FL_CARRY
#define FL_CARRY 16   /* 同时复用的跨行交点数。溢出时其余边回到下一行的起始桶。 */
#endif

enum
{
    FL_OK = 0, FL_ARGUMENT = -1, FL_FORMAT = -2, FL_MISSING = -3,
    FL_CAPACITY = -4, FL_RANGE = -5, FL_OUTPUT = -6
};

typedef struct
{
    const uint8_t *bytes;    /* 生命周期由调用方保证，允许直接映射 Flash。 */
    uint32_t length;         /* 当前视图字节数。FLC4 视图通过 flc4.h 访问。 */
    uint32_t count;          /* 按码点升序排列的记录数。 */
} fl_font;

typedef struct
{
    int32_t x, y;            /* 相对窗口左上角的 Q12 坐标，y 朝下。 */
} fl_point;

/* 所有编译单元必须使用同一布局。默认接口仍可直接构造有向边。 */
#ifndef FL_COMPACT_EDGES
#define FL_COMPACT_EDGES 0
#endif
#if FL_COMPACT_EDGES
typedef struct
{
    uint32_t x, y, extra;    /* 定长 96 位。位布局和数值范围见 edge_storage.h。 */
} fl_edge;
#else
typedef struct
{
    fl_point a, b;           /* 有向边，方向决定面积符号。 */
    uint16_t next;           /* 扫描期间复用为活动边或起始行链表。 */
} fl_edge;
#endif

typedef struct
{
    fl_edge *edges;          /* 调用方提供的非水平边存储区。 */
    uint16_t count;          /* 实际占用的边数。 */
    int32_t advance;         /* 水平字进，Q12 像素。 */
    uint32_t segments;       /* 含水平边的非零细分线段数。 */
} fl_shape;

typedef struct
{
    union
    {
        uint32_t cell[FL_SIDE + 1];       /* 普通行，倍增有向面积的模 2^32 差分。 */
        int64_t wide[(FL_SIDE+1)/2 + 1];  /* 高重叠行，分两块使用同一片内存。 */
    } delta;
    int32_t carry_x[FL_CARRY];    /* 上一行结束处已求得的 Q12 横坐标。 */
    uint16_t carry_id[FL_CARRY];  /* 按活跃顺序存放的跨行边下标。 */
    uint16_t heads[FL_SIDE];     /* 每行新加入的边索引。 */
    uint8_t alpha[FL_SIDE];      /* 一行覆盖率，0 透明，255 不透明。 */
} fl_workspace;

/**
 * @brief 同步消费非零、连续的 A8 覆盖率，不保留 alpha 指针。
 * @param ctx 调用方的输出状态。
 * @param x 窗口内首像素横坐标。
 * @param y 窗口内行号。
 * @param alpha 每像素一个字节，回调返回后可立即复用。
 * @param len 连续非透明像素个数。
 * @return 0 成功，其他值终止本次输出。
 */
typedef int (*fl_span_fn)(void *ctx, int32_t x, int32_t y, const uint8_t *alpha, uint16_t len);

/**
 * @brief 校验文件头、有序索引和字典边界，字形指令到使用时才解析。
 * @param font 只读字库视图。
 * @param bytes 字库首地址，允许非对齐。
 * @param length 字库字节数。
 * @return FL_OK 或负错误码。
 * @note 支持 FLV1、FLC1、FLC2、FLC3。使用期间原始字节必须保持有效且不变。
 */
int fl_open(fl_font *font, const void *bytes, size_t length);

/**
 * @brief 按码点解码、缩放并在屏幕空间细分二次曲线。
 * @param font 已打开的字库。
 * @param cp Unicode 标量。
 * @param ppem 每 em 的像素数，1..1024。
 * @param origin 笔尖基线原点，Q12 像素。
 * @param tolerance 每轴细分容差，Q12 像素，范围 1..FL_ONE。
 * @param storage 可复用的边池。
 * @param capacity 边池容量，单位 fl_edge。
 * @param shape 成功时返回的字形视图。
 * @return FL_OK 或负错误码，边池不足返回 FL_CAPACITY，不丢弃笔画。
 *         紧凑布局的坐标或 4095 条索引超界也返回 FL_CAPACITY。
 *         fl_draw_rgb565 等串行接口会自动尝试更小的带及逐行积分。
 * @note FLC2、FLC3 只在连续二次曲线间预测。FLC3 直接读共享轮廓，不分配字典缓存。
 */
int fl_prepare(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
               uint16_t tolerance, fl_edge *storage, uint16_t capacity, fl_shape *shape);

/**
 * @brief 对同一字形按水平条带重新解码，降低边池峰值。配合 fl_raster 分带输出。
 * @param font 已打开的字库。
 * @param cp Unicode 标量。
 * @param ppem 每 em 像素数。
 * @param origin 整个字形的基线原点，各条带必须传同一值。
 * @param tolerance 每轴 Q12 细分容差。
 * @param top 当前条带首行，单位像素。
 * @param rows 当前条带行数，非零，top + rows 不超过 FL_SIDE。
 * @param storage 可复用边池，只保留纵向区间相交的边。
 * @param capacity 边池容量。
 * @param shape 返回 y 相对条带首行的边集，调用者负责输出时加回 top。
 * @return FL_OK 或负错误码，FL_CAPACITY 时可缩小条带重试。
 */
int fl_prepare_band(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                    uint16_t tolerance, uint16_t top, uint16_t rows,
                    fl_edge *storage, uint16_t capacity, fl_shape *shape);

/**
 * @brief 对字形做有向面积积分及前缀和，逐行输出不透明度。
 * @param shape 成功生成的字形，边池内的 next 会被修改，可重复扫描。
 * @param ws 独占工作区，无需预清零。
 * @param width 输出窗口宽度，1..FL_SIDE 像素。
 * @param height 输出窗口高度，1..FL_SIDE 像素。
 * @param emit 同步输出回调。
 * @param ctx 透传给 emit 的用户指针。
 * @return FL_OK 或负错误码，FL_OUTPUT 表示已有部分输出且回调失败。
 */
int fl_raster(const fl_shape *shape, fl_workspace *ws, uint16_t width, uint16_t height,
              fl_span_fn emit, void *ctx);

/**
 * @brief 单线程扫描并直接将覆盖率混合到 RGB565 背景。
 * @param shape 已准备的有向边，扫描会复用 next 字段。
 * @param ws 独占工作区，无需预清零。
 * @param width 目标区域宽度，1..FL_SIDE 像素。
 * @param height 目标区域高度，1..FL_SIDE 像素。
 * @param dst 指向目标区域左上角，必须可读写且不与边池或工作区重叠。
 * @param stride 目标行距，单位像素，不小于 width。
 * @param color RGB565 前景色。
 * @return 成功返回 FL_OK，非法参数返回 FL_ARGUMENT。
 * @note 不走外设或回调。透明像素不读写，实心像素不读取背景。
 */
int fl_raster_rgb565(const fl_shape *shape, fl_workspace *ws, uint16_t width, uint16_t height,
                     uint16_t *dst, uint32_t stride, uint16_t color);

#endif
