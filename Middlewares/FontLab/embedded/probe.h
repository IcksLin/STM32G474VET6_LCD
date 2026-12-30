#ifndef FONTLAB_PROBE_H
#define FONTLAB_PROBE_H

#include "fontlab.h"

typedef struct
{
    uint32_t codepoint;    /* 当前或最后一个码点，字库打开失败时为 0。 */
    uint32_t expected;     /* 字进和 RGB565 像素的预期 CRC32。 */
    uint32_t actual;       /* 目标平台计算出的 CRC32。 */
    size_t buffers;        /* 四块缓冲之和，含目标像素，不含对齐填充，单位 B。 */
    uint16_t passed;       /* 已通过的码点数，全部成功时为 8。 */
    uint16_t split;        /* 其中需要多带绘制的码点数。 */
} fl_probe_report;

typedef struct
{
    fl_workspace workspace;
    fl_edge pool[64];
    uint8_t scratch[396];
    uint16_t pixels[32 * 32];
} fl_probe_workspace;

/** @brief 使用调用方独占的临时工作区自检。无需预清零，返回后即可复用。 */
int fl_probe_run_with_workspace(fl_probe_report *report, fl_probe_workspace *work);

/**
 * @brief 在 RAM 中绘制内置的八个字形并逐字核对，独立于屏幕和系统时钟。
 * @param report 接收自检进度与首处差异，不能为空。
 * @return FL_OK 表示全通过，FL_OUTPUT 表示字进或图像校验失败，其他值为库错误。
 * @note 使用静态独占缓冲，不可重入。仅用于联调，建议从主循环或启动自检调用。
 */
int fl_probe_run(fl_probe_report *report);

#endif
