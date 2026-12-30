#ifndef FL_EDGE_STORAGE_H
#define FL_EDGE_STORAGE_H
#include "fontlab.h"

/* Optional in-memory layout for Q12 edges, independent of the FLC4 file.
 * x, y   [21:0] biased start coordinate     [31:22] low 10 bits of delta
 * extra  [9:0] high dx   [19:10] high dy   [31:20] next index plus one
 * Zero link = end. No bitfields, unaligned words, or rounding of coordinates.
 * Positions are relative to the current drawing window / band. */
#if FL_COMPACT_EDGES
#define FL_EDGE_LIMIT 4095u
#define FL_EDGE_BIAS (128 * FL_ONE)

static inline int fl_edge_store(fl_edge *e, fl_point a, fl_point b)
{
    uint32_t x = (uint32_t)a.x + FL_EDGE_BIAS;
    uint32_t y = (uint32_t)a.y + FL_EDGE_BIAS;
    uint32_t dx = (uint32_t)b.x - (uint32_t)a.x;
    uint32_t dy = (uint32_t)b.y - (uint32_t)a.y;
    if((x | y) >= (1u << 22) ||
       ((dx + FL_EDGE_BIAS) | (dy + FL_EDGE_BIAS)) >= (1u << 20))
    {
        return FL_CAPACITY;
    }
    e->x = x | (dx << 22);
    e->y = y | (dy << 22);
    e->extra = ((dx >> 10) & 1023u) | (dy & 0xffc00u);
    return FL_OK;
}

static inline int32_t fl_edge_delta(uint32_t d)
{
    return (int32_t)(d ^ (1u << 19)) - (1 << 19);
}

static inline fl_point fl_edge_start(const fl_edge *e)
{
    fl_point a = {(int32_t)(e->x & 0x3fffffu) - FL_EDGE_BIAS,
                  (int32_t)(e->y & 0x3fffffu) - FL_EDGE_BIAS};
    return a;
}

static inline fl_point fl_edge_end(const fl_edge *e)
{
    fl_point b = fl_edge_start(e);
    b.x += fl_edge_delta((e->x >> 22) | ((e->extra & 1023u) << 10));
    b.y += fl_edge_delta((e->y >> 22) | (e->extra & 0xffc00u));
    return b;
}

static inline uint16_t fl_edge_link(const fl_edge *e)
{
    return (uint16_t)((e->extra >> 20) - 1u);
}

static inline void fl_edge_set_link(fl_edge *e, uint16_t next)
{
    e->extra = (e->extra & 0xfffffu) | (((uint32_t)next + 1u) << 20);
}
#else
#define FL_EDGE_LIMIT UINT16_MAX

static inline int fl_edge_store(fl_edge *e, fl_point a, fl_point b)
{
    *e = (fl_edge){a, b, 0};
    return FL_OK;
}

static inline fl_point fl_edge_start(const fl_edge *e) { return e->a; }
static inline fl_point fl_edge_end(const fl_edge *e) { return e->b; }
static inline uint16_t fl_edge_link(const fl_edge *e) { return e->next; }
static inline void fl_edge_set_link(fl_edge *e, uint16_t next) { e->next = next; }
#endif
#endif
