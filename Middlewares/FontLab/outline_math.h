#ifndef FL_OUTLINE_MATH_H
#define FL_OUTLINE_MATH_H

#include "fontlab.h"

/* 每字只除一次。将 Q32 比例分解成整数和有符号小数，避免 64×32 乘法。
 * 取严格大于真值的下一个 Q32 刻度，即使整除也加一。|v|<=32768，
 * 总误差 <= 1/131072，严格小于非半格的最小间距 1/(2*65535)。
 * 正负半格都略向远离零的方向偏移，故 SMMULR 的半入结果等于原舍入。 */
typedef struct
{
    int32_t whole, fraction;
} fl_scale_factor;

static inline fl_scale_factor fl_make_factor(uint16_t ppem, uint16_t em)
{
    int64_t q = ((int64_t)ppem * FL_ONE << 32) / em + 1;
    int32_t whole = (int32_t)((q + (INT64_C(1) << 31)) >> 32);
    return (fl_scale_factor){whole, (int32_t)(q - ((int64_t)whole << 32))};
}

static inline int64_t fl_scaled(int32_t v, fl_scale_factor f)
{
    int32_t fraction;
#if defined(__ARM_FEATURE_DSP) && defined(__GNUC__) && defined(__arm__)
    __asm__("smmulr %0, %1, %2" : "=r"(fraction) : "r"(v), "r"(f.fraction));
#else
    /* 加偏置后取高字，避免依赖负数的右移方式。 */
    int64_t product = (int64_t)v * f.fraction + (INT64_C(1) << 31);
    fraction = (int32_t)((uint64_t)(product + (INT64_C(1) << 62)) >> 32) - (1 << 30);
#endif
    /* 很小的 em 也允许超过 int32 的中间量，在加原点后统一判断范围。 */
    return (int64_t)v * f.whole + fraction;
}

/* 缩放已检查坐标在 ±2^27 内，旋转系数为 Q15。显式使用有符号
 * 32×32 乘加，避免 GCC 将上游的 64 位比例运算传播到旋转点积中。 */
static inline int64_t fl_dot(int32_t x, int32_t a, int32_t y, int32_t b)
{
#if defined(__ARM_FEATURE_DSP) && defined(__GNUC__) && defined(__arm__)
    int64_t dot;
    __asm__("smull %Q0, %R0, %1, %2\n\t"
            "smlal %Q0, %R0, %3, %4"
            : "=&r"(dot) : "r"(x), "r"(a), "r"(y), "r"(b));
    return dot;
#else
    return (int64_t)x * a + (int64_t)y * b;
#endif
}

#endif
