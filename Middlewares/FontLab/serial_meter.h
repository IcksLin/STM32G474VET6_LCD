#ifndef SERIAL_METER_H
#define SERIAL_METER_H
#include <stdint.h>

/* 仅给独立的计数构建使用，不在被计时的二进制中读取或写入。 */
typedef struct
{
    uint64_t old64, div64, div32;      /* 扫描交点及切列的变分母除法。 */
    uint64_t old_cols, columns;        /* 逐列前缀和步数。 */
    uint64_t old_bytes, bytes;         /* 差分数组逻辑访问字节，含清空、读改写和前缀。 */
    uint64_t reused, spills;           /* 交点复用次数和溢出到下一行起始桶的次数。 */
    uint64_t visits, vertical, single; /* 可见边行段数、垂直行段数、单列快速路径次数。 */
    uint64_t rows, dense;              /* 非空行数及需要宽精度重算的行数。 */
} fl_counts;
extern fl_counts fl_count;
#define METER(field, amount) (fl_count.field += (uint64_t)(amount))
#endif
