#ifndef FLC4_H
#define FLC4_H

#include "fontlab.h"

/**
 * @brief 校验 FLC4 文件校验和、字典边界和有序码点区间。
 * @param font 返回只读 FLC4 视图，仅用于 fl4_ 接口。
 * @param bytes 文件首地址，允许非对齐。
 * @param length 文件长度，单位 B。
 * @return FL_OK 或负错误码。
 * @note 初始化时完整扫描一次文件，使用期间字节须保持有效且不变。
 */
int fl4_open(fl_font *font, const void *bytes, size_t length);

/**
 * @brief 按升序索引读取 Unicode 码点。
 * @param font 已打开的 FLC4 视图。
 * @param index 从零开始的字形序号。
 * @return Unicode 标量，越界返回 UINT32_MAX。
 */
uint32_t fl4_code(const fl_font *font, uint32_t index);

/**
 * @brief 单独还原一个字形为可供 fl_prepare 使用的 FLC2 视图。
 * @param font 已打开的 FLC4 视图。
 * @param cp 目标 Unicode 标量。
 * @param dst 调用方提供的暂存区，不得与字库重叠。
 * @param capacity 暂存区容量，单位 B，含单字头、索引和度量共 28 B。
 * @param single 返回指向 dst 的视图，必须与 font 分离。
 * @return FL_OK、FL_MISSING、FL_CAPACITY 或其他负错误码。
 * @note 成功后可对同一字形反复分带绘制。失败时 dst 可能部分写入。
 */
int fl4_extract(const fl_font *font, uint32_t cp, uint8_t *dst, size_t capacity, fl_font *single);

/**
 * @brief 返回整库还原所需的 FLC3 输出字节数。
 * @param font 已打开的 FLC4 视图。
 * @return 文件长度，参数无效返回 0。
 */
size_t fl4_original_size(const fl_font *font);

/**
 * @brief 还原完整的 FLC3 文件并校验原文件 CRC32。
 * @param font 已打开的 FLC4 视图。
 * @param dst 输出缓冲区，不得与输入重叠。
 * @param capacity 输出容量，单位 B。
 * @return FL_OK 或负错误码。仅成功时可使用输出。
 * @note 用于离线转换，嵌入式按字读取请使用 fl4_extract。
 */
int fl4_restore(const fl_font *font, uint8_t *dst, size_t capacity);

#endif
