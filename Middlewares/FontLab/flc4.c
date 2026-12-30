#include "flc4.h"
#include <string.h>

enum { HEADER = 56, ROOT_WORDS = 8 * 256 };

typedef struct
{
    const uint8_t *data;        /* 映射到 Flash 的完整文件。 */
    const uint8_t *offset;      /* 先轮廓再字形，每项 3 或 4 B。 */
    const uint8_t *index;       /* 模板相对偏移表，每项 2 B。 */
    const uint8_t *blob;        /* FLC3 L/Q 指令模板。 */
    const uint8_t *book;        /* 八张前缀表和延伸节点，共用字索引。 */
    uint32_t shared;            /* 整轮廓字典条数。 */
    unsigned width;             /* 文件偏移字节数。 */
    unsigned templates;         /* 局部笔画模板条数。 */
    unsigned words;             /* 前缀表 16 位字数。 */
    unsigned ref_bits;          /* 完整轮廓编号位数。 */
    unsigned id_bits;           /* 笔画模板编号位数。 */
} layout;

typedef struct
{
    const uint8_t *p, *end;     /* 仅限当前记录，不借用邻接记录的字节。 */
    uint32_t reg;               /* 低位保存有效位，最高有效位先出。 */
    unsigned left, trim;        /* 缓存位数、记录尾部终止位及填充位数。 */
    int error;                  /* 截断后不再消费新数据。 */
} reader;

typedef struct
{
    uint8_t *dst;               /* 输出首地址。 */
    size_t pos, cap;            /* 当前写入位置及总容量，单位 B。 */
} output;

static uint32_t u16(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p)
{
    return u16(p) | (u16(p + 2) << 16);
}

static void store32(uint8_t *p, uint32_t v)
{
    for(unsigned i = 0; i < 4; ++i)
    {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

/* 在 Flash 中仅放 16 项表，每个字节用两个半字节更新 CRC32。 */
static uint32_t checksum(uint32_t value, const uint8_t *p, size_t n)
{
    static const uint32_t lut[16] =
    {
        0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
    };
    while(n--)
    {
        value ^= *p++;
        value = (value >> 4) ^ lut[value & 15];
        value = (value >> 4) ^ lut[value & 15];
    }
    return value;
}

/* 编号 0..count-1。只有一种选择时可省略编号。 */
static unsigned id_width(uint32_t count)
{
    unsigned bits = 0;
    while(count > 1)
    {
        ++bits;
        count = (count + 1) >> 1;
    }
    return bits;
}

/* 所有表长上限与文件边界已由 fl4_open 检查。 */
static layout describe(const fl_font *font)
{
    const uint8_t *p = font->bytes;
    layout v;
    v.data = p;
    v.shared = u32(p + 16);
    v.templates = u32(p + 20);
    v.width = p[44];
    v.ref_bits = id_width(v.shared);
    v.id_bits = id_width(v.templates);
    v.offset = p + HEADER + 8 * u32(p + 8);
    v.index = v.offset + v.width * (font->count + v.shared + 1);
    v.blob = v.index + 2 * (v.templates + 1);
    v.book = v.blob + u32(p + 24);
    v.words = (unsigned)((p + u32(p + 28) - v.book) / 2);
    return v;
}

static uint32_t position(const layout *v, uint32_t i)
{
    const uint8_t *p = v->offset + i * v->width;
    return v->width == 3 ? u16(p) | ((uint32_t)p[2] << 16) : u32(p);
}

/* 区间按码点和字形序号同时严格递增，不允许跨过代理区。 */
static int valid_runs(const uint8_t *p, uint32_t runs, uint32_t count)
{
    uint32_t limit = 0;
    for(uint32_t i = 0; i < runs; ++i, p += 8)
    {
        uint32_t cp = u32(p), idx = u32(p + 4);
        uint32_t end = i + 1 < runs ? u32(p + 12) : count;
        if((!i && idx) || idx >= end || end > count || cp < limit ||
           cp > 0x10ffff || end - idx > 0x110000 - cp)
        {
            return 0;
        }
        limit = cp + (end - idx);
        if(cp < 0xe000 && limit > 0xd800)
        {
            return 0;
        }
    }
    return 1;
}

int fl4_open(fl_font *font, const void *bytes, size_t length)
{
    const uint8_t *p = bytes;
    if(!font || !p)
    {
        return FL_ARGUMENT;
    }
    *font = (fl_font){0};
    if(length < HEADER || memcmp(p, "FLC4", 4) || u32(p + 12) != length)
    {
        return FL_FORMAT;
    }
    uint32_t n = u32(p + 4), runs = u32(p + 8), d = u32(p + 16);
    uint32_t t = u32(p + 20), blob = u32(p + 24), start = u32(p + 28);
    uint32_t width = u32(p + 44);
    if(!n || n > 0x110000 || !runs || runs > n || d > 65536 ||
       t > 4096 || blob > 65535 || (width != 3 && width != 4) ||
       start >= length || u32(p + 32) < 16 + n * 12 + (d ? 8 + 5 * d : 0))
    {
        return FL_FORMAT;
    }
    uint32_t book = HEADER + 8 * runs + (n + d + 1) * width + (t + 1) * 2 + blob;
    if(start < book + 2 * ROOT_WORDS || start - book > 65536 || ((start - book) & 1) ||
       !valid_runs(p + HEADER, runs, n))
    {
        return FL_FORMAT;
    }
    fl_font f = {p, (uint32_t)length, n};
    layout v = describe(&f);
    if(position(&v, 0) != start || u16(v.index) || u16(v.index + t * 2) != blob)
    {
        return FL_FORMAT;
    }
    for(uint32_t i = 1; i <= n + d; ++i)
    {
        uint32_t next = position(&v, i);
        if(next <= start || next > length || !p[next - 1])
        {
            return FL_FORMAT;
        }
        start = next;
    }
    for(uint32_t i = 0; i < t; ++i)
    {
        uint32_t a = u16(v.index + 2 * i), b = u16(v.index + 2 * i + 2);
        if(b <= a || b - a > 31)
        {
            return FL_FORMAT;
        }
    }
    uint32_t crc = checksum(UINT32_MAX, p, 40);
    if(start != length || ~checksum(crc, p + 44, length - 44) != u32(p + 40))
    {
        return FL_FORMAT;
    }
    *font = f;
    return FL_OK;
}

/* 按码点或按序号查末个不大于 key 的区间。首区间前的缺字由调用方过滤。 */
static const uint8_t *find_run(const uint8_t *p, uint32_t key, unsigned field)
{
    uint32_t lo = 0, hi = u32(p + 8);
    p += HEADER;
    while(hi - lo > 1)
    {
        uint32_t mid = (lo + hi) / 2;
        if(u32(p + mid * 8 + field) <= key)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    return p + lo * 8;
}

static int opened(const fl_font *font)
{
    return font && font->bytes && font->length >= HEADER && !memcmp(font->bytes, "FLC4", 4);
}

uint32_t fl4_code(const fl_font *font, uint32_t index)
{
    if(!opened(font) || index >= font->count)
    {
        return UINT32_MAX;
    }
    const uint8_t *r = find_run(font->bytes, index, 4);
    return u32(r) + index - u32(r + 4);
}

static reader begin_record(const layout *v, uint32_t index)
{
    reader r = {v->data + position(v, index), v->data + position(v, index + 1), 0, 0, 1, 0};
    unsigned last = r.end[-1];
    while(!(last & 1))
    {
        last >>= 1;
        ++r.trim;
    }
    return r;
}

/* 每次最多请求 16 位。最后一个 1 是终止位，不得当作数据消费。 */
static unsigned fill(reader *r, unsigned n)
{
    while(r->left < n && r->p < r->end)
    {
        r->reg = (r->reg << 8) | *r->p++;
        r->left += 8;
    }
    return r->left - (r->p == r->end ? r->trim : 0);
}

static uint32_t take(reader *r, unsigned n)
{
    if(fill(r, n) < n)
    {
        r->error = 1;
        return 0;
    }
    r->left -= n;
    return (r->reg >> r->left) & ((1u << n) - 1);
}

/* 先查 8 位主表，长码再走最多 8 个二叉节点。即使码表有环也能退出。 */
static unsigned symbol(reader *r, const layout *v, unsigned ctx)
{
    unsigned have = fill(r, 16);
    uint32_t look = r->left < 16 ? r->reg << (16 - r->left) : r->reg >> (r->left - 16);
    unsigned at = (ctx << 8) + ((look >> 8) & 255);
    for(unsigned depth = 8; depth <= 16 && at < v->words; ++depth)
    {
        unsigned node = u16(v->book + 2 * at);
        if(!(node & 0x8000))
        {
            unsigned n = node >> 8;
            if(!n || n > have || (depth == 8 ? n > 8 : n != depth))
            {
                break;
            }
            r->left -= n;
            return node & 255;
        }
        if(depth == 16)
        {
            break;
        }
        at = (node & 0x7fff) + ((look >> (15 - depth)) & 1);
    }
    r->error = 1;
    return 0;
}

/* 两个三进制位为一组，表中存非零分量数。避免逐轴连续除以三。 */
static unsigned fields(unsigned tag)
{
    static const uint8_t used[9] = {0, 1, 1, 1, 2, 2, 1, 2, 2};
    unsigned code = tag >= 181 ? (tag - 181) >> 3 :
                    tag - (tag >= 100 ? 100u : tag >= 19 ? 19u : tag >= 10 ? 10u : 1u);
    return code < 9 ? used[code] : (unsigned)used[code % 9] + used[code / 9];
}


/* 读一个有效 ULEB。后一字节使用专用码表，长度上限与 FLC3 保持一致。 */
static int coordinates(reader *r, const layout *v, output *out, unsigned tag)
{
    unsigned first = tag < 10 ? 4u : tag < 19 ? 5u : 6u;
    for(unsigned n = fields(tag); n; --n)
    {
        uint32_t value = 0;
        for(unsigned shift = 0; ; shift += 7)
        {
            unsigned b = symbol(r, v, shift ? 7 : first);
            value |= (b & 127) << shift;
            if(r->error || (shift && !b) || value > 131070 || (shift == 14 && (b & 128)))
            {
                return FL_FORMAT;
            }
            if(out->pos == out->cap)
            {
                return FL_CAPACITY;
            }
            out->dst[out->pos++] = (uint8_t)b;
            if(b < 128)
            {
                break;
            }
        }
    }
    return FL_OK;
}

/*
 * 模板不超过 31 B。先用 32 位掩码记录已修补的位置，再按原指令边界检查。
 * 只允许改动坐标低七位，不能改变标签、指令数、整数宽度或跨越轮廓。
 */
static int stroke(reader *r, const layout *v, output *out, unsigned *prev)
{
    unsigned id = take(r, v->id_bits);
    unsigned patches = take(r, 2);
    if(r->error || id >= v->templates)
    {
        return FL_FORMAT;
    }
    unsigned start = u16(v->index + 2 * id);
    unsigned n = u16(v->index + 2 * id + 2) - start;
    if(n > out->cap - out->pos)
    {
        return FL_CAPACITY;
    }
    uint8_t *p = out->dst + out->pos;
    memcpy(p, v->blob + start, n);
    uint32_t changed = 0;
    for(unsigned k = 0; k < patches; ++k)
    {
        unsigned at = take(r, 5);
        int code = (int)take(r, 4);
        if(r->error || at >= n || (1u << at) <= changed)
        {
            return FL_FORMAT;
        }
        int b = (int)p[at] + code - (code < 8 ? 8 : 7);
        if(b < 0 || b > 255 || ((b ^ p[at]) & 128))
        {
            return FL_FORMAT;
        }
        p[at] = (uint8_t)b;
        changed |= 1u << at;
    }
    unsigned pos = 0;
    while(pos < n)
    {
        unsigned tag = p[pos];
        if(tag < 10 || tag > 252 || (changed & (1u << pos)) || (tag >= 100 && *prev < 19))
        {
            return FL_FORMAT;
        }
        ++pos;
        *prev = tag;
        for(unsigned i = fields(tag); i; --i)
        {
            uint32_t value = 0;
            for(unsigned shift = 0; ; shift += 7)
            {
                if(pos == n || shift > 14)
                {
                    return FL_FORMAT;
                }
                unsigned b = p[pos++];
                value |= (b & 127) << shift;
                if((shift && !b) || value > 131070)
                {
                    return FL_FORMAT;
                }
                if(b < 128)
                {
                    break;
                }
            }
        }
    }
    out->pos += n;
    return FL_OK;
}

/* 高频的两对 em 和字进分别用 0 和 10 表示，11 后跟原样四字节。 */
static int metrics(reader *r, const layout *v, output *out)
{
    if(out->cap - out->pos < 4)
    {
        return FL_CAPACITY;
    }
    uint8_t *dst = out->dst + out->pos;
    unsigned idx = take(r, 1);
    if(idx && take(r, 1))
    {
        for(unsigned i = 0; i < 4; ++i)
        {
            dst[i] = (uint8_t)take(r, 8);
        }
    }
    else
    {
        memcpy(dst, v->data + 48 + 4 * idx, 4);
    }
    out->pos += 4;
    return (r->error || !u16(dst)) ? FL_FORMAT : FL_OK;
}

/*
 * 整库恢复时保留原引用及其宽度。单字模式将引用展开成原始 L/Q/Z，
 * 只暂存外层位流一次。字典不允许 M 或引用，无递归和整库 RAM 缓存。
 */
static int decode(const layout *v, uint32_t index, int expand, output *out)
{
    reader r = begin_record(v, index), saved = {0};
    int body = index < v->shared;
    unsigned prev = body ? 1u : 0u;
    if(!body)
    {
        int rc = metrics(&r, v, out);
        if(rc)
        {
            return rc;
        }
    }
    while(fill(&r, 16))
    {
        unsigned ctx = !prev ? 0u : prev < 10 ? 1u : prev < 19 ? 2u : 3u;
        unsigned tag = symbol(&r, v, ctx);
        if(r.error || ((!prev) != (tag >= 1 && tag <= 9)))
        {
            return FL_FORMAT;
        }
        if(tag == 255)
        {
            int rc = stroke(&r, v, out, &prev);
            if(rc)
            {
                return rc;
            }
            continue;
        }
        if(tag == 253 || tag == 254)
        {
            unsigned bits = tag == 254 && v->ref_bits > 8 ? 8u : v->ref_bits;
            unsigned id = take(&r, bits);
            if(r.error || body || prev > 9 || id >= v->shared)
            {
                return FL_FORMAT;
            }
            if(expand)
            {
                saved = r;
                r = begin_record(v, id);
                body = 1;
            }
            else
            {
                if(out->cap - out->pos < (tag == 253 ? 3u : 2u))
                {
                    return FL_CAPACITY;
                }
                out->dst[out->pos++] = (uint8_t)tag;
                out->dst[out->pos++] = (uint8_t)id;
                if(tag == 253)
                {
                    out->dst[out->pos++] = (uint8_t)(id >> 8);
                }
                prev = 0;
            }
            continue;
        }
        if(tag >= 100 && prev < 19)
        {
            return FL_FORMAT;
        }
        if(out->pos == out->cap)
        {
            return FL_CAPACITY;
        }
        out->dst[out->pos++] = (uint8_t)tag;
        if(tag)
        {
            int rc = coordinates(&r, v, out, tag);
            if(rc)
            {
                return rc;
            }
        }
        else if(body)
        {
            if(fill(&r, 16))
            {
                return FL_FORMAT;
            }
            if(expand)
            {
                r = saved;
                body = 0;
            }
        }
        prev = tag;
    }
    return (r.error || prev || (body && expand)) ? FL_FORMAT : FL_OK;
}

int fl4_extract(const fl_font *font, uint32_t cp, uint8_t *dst, size_t capacity, fl_font *single)
{
    if(!opened(font) || !dst || !single || single == font)
    {
        return FL_ARGUMENT;
    }
    *single = (fl_font){0};
    const uint8_t *r = find_run(font->bytes, cp, 0);
    uint32_t base = u32(r), first = u32(r + 4);
    uint32_t count = u32(font->bytes + 8);
    uint32_t end = r + 8 == font->bytes + HEADER + 8 * count ? font->count : u32(r + 12);
    if(cp < base || cp - base >= end - first)
    {
        return FL_MISSING;
    }
    if(capacity < 28)
    {
        return FL_CAPACITY;
    }
    layout v = describe(font);
    output out = {dst, 24, capacity};
    int rc = decode(&v, v.shared + first + cp - base, 1, &out);
    if(rc || out.pos > UINT32_MAX)
    {
        return rc ? rc : FL_RANGE;
    }
    memcpy(dst, "FLC2", 4);
    store32(dst + 4, 1);
    store32(dst + 8, 16);
    store32(dst + 12, (uint32_t)out.pos);
    store32(dst + 16, cp);
    store32(dst + 20, 24);
    *single = (fl_font){dst, (uint32_t)out.pos, 1};
    return FL_OK;
}

size_t fl4_original_size(const fl_font *font)
{
    return opened(font) ? u32(font->bytes + 32) : 0;
}

int fl4_restore(const fl_font *font, uint8_t *dst, size_t capacity)
{
    if(!opened(font) || !dst)
    {
        return FL_ARGUMENT;
    }
    size_t len = fl4_original_size(font);
    if(capacity < len)
    {
        return FL_CAPACITY;
    }
    layout v = describe(font);
    uint32_t n = font->count;
    output out = {dst, 16 + 8 * n, len};
    memcpy(dst, "FLC3", 4);
    store32(dst + 4, n);
    store32(dst + 8, 16);
    store32(dst + 12, (uint32_t)len);
    if(v.shared)
    {
        uint8_t *table = dst + out.pos;
        store32(table, v.shared);
        out.pos += 8 + 4 * v.shared;
        for(uint32_t i = 0; i < v.shared; ++i)
        {
            store32(table + 4 + i * 4, (uint32_t)out.pos);
            int rc = decode(&v, i, 0, &out);
            if(rc)
            {
                return rc;
            }
        }
        store32(table + 4 + v.shared * 4, (uint32_t)out.pos);
    }
    for(uint32_t i = 0; i < n; ++i)
    {
        store32(dst + 16 + 8 * i, fl4_code(font, i));
        store32(dst + 20 + 8 * i, (uint32_t)out.pos);
        int rc = decode(&v, v.shared + i, 0, &out);
        if(rc)
        {
            return rc;
        }
    }
    if(out.pos != len || ~checksum(UINT32_MAX, dst, len) != u32(v.data + 36))
    {
        return FL_FORMAT;
    }
    return FL_OK;
}
