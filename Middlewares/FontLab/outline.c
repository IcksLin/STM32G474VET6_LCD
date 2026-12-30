#include "fontlab.h"
#include "edge_storage.h"
#include "outline_math.h"
#include "serial_row.h"
#include <string.h>

#define FL_LIMIT (1 << 27)
#define FL_MAX_DEPTH 14

enum { MOVE = 1, LINE, QUAD, CLOSE };
enum { REF16 = 253, REF8 = 254 };

static uint16_t get16(const uint8_t *b)
{
    return (uint16_t)((uint16_t)b[0] | ((uint16_t)b[1] << 8));
}

static uint32_t get32(const uint8_t *b)
{
    return get16(b) | ((uint32_t)get16(b + 2) << 16);
}

/*
 * FLC3 复用首字形偏移界定字典。先在间隙内校验整张偏移表，再读取各段末尾。
 * 此处只检查边界和末字节，指令语法和相对于 M 的坐标在使用条目时校验。
 */
static int valid_dictionary(const uint8_t *bytes, uint32_t start, uint32_t first)
{
    uint32_t gap = first - start;
    if(gap < 12)
    {
        return 0;
    }
    const uint8_t *table = bytes + start;
    uint32_t count = get32(table);
    if(!count || count > 65536 || 8 + 4 * count >= gap)
    {
        return 0;
    }
    uint32_t pos = start + 8 + 4 * count;
    if(get32(table + 4) != pos)
    {
        return 0;
    }
    for(uint32_t i = 0; i < count; ++i)
    {
        uint32_t end = get32(table + 8 + 4 * i);
        if(end <= pos || end > first || bytes[end - 1] != 0)
        {
            return 0;
        }
        pos = end;
    }
    return pos == first;
}

int fl_open(fl_font *font, const void *bytes, size_t length)
{
    const uint8_t *p = bytes;
    if(!font || !p)
    {
        return FL_ARGUMENT;
    }
    *font = (fl_font){0};
    if(length < 16 || (memcmp(p, "FLV1", 4) && memcmp(p, "FLC1", 4) &&
                       memcmp(p, "FLC2", 4) && memcmp(p, "FLC3", 4)) ||
       get32(p + 8) != 16 || get32(p + 12) != length)
    {
        return FL_FORMAT;
    }
    uint32_t count = get32(p + 4);
    if(count == 0 || count > (length - 16) / 12)
    {
        return FL_FORMAT;
    }
    uint32_t start = 16 + count * 8;
    uint32_t first = get32(p + 20);
    if(first != start && (p[3] != '3' || first < start || first > length - 4 ||
                          !valid_dictionary(p, start, first)))
    {
        return FL_FORMAT;
    }
    start = first;
    uint32_t last = 0;
    for(uint32_t i = 0; i < count; ++i)
    {
        const uint8_t *rec = p + 16 + 8 * i;
        uint32_t cp = get32(rec), pos = get32(rec + 4);
        if(cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff) || (i && cp <= last) ||
           pos < start || pos > length - 4 || !get16(p + pos))
        {
            return FL_FORMAT;
        }
        last = cp;
        start = pos + 4;
    }
    *font = (fl_font){p, (uint32_t)length, count};
    return FL_OK;
}

/* 真正的控制点和端点必须落在 int16 域。预测值允许越界，叠加残差后再检查。 */
static int coord_status(int32_t value)
{
    return (value < -32768 || value > 32767) ? FL_FORMAT : FL_OK;
}

/* 每个三进制分类位扩展到两位，四个分量最多 81 种组合。避免逐坐标求商与余数。 */
static const uint8_t coordinate_kinds[81] =
{
      0,   1,   2,   4,   5,   6,   8,   9,  10,
     16,  17,  18,  20,  21,  22,  24,  25,  26,
     32,  33,  34,  36,  37,  38,  40,  41,  42,
     64,  65,  66,  68,  69,  70,  72,  73,  74,
     80,  81,  82,  84,  85,  86,  88,  89,  90,
     96,  97,  98, 100, 101, 102, 104, 105, 106,
    128, 129, 130, 132, 133, 134, 136, 137, 138,
    144, 145, 146, 148, 149, 150, 152, 153, 154,
    160, 161, 162, 164, 165, 166, 168, 169, 170
};

/* FLV1 的差分 ZigZag 最大 131070，FLC2 的残差先除二再编码，同样只用三字节。 */
#if defined(__GNUC__)
__attribute__((always_inline))
#endif
static inline int read_coord(const uint8_t **p, const uint8_t *end, int32_t *prev, unsigned kind)
{
    if(!kind)
    {
        return coord_status(*prev);
    }
    uint32_t u = 0;
    for(unsigned shift = 0; shift <= 14 && *p < end; shift += 7)
    {
        uint8_t b = *(*p)++;
        u |= (uint32_t)(b & 127) << shift;
        if(!(b & 128))
        {
            if((shift && !b) || u > 131070)
            {
                return FL_FORMAT;
            }
            /* FLV1 直接用 ZigZag。压缩指令中剩下的两种分类分别为
             * 1（跳过零的偶数）和 2（奇数），恰好各占一位。 */
            if(kind == 3)
            {
                *prev += (int32_t)(u >> 1) ^ -(int32_t)(u & 1u);
            }
            else
            {
                u += kind & 1u;
                int32_t d = (int32_t)(u >> 1) ^ -(int32_t)(u & 1u);
                *prev += 2 * d + (int32_t)(kind >> 1);
            }
            return coord_status(*prev);
        }
    }
    return FL_FORMAT;
}

static int scale(int32_t v, fl_scale_factor factor, int32_t origin, int32_t *out)
{
    int64_t q = fl_scaled(v, factor) + origin;
    if(q < -FL_LIMIT || q > FL_LIMIT)
    {
        return FL_RANGE;
    }
    *out = (int32_t)q;
    return FL_OK;
}

typedef struct
{
    uint16_t capacity;        /* 边池容量。 */
    uint16_t kept_right;      /* 保留一条整段在右界外的边，以固定积分终点。 */
    int32_t top, bottom;      /* Q12，bottom 为 0 代表不裁剪。 */
    int32_t right;            /* 仅在窗口分带重试时启用。 */
    fl_edge_visit visit;      /* 单行模式直接积分，不保留边。 */
    void *ctx;                /* 临时积分状态。 */
} edge_limits;

static int line(fl_shape *s, edge_limits *limits, fl_point a, fl_point b)
{
    if(a.x != b.x || a.y != b.y)
    {
        ++s->segments;
    }
    if(a.y == b.y)
    {
        return FL_OK;
    }
    /* 在细分结束后平移，避免中点除法的舍入随条带原点变化。 */
    if(limits->bottom)
    {
        if((a.y <= limits->top && b.y <= limits->top) ||
           (a.y >= limits->bottom && b.y >= limits->bottom))
        {
            return FL_OK;
        }
        /* scan() 按最大 x 限制列数。保留首条右界外的边使非零前缀
         * 一直填充到窗口末列，其余全右边没有贡献。全左边仍需积分。 */
        if(limits->right && a.x >= limits->right && b.x >= limits->right)
        {
            if(limits->kept_right) return FL_OK;
            limits->kept_right = 1;
        }
        a.y -= limits->top;
        b.y -= limits->top;
        if(limits->visit)
        {
            limits->visit(limits->ctx, a, b);
            return FL_OK;
        }
    }
    if(s->count == limits->capacity || (FL_COMPACT_EDGES && s->count == FL_EDGE_LIMIT))
    {
        return FL_CAPACITY;
    }
    /* The row visitor above consumes full coordinates even on overflow. */
    if(fl_edge_store(&s->edges[s->count], a, b) != FL_OK)
    {
        return FL_CAPACITY;
    }
    ++s->count;
    return FL_OK;
}

static fl_point midpoint(fl_point a, fl_point b)
{
    return (fl_point){(a.x + b.x) / 2, (a.y + b.y) / 2};
}

/*
 * 曲线与同参数弦上点之差为 t(1-t)(2C-A-B)，最大值在 t=1/2。
 * 在每个轴上判断上界，深度优先处理左半段。栈只需保存右半段的
 * 控制点和终点，其起点恰好是左半段终点。初始二阶差分至多 2^29，
 * 每层至多为上层的 1/4 加 1.5，第 14 层严格小于 4，必然满足容差。
 */
static int quadratic(fl_shape *s, edge_limits *limits, fl_point a, fl_point c, fl_point b, int32_t tol)
{
    struct { fl_point ctrl, end; } todo[FL_MAX_DEPTH];
    unsigned top = 0;
    /* 只有窗口重试可置 kept_right。三个点都在右界外，细分得到的中点
     * 也不可能落入窗口。公共准备接口仍生成并统计完整轮廓。 */
    if(limits->kept_right && a.x >= limits->right && b.x >= limits->right && c.x >= limits->right)
    {
        return FL_OK;
    }
    for(;;)
    {
        int32_t dx = 2 * c.x - a.x - b.x;
        int32_t dy = 2 * c.y - a.y - b.y;
        int32_t ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
        int32_t m = ax > ay ? ax : ay;
        if(m > 4 * tol)
        {
            if(top == FL_MAX_DEPTH)
            {
                return FL_RANGE;
            }
            fl_point left = midpoint(a, c), right = midpoint(c, b);
            fl_point mid = midpoint(left, right);
            /*
             * 子段的二阶差分为父段的 1/4 加上至多 1.5 个 Q12 刻度的误差。
             * 三次中点截断误差 eL、eR、eM 各不超过 0.5，
             * 左段误差是 (3eL-eR)/2-eM，右段对称。
             * k 层后 |4^k D_k - D| <= 2(4^k-1)。利用 D_k 为整数，
             * m <= 16t-3 保证两个子段都平坦，m > 16t+6 保证都要再分。
             * 后者若 m <= 64t-15，四个孙段都平坦，直接按原顺序发边。
             * 不合并中点除法，以保留每一步正负奇数的向零截断。
             */
            if(m > 16 * tol - 3)
            {
                if(m <= 16 * tol + 6 || m > 64 * tol - 15)
                {
                    todo[top].ctrl = right;
                    todo[top++].end = b;
                    b = mid;
                    c = left;
                    continue;
                }
                fl_point q1 = midpoint(midpoint(a, left), midpoint(left, mid));
                int rc = line(s, limits, a, q1);
                if(rc) return rc;
                rc = line(s, limits, q1, mid);
                if(rc) return rc;
                a = mid;
                mid = midpoint(midpoint(a, right), midpoint(right, b));
            }
            int rc = line(s, limits, a, mid);
            if(rc)
            {
                return rc;
            }
            a = mid;
        }
        int rc = line(s, limits, a, b);
        if(rc || !top)
        {
            return rc;
        }
        a = b;
        c = todo[--top].ctrl;
        b = todo[top].end;
    }
}

/* Q12 × Q15 的点积绝对值 <= 2^43。加正偏置后逻辑右移，负半格也向外取整。 */
static inline int32_t round_rotation(int64_t dot)
{
    uint64_t value = (uint64_t)(dot + (INT64_C(1) << 44) + 16384 - (dot < 0));
    return (int32_t)(value >> 15) - (1 << 29);
}

/* 输入点绝对值不超过 2*FL_LIMIT。无符号平移后检查偏置区间，
 * 即使原点靠近 INT32_MIN/MAX，越界点回绕也不可能落入合法区间。 */
static inline int translate(fl_point *p, fl_point origin)
{
    uint32_t x = (uint32_t)p->x + (uint32_t)origin.x + FL_LIMIT;
    uint32_t y = (uint32_t)p->y + (uint32_t)origin.y + FL_LIMIT;
    if(x > 2u * FL_LIMIT || y > 2u * FL_LIMIT)
    {
        return FL_RANGE;
    }
    *p = (fl_point){(int32_t)x - FL_LIMIT, (int32_t)y - FL_LIMIT};
    return FL_OK;
}

/* 旋转控制点后在屏幕空间细分。正弦和余弦均已限制在 ±32768。 */
static int rotate(fl_point *point, const fl_rotation *r, fl_point origin)
{
    int64_t x = fl_dot(point->x, r->cos_q15, -point->y, r->sin_q15);
    int64_t y = fl_dot(point->x, r->sin_q15, point->y, r->cos_q15);
    *point = (fl_point){round_rotation(x), round_rotation(y)};
    return translate(point, origin);
}

static int prepare(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                   uint16_t tolerance, fl_edge *storage, edge_limits *limits, fl_shape *shape,
                   const fl_rotation *rotation)
{
    /* FLC4 采用区间索引，先通过 fl4_extract 取得单字，不能按旧索引直接读。 */
    if(!font || !font->bytes || font->bytes[3] == '4' || (!storage && !limits->visit) ||
       !shape || !ppem || ppem > 1024 ||
       !tolerance || tolerance > FL_ONE)
    {
        return FL_ARGUMENT;
    }
    const uint8_t *index = font->bytes + 16;
    uint32_t lo = 0, hi = font->count;
    while(lo < hi)
    {
        uint32_t mid = lo + (hi - lo) / 2;
        if(get32(index + 8 * mid) < cp)
        {
            lo = mid + 1;
        }
        else
        {
            hi = mid;
        }
    }
    if(lo == font->count || get32(index + 8 * lo) != cp)
    {
        return FL_MISSING;
    }
    const uint8_t *entry = index + lo * 8;
    const uint8_t *p = font->bytes + get32(entry + 4);
    const uint8_t *end = font->bytes + (lo + 1 == font->count ? font->length : get32(entry + 12));
    uint16_t em = get16(p);
    int32_t adv = get16(p + 2);
    if(adv >= 32768) adv -= 65536;
    fl_scale_factor factor = fl_make_factor(ppem, em);
    fl_point offset = rotation ? (fl_point){0, 0} : origin;
    fl_shape s = {storage, 0, 0, 0};
    if(scale(adv, factor, 0, &s.advance))
    {
        return FL_RANGE;
    }
    p += 4;
    fl_point first = {0}, current = {0}, design = {0};
    fl_point last_ctrl = {0};  /* 上段二次曲线的原始控制点，单位为半个设计单位。 */
    int open = 0, last_quad = 0;
    int compact = font->bytes[2] == 'C';
    int predictive = font->bytes[3] >= '2';
    const uint8_t *glyph_end = end, *resume = NULL;
    while(p < end)
    {
        uint8_t op = *p++;
        unsigned code = 0;
        unsigned kinds = 255;
        if(compact)
        {
            uint8_t tag = op;
            if(tag <= 99)
            {
                static const uint8_t base[] = {0, 1, 10, 19, 0};
                op = !tag ? CLOSE : (tag < 10 ? MOVE : (tag < 19 ? LINE : QUAD));
                code = tag - base[op];
            }
            else
            {
                if(!predictive || !last_quad || tag > 252)
                {
                    return FL_FORMAT;
                }
                /*
                 * 以共享端点 E 反射上一控制点 C，预测下个控制点 2E-C。
                 * 先在设计坐标系解残差，避免缩放舍入造成跨段累积误差。
                 * 终点仍相对已恢复的实际控制点解码，预测不跨越 M、L、Z。
                 */
                op = QUAD;
                design.x = 2 * design.x - last_ctrl.x;
                design.y = 2 * design.y - last_ctrl.y;
                if(tag < 181)
                {
                    code = tag - 100u;
                }
                else
                {
                    static const int8_t residual[8][2] =
                    {
                        {-1, -1}, {0, -1}, {1, -1}, {-1, 0},
                        { 1,  0}, {-1, 1}, {0,  1}, { 1, 1}
                    };
                    unsigned packed = tag - 181u;
                    design.x += residual[packed & 7u][0];
                    design.y += residual[packed & 7u][1];
                    /* 控制点无需读取额外字节，低两位三进制类别均为零。 */
                    code = (packed >> 3) * 9u;
                }
            }
            kinds = coordinate_kinds[code];
        }
        if(op < MOVE || op > CLOSE || (open ? op == MOVE : op != MOVE))
        {
            return FL_FORMAT;
        }
        last_quad = op == QUAD;
        fl_point v[2];
        unsigned n = (op == CLOSE) ? 0 : (op == QUAD ? 2 : 1);
        for(unsigned i = 0; i < n; ++i)
        {
            if(read_coord(&p, end, &design.x, kinds & 3u) ||
               read_coord(&p, end, &design.y, (kinds >> 2) & 3u))
            {
                return FL_FORMAT;
            }
            kinds >>= 4;
            if(i == 0 && last_quad)
            {
                last_ctrl = design;
            }
            if(scale(design.x, factor, offset.x, &v[i].x) ||
               scale(-design.y, factor, offset.y, &v[i].y) ||
               (rotation && rotate(&v[i], rotation, origin)))
            {
                return FL_RANGE;
            }
        }
        if(op == MOVE)
        {
            first = current = v[0];
            open = 1;
            /*
             * 仅在 M 后切换到只读字典。M 的坐标仍来自当前字形，形状可平移复用。
             * open 期间禁止 M，因此字典不能嵌套，一个返回位置就足够。
             */
            if(p < end && (*p == REF16 || *p == REF8))
            {
                uint32_t offset = 16 + font->count * 8;
                const uint8_t *table = font->bytes + offset;
                unsigned width = *p++ == REF8 ? 1u : 2u;
                if(font->bytes[3] != '3' || get32(index + 4) == offset ||
                   (size_t)(end - p) < width)
                {
                    return FL_FORMAT;
                }
                uint32_t id = width == 1 ? *p : get16(p);
                if(id >= get32(table))
                {
                    return FL_FORMAT;
                }
                resume = p + width;
                p = font->bytes + get32(table + 4 + 4 * id);
                end = font->bytes + get32(table + 8 + 4 * id);
            }
            continue;
        }
        if(op == CLOSE && resume)
        {
            if(p != end)
            {
                return FL_FORMAT;
            }
            /* Z 只闭合绘制路径。下一次 M 的差分仍相对最后编码的点。 */
            p = resume;
            end = glyph_end;
            resume = NULL;
        }
        fl_point target = (op == CLOSE) ? first : v[n - 1];
        int rc = (op == QUAD) ? quadratic(&s, limits, current, v[0], target, tolerance)
                              : line(&s, limits, current, target);
        if(rc)
        {
            return rc;
        }
        current = target;
        open = op != CLOSE;
    }
    if(open || resume)
    {
        return FL_FORMAT;
    }
    *shape = s;
    return FL_OK;
}

int fl_prepare_window(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                      uint16_t tolerance, uint16_t top, uint16_t rows, uint16_t width,
                      fl_edge *storage, uint16_t capacity, fl_shape *shape, const fl_rotation *rotation)
{
    edge_limits limits = {.capacity=capacity, .top=top * FL_ONE, .bottom=(top + rows) * FL_ONE,
                          .right=width * FL_ONE};
    return prepare(font, cp, ppem, origin, tolerance, storage, &limits, shape, rotation);
}

int fl_prepare_rotated(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                       uint16_t tolerance, uint16_t top, uint16_t rows, fl_edge *storage,
                       uint16_t capacity, fl_shape *shape, const fl_rotation *rotation)
{
    return fl_prepare_window(font, cp, ppem, origin, tolerance, top, rows, 0, storage, capacity,
                             shape, rotation);
}

int fl_prepare(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
               uint16_t tolerance, fl_edge *storage, uint16_t capacity, fl_shape *shape)
{
    return fl_prepare_rotated(font, cp, ppem, origin, tolerance, 0, 0, storage, capacity, shape, NULL);
}

int fl_prepare_band(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                    uint16_t tolerance, uint16_t top, uint16_t rows,
                    fl_edge *storage, uint16_t capacity, fl_shape *shape)
{
    if(!rows || top + rows > FL_SIDE)
    {
        return FL_ARGUMENT;
    }
    return fl_prepare_rotated(font, cp, ppem, origin, tolerance, top, rows, storage, capacity, shape, NULL);
}

/* 沿用原始 De Casteljau 细分。只有与指定行相交的非水平边会交给积分回调。 */
int fl_walk_row(const fl_font *font, uint32_t cp, uint16_t ppem, fl_point origin,
                uint16_t tolerance, uint16_t top, fl_edge_visit visit, void *ctx,
                int32_t *advance, const fl_rotation *rotation)
{
    fl_shape scratch;
    edge_limits limits = {.top=top * FL_ONE, .bottom=(top + 1) * FL_ONE, .visit=visit, .ctx=ctx};
    int rc = prepare(font, cp, ppem, origin, tolerance, NULL, &limits, &scratch, rotation);
    if(!rc)
    {
        *advance = scratch.advance;
    }
    return rc;
}
