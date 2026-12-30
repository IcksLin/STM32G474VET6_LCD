#include "fontlab.h"
#include "edge_storage.h"
#include "serial_row.h"
#include "blend_pixel.h"
#include <string.h>

#if FL_SIDE < 1 || FL_SIDE > 32767 || FL_CARRY < 1 || FL_CARRY > 65535
#error Invalid FL_SIDE or FL_CARRY
#endif

#ifdef FL_INSTRUMENT
#include "serial_meter.h"
#else
#define METER(field, amount) ((void)0)
#endif

#define NONE UINT16_MAX
#define S FL_ONE
#define FULL (2 * S * S)
#define HALF_COLS ((FL_SIDE + 1) / 2)
/* 仍会舍入为零的最大倍增面积。255 的饱和区关于 FULL/2 对称。 */
#define CLEAR_LIMIT ((FULL / 2u) / 255u)

#if defined(__GNUC__)
#define FL_COLD __attribute__((cold,noinline))
#else
#define FL_COLD
#endif

static inline int32_t smaller(int32_t a, int32_t b)
{
    return a < b ? a : b;
}

static inline int32_t larger(int32_t a, int32_t b)
{
    return a > b ? a : b;
}

/* 只在行边界落在边内部时调用。SMULL 得到完整乘积，若高字是低字的符号
 * 扩展，SDIV 即可精确求商。倾斜的长笔画也常满足，不需要限制两个因子。 */
static inline int32_t intersect(fl_point a, fl_point b, int32_t y)
{
    int32_t dx = b.x - a.x;
    if(!dx)
    {
        return a.x;
    }
    int64_t product = (int64_t)dx * (y - a.y);
    if(product == (int32_t)product)
    {
        METER(div32, 1);
        return a.x + (int32_t)product / (b.y - a.y);
    }
    METER(div64, 1);
    return a.x + (int32_t)(product / (b.y - a.y));
}

/* 顶部裁剪、跨行溢出和宽精度重放共用此入口，避免重复展开长除法。 */
static FL_COLD int32_t cut(fl_point a, fl_point b, int32_t y)
{
    if(y == a.y) return a.x;
    if(y == b.y) return b.x;
    return intersect(a, b, y);
}

/*
 * 已有 x0 <= x1，x0 不超出左界。若跨过列边界，先在第一列求一次商。
 * 余下的完整列用商和余数做 DDA，逐列结果等于从起点作整除，负向同理。
 * 邻接梯形的两个差分在寄存器内合并，同一列只写一次。最后一列
 * 后的贡献可落入哨兵 cell[cols]。所有差分在无符号环中累加。
 */
static FL_COLD void cross_columns(uint32_t *cell, int32_t cols, int32_t x0, int32_t x1, int32_t dy)
{
    int32_t col = (uint32_t)x0 / S;
    int32_t u = x0 - col * S;
    int32_t end = (col + 1) * S;
    int32_t dx = x1 - x0;
    int32_t first = dy * (S - u) / dx;
    METER(div32, 1);
    cell[col] += (uint32_t)(first * (S - u));
    METER(bytes, 8);
    int32_t carry = first * (S + u);
    int32_t left = dy - first;
    if(++col == cols)
    {
        return;
    }
    /* 单列和双列已在调用点消化，能走到这里就至少有一个完整中间列。 */
    {
        /* 整列宽 S。把 dy 取绝对值后累加余数，每步至多进位一次。 */
        int32_t sign = dy < 0 ? -1 : 1;
        int32_t total = sign * dy;
        int32_t error = total * (S - u) - sign * first * dx;
        int32_t step = (total * S) / dx;
        int32_t rem = total * S - step * dx;
        METER(div32, 1);
        do
        {
            int32_t dh = step;
            error += rem;
            if(error >= dx)
            {
                error -= dx;
                ++dh;
            }
            dh *= sign;
            int32_t area = dh * S;
            cell[col] += (uint32_t)(carry + area);
            METER(bytes, 8);
            carry = area;
            left -= dh;
            end += S;
            if(++col == cols)
            {
                return;
            }
        } while(x1 > end + S);
    }
    int32_t tail = left * (x1 - end);
    cell[col] += (uint32_t)(carry + left * (2 * S) - tail);
    cell[col + 1] += (uint32_t)tail;
    METER(bytes, 16);
}

/*
 * 裁掉左侧时必须保留原直线的除法基准。密集行重放时同一公式也用于
 * 块左界。函数仅服务慢路径，普通列不需要以下的逐列 64 位除法。
 */
static FL_COLD void clipped(uint32_t *small, int64_t *wide, int32_t cols,
                    int32_t x0, int32_t x1, int32_t dy)
{
    if(x1 <= 0)
    {
        METER(bytes, wide ? 16 : 8);
        if(wide)
        {
            wide[0] += dy * (2 * S);
        }
        else
        {
            small[0] += (uint32_t)(dy * (2 * S));
        }
        return;
    }
    int32_t dx = x1 - x0;
    int32_t x = larger(x0, 0);
    int32_t prev = 0;
    if(x0 < 0)
    {
        METER(bytes, wide ? 16 : 8);
        METER(div64, 1);
        prev = (int32_t)(((int64_t)dy * -x0) / dx);
        if(wide)
        {
            wide[0] += prev * (2 * S);
        }
        else
        {
            small[0] += (uint32_t)(prev * (2 * S));
        }
    }
    for(int32_t col = x / S; col < cols; ++col)
    {
        int32_t left = col * S;
        int32_t end = smaller(x1, left + S);
        int32_t cur = dy;
        if(end != x1)
        {
            METER(div64, 1);
            cur = (int32_t)(((int64_t)dy * (end - x0)) / dx);
        }
        int32_t dh = cur - prev;
        int32_t right = dh * (x + end - 2 * left);
        METER(bytes, wide ? 32 : 16);
        if(wide)
        {
            wide[col] += dh * (2 * S) - right;
            wide[col + 1] += right;
        }
        else
        {
            small[col] += (uint32_t)(dh * (2 * S) - right);
            small[col + 1] += (uint32_t)right;
        }
        if(end == x1)
        {
            break;
        }
        x = end;
        prev = cur;
    }
}

/*
 * FULL = 2^25。令 t = area + 2^16，则舍入分子等于 t*256 - area。
 * 先取商 t/2^17，再在低位不足以减去 area 时借一，不做 64 位乘除。
 */
static inline uint8_t coverage(uint32_t area)
{
    if(area >= FULL)
    {
        return 255;
    }
    uint32_t t = area + 65536u;
    return (uint8_t)((t >> 17) - (((t << 8) & (FULL - 1u)) < area));
}

/* 行内绝对高度和过大时，改用 64 位分块，整个工作区不随轮廓重叠数膨胀。
 * 从原始边重放，块左侧的贡献计入首列。生成整行后再合并 span，避免从中间切断。 */
static FL_COLD void dense_row(const fl_shape *shape, fl_workspace *ws, int32_t cols, int32_t row)
{
    METER(dense, 1);
    for(int32_t left = 0; left < cols; left += HALF_COLS)
    {
        int32_t n = smaller(HALF_COLS, cols - left);
        memset(ws->delta.wide, 0, (size_t)(n + 1) * sizeof(int64_t));
        METER(bytes, 8 * (2 * n + 1));
        for(uint32_t i = 0; i < shape->count; ++i)
        {
            const fl_edge *e = shape->edges + i;
            fl_point p = fl_edge_start(e), q = fl_edge_end(e);
            int down = p.y < q.y;
            fl_point a = down ? p : q, b = down ? q : p;
            int32_t y0 = larger(a.y, row), y1 = smaller(b.y, row + S);
            if(y0 < y1)
            {
                int32_t x0 = cut(a, b, y0) - left * S;
                int32_t x1 = cut(a, b, y1) - left * S;
                clipped(NULL, ws->delta.wide, n, smaller(x0, x1), larger(x0, x1),
                        down ? y1 - y0 : y0 - y1);
            }
        }
        int64_t prefix = 0;
        for(int32_t x = 0; x < n; ++x)
        {
            prefix += ws->delta.wide[x];
            int64_t area = prefix < 0 ? -prefix : prefix;
            ws->alpha[left + x] = area >= FULL ? 255 : coverage((uint32_t)area);
        }
    }
    memset(ws->delta.cell, 0, (size_t)(cols + 1) * sizeof(uint32_t));
    METER(bytes, 4 * (cols + 1));
}


static inline uint8_t from_prefix(uint32_t prefix)
{
    return coverage(prefix > INT32_MAX ? 0u - prefix : prefix);
}

/* 普通行的 |prefix| < 2^31。Q12 倍增面积乘 255 / 2^25 等价于
 * 高字舍入乘法 (area * 32640 + 2^31) >> 32。重叠轮廓可超过 255。 */
static inline uint32_t opacity(uint32_t prefix)
{
#if defined(__ARM_FEATURE_DSP) && defined(__GNUC__) && defined(__arm__)
    uint32_t area = prefix > INT32_MAX ? 0u - prefix : prefix;
    uint32_t alpha;
    __asm__("smmulr %0, %1, %2" : "=r"(alpha) : "r"(area), "r"(32640));
    return alpha;
#else
    return from_prefix(prefix);
#endif
}

static inline void paint(uint16_t *dst, uint16_t color, uint8_t a)
{
    if(a == 255)
    {
        *dst = color;
    }
    else if(a)
    {
        *dst = fl_mix565(*dst, color, a);
    }
}

/* 稀疏行只扫描实际触及的区间，读出时清零供下一行复用。未闭合路径的
 * 末尾前缀可非零，必须一直延拓到整字的右界，与通用裁剪语义一致。 */
static int finish(fl_workspace *ws, int32_t cols, int32_t y, int32_t lo, int32_t hi,
                  int dense, fl_span_fn emit, void *ctx, uint16_t *dst, uint16_t color)
{
    uint32_t *cell = ws->delta.cell;
    uint32_t prefix = 0;
    int32_t x = lo;
    METER(columns, hi - lo);
    METER(bytes, dense ? 0 : 8 * (hi - lo));
    if(dst && !dense)
    {
        for(; x < hi; ++x)
        {
            prefix += cell[x];
            cell[x] = 0;
            uint32_t alpha = opacity(prefix);
            if(alpha)
            {
                dst[x] = alpha >= 255 ? color : fl_mix565(dst[x], color, (uint8_t)alpha);
            }
        }
        if(prefix && x < cols)
        {
            uint8_t a = from_prefix(prefix);
            for(; x < cols; ++x)
            {
                paint(dst + x, color, a);
            }
        }
        return FL_OK;
    }
    int32_t start = lo;
    for(; x < hi; ++x)
    {
        uint8_t a;
        if(dense)
        {
            a = ws->alpha[x];
            if(dst)
            {
                paint(dst + x, color, a);
                continue;
            }
        }
        else
        {
            prefix += cell[x];
            cell[x] = 0;
            if(prefix + CLEAR_LIMIT > 2u * CLEAR_LIMIT)
            {
                ws->alpha[x] = from_prefix(prefix);
                continue;
            }
            a = 0;
        }
        if(!a)
        {
            if(x > start && emit(ctx, start, y, ws->alpha + start, (uint16_t)(x - start)))
            {
                return FL_OUTPUT;
            }
            start = x + 1;
        }
    }
    if(dst)
    {
        return FL_OK;
    }
    if(prefix && x < cols)
    {
        uint8_t a = from_prefix(prefix);
        if(a)
        {
            memset(ws->alpha + x, a, (size_t)(cols - x));
            x = cols;
        }
    }
    if(x > start && emit(ctx, start, y, ws->alpha + start, (uint16_t)(x - start)))
    {
        return FL_OUTPUT;
    }
    return FL_OK;
}

/*
 * 对每条边只入桶一次。先消费上一行留下的交点，再处理本行新边；
 * 继续跨行的边原地压紧，写指针不会超过读指针。超过 FL_CARRY 的
 * 尾部链回下一桶，按原几何重算交点，不存在丢边或近似斜率。
 */
static int scan(const fl_shape *shape, fl_workspace *ws, uint16_t width, uint16_t height,
                fl_span_fn emit, void *ctx, uint16_t *dst, uint32_t stride, uint16_t color)
{
    if(!shape || !ws || !width || !height || width > FL_SIDE || height > FL_SIDE ||
       (shape->count && !shape->edges))
    {
        return FL_ARGUMENT;
    }
#if FL_COMPACT_EDGES
    if(shape->count > FL_EDGE_LIMIT) return FL_CAPACITY;
#endif
    memset(ws->heads, 0xff, height * sizeof(ws->heads[0]));
    int32_t top = height, bottom = 0, right = 0;
    fl_edge *edges = shape->edges;
    for(uint32_t i = 0; i < shape->count; ++i)
    {
        fl_edge *e = edges + i;
        fl_point a = fl_edge_start(e), b = fl_edge_end(e);
        int32_t lo = larger(0, smaller(a.y, b.y));
        int32_t hi = smaller(height * S, larger(a.y, b.y));
        if(hi <= lo)
        {
            continue;
        }
        int32_t row = lo / S;
        fl_edge_set_link(e, ws->heads[row]);
        ws->heads[row] = (uint16_t)i;
        top = smaller(top, row);
        bottom = larger(bottom, (hi + S - 1) / S);
        right = larger(right, larger(a.x, b.x));
    }
    int32_t cols = smaller(width, (right + S - 1) / S);
    if(!cols)
    {
        return FL_OK;
    }
    memset(ws->delta.cell, 0, (size_t)(cols + 1) * sizeof(uint32_t));
    METER(bytes, 4 * (cols + 1));
    unsigned live = 0;
    for(int32_t y = top; y < bottom; ++y)
    {
        int32_t row = y * S;
        int32_t xmin = cols * S, xmax = 0;
        uint32_t mass = 0;
        unsigned read = 0, keep = 0;
        uint16_t head = ws->heads[y];
        METER(reused, live);
        while(read < live || head != NONE)
        {
            int cached = read < live;
            uint16_t index = cached ? ws->carry_id[read] : head;
            fl_edge *e = edges + index;
            if(!cached)
            {
                head = fl_edge_link(e);
            }
            fl_point p0 = fl_edge_start(e), p1 = fl_edge_end(e);
            int down = p0.y < p1.y;
            fl_point a = down ? p0 : p1;
            fl_point b = down ? p1 : p0;
            int32_t x0 = a.x, y0 = a.y;
            if(cached)
            {
                x0 = ws->carry_x[read++];
                y0 = row;
            }
            else if(y0 < row)
            {
                x0 = cut(a, b, row);
                y0 = row;
            }
            int32_t x1 = b.x, y1 = b.y;
            if(y1 > row + S)
            {
                y1 = row + S;
                x1 = intersect(a, b, y1);
                if(keep < FL_CARRY)
                {
                    ws->carry_id[keep] = index;
                    ws->carry_x[keep++] = x1;
                }
                else if(y + 1 < bottom)
                {
                    METER(spills, 1);
                    fl_edge_set_link(e, ws->heads[y + 1]);
                    ws->heads[y + 1] = index;
                }
            }
            int32_t left = smaller(x0, x1), end = larger(x0, x1);
            if(left >= cols * S)
            {
                continue;
            }
            int32_t dy = down ? y1 - y0 : y0 - y1;
            xmin = smaller(xmin, left);
            xmax = larger(xmax, end);
            mass += (uint32_t)(y1 - y0);
            METER(visits, 1);
            METER(vertical, left == end);
            if(left >= 0)
            {
                int32_t base = left & ~(S - 1);
                if(end <= base + S)
                {
                    /* 单列按两端的列内偏移直接求梯形的两份差分。 */
                    int32_t carry = dy * (left + end - 2 * base);
                    uint32_t *p = ws->delta.cell + base / S;
                    p[0] += (uint32_t)(dy * (2 * S) - carry);
                    p[1] += (uint32_t)carry;
                    METER(single, 1);
                    METER(bytes, 16);
                }
                else if(end <= base + 2 * S && base + S < cols * S)
                {
                    /* 两列时只需求左、右两个三角形。中间差分由高度守恒得到。
                     * 第一列切分仍从左端向零截断，保持反向边逐位抵消。 */
                    int32_t w0 = base + S - left, w1 = end - (base + S);
                    int32_t first = dy * w0 / (end - left);
                    int32_t l = first * w0, r = (dy - first) * w1;
                    uint32_t *p = ws->delta.cell + base / S;
                    p[0] += (uint32_t)l;
                    p[1] += (uint32_t)(dy * (2 * S) - l - r);
                    p[2] += (uint32_t)r;
                    METER(div32, 1);
                    METER(bytes, 24);
                }
                else
                {
                    cross_columns(ws->delta.cell, cols, left, end, dy);
                }
            }
            else
            {
                clipped(ws->delta.cell, NULL, cols, left, end, dy);
            }
        }
        live = keep;
        if(!mass)
        {
            continue;
        }
        /*
         * 任意列的绝对前缀不超过 Σ|dy| × 2S。达到 2^31 时本行重算，
         * 在这之前只做无符号累加，极端重叠也不会触发有符号溢出。
         */
        int dense = mass >= (1u << 18);
        METER(rows, 1);
        int32_t lo = larger(0, xmin) / S, hi = smaller(cols, xmax / S + 2);
        if(dense)
        {
            dense_row(shape, ws, cols, row);
            lo = 0;
            hi = cols;
        }
        uint16_t *line = dst ? dst + (size_t)y * stride : NULL;
        int rc = finish(ws, cols, y, lo, hi, dense, emit, ctx, line, color);
        if(rc)
        {
            return rc;
        }
    }
    return FL_OK;
}

int fl_raster(const fl_shape *shape, fl_workspace *ws, uint16_t width, uint16_t height,
              fl_span_fn emit, void *ctx)
{
    if(!emit)
    {
        return FL_ARGUMENT;
    }
    return scan(shape, ws, width, height, emit, ctx, NULL, 0, 0);
}

int fl_raster_rgb565(const fl_shape *shape, fl_workspace *ws, uint16_t width, uint16_t height,
                     uint16_t *dst, uint32_t stride, uint16_t color)
{
    if(!dst || stride < width)
    {
        return FL_ARGUMENT;
    }
#if SIZE_MAX <= UINT32_MAX
    if(height && (uint64_t)(height - 1u) * stride + width > SIZE_MAX / sizeof(*dst))
    {
        return FL_ARGUMENT;
    }
#endif
    return scan(shape, ws, width, height, NULL, NULL, dst, stride, color);
}



typedef struct
{
    int64_t *cell;        /* 当前半行的宽精度差分，预检时为空。 */
    int32_t offset;       /* 半行左边界相对于整行的 Q12 位移。 */
    int32_t cols;         /* 当前块的可见列数。 */
} row_target;

/* 细分器已经做过纵向裁剪，直接计算这一段的贡献，无须构造边池或活动链。 */
static FL_COLD void visit_row(void *ctx, fl_point a, fl_point b)
{
    row_target *target = ctx;
    if(!target->cell)
    {
        return;
    }
    int down = a.y < b.y;
    fl_point lo = down ? a : b, hi = down ? b : a;
    int32_t y0 = larger(0, lo.y), y1 = smaller(S, hi.y);
    int32_t x0 = cut(lo, hi, y0) - target->offset;
    int32_t x1 = cut(lo, hi, y1) - target->offset;
    clipped(NULL, target->cell, target->cols, smaller(x0, x1), larger(x0, x1),
            down ? y1 - y0 : y0 - y1);
}

/*
 * 无边池时，使用宽精度分块以允许任意重叠。只有宽度超过 HALF_COLS 时才需
 * 第二次遍历。每次都完整处理所有指令，首块成功后其余块的几何也已验证。
 * 不触碰 heads，保留尚未输出的条带计划。
 */
FL_COLD int fl_row_rgb565(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                  uint16_t tolerance, uint16_t top, fl_workspace *ws, uint16_t width,
                  uint16_t *row, uint16_t color, int32_t *advance, const fl_rotation *rotation)
{
    row_target target = {NULL, 0, 0};
    if(!row)
    {
        return fl_walk_row(font, cp, ppem, origin, tolerance, top, visit_row, &target, advance, rotation);
    }
    for(int32_t left = 0; left < width; left += HALF_COLS)
    {
        target.cell = ws->delta.wide;
        target.offset = left * S;
        target.cols = smaller(HALF_COLS, width - left);
        memset(target.cell, 0, (size_t)(target.cols + 1) * sizeof(int64_t));
        int rc = fl_walk_row(font, cp, ppem, origin, tolerance, top, visit_row, &target, advance, rotation);
        if(rc)
        {
            return rc;
        }
        int64_t prefix = 0;
        for(int32_t x = 0; x < target.cols; ++x)
        {
            prefix += target.cell[x];
            int64_t area = prefix < 0 ? -prefix : prefix;
            paint(row + x + left, color, area >= FULL ? 255 : coverage((uint32_t)area));
        }
    }
    return FL_OK;
}
