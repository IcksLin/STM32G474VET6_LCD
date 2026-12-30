#include "probe.h"
#include "serial_draw.h"
#include "flc4.h"

#if FL_SIDE < 32
#error The optional FontLab probe needs FL_SIDE >= 32
#endif

/* 由 embedded/charset.txt 选取，字体声明与授权见 fonts/ 下的六份 OFL。 */
static const uint8_t fixture[] =
{
#include "bringup.inc"
};

/* 参考值来自 FLV1 的 A8 输出和独立的逐通道舍入混合。每个码点单独校验。 */
static const uint32_t expected[] =
{
    UINT32_C(0x83c09480), UINT32_C(0x9112aecb), UINT32_C(0x0927f98a), UINT32_C(0x76307271),
    UINT32_C(0xbe4d7594), UINT32_C(0x2c3ddc37), UINT32_C(0xe5337bb8), UINT32_C(0x2b531345)
};

/* 低字节优先，消除主机和目标端序差异。CRC 仅用于回归检查。 */
static uint32_t update_crc(uint32_t crc, uint32_t value, unsigned count)
{
    for(unsigned b = 0; b < count; ++b)
    {
        crc ^= value & 255u;
        value >>= 8;
        for(unsigned k = 0; k < 8; ++k)
        {
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
        }
    }
    return crc;
}

int fl_probe_run(fl_probe_report *report)
{
    /* Only linked by callers of the convenience API. */
    static fl_probe_workspace work;
    return fl_probe_run_with_workspace(report, &work);
}

int fl_probe_run_with_workspace(fl_probe_report *report, fl_probe_workspace *work)
{
    if(!report || !work)
    {
        return FL_ARGUMENT;
    }
    *report = (fl_probe_report){0};
    report->buffers = sizeof(work->workspace) + sizeof(work->pool) +
                      sizeof(work->scratch) + sizeof(work->pixels);
    fl_font font;
    int rc = fl4_open(&font, fixture, sizeof(fixture));
    if(rc)
    {
        return rc;
    }
    if(font.count != sizeof(expected) / sizeof(expected[0]))
    {
        return FL_FORMAT;
    }
    const fl_point origin = {4 * FL_ONE, 20 * FL_ONE};
    const fl_draw_buffers buffers = {&work->workspace, work->pool, 64,
                                     work->scratch, sizeof(work->scratch)};
    uint16_t *pixels = work->pixels;
    for(uint32_t n = 0; n < font.count; ++n)
    {
        report->codepoint = fl4_code(&font, n);
        report->expected = expected[n];
        report->actual = 0;
        /* 非均匀背景可暴露步长、通道次序及半透明混合错误。 */
        for(uint32_t i = 0; i < 32 * 32; ++i)
        {
            pixels[i] = (uint16_t)(40503u * i + 0x1234u);
        }
        fl_draw_info info;
        rc = fl_draw_rgb565(&font, report->codepoint, 16, origin, FL_ONE / 32,
                            &buffers, 32, 32, pixels, 32, 0xfde0u, &info);
        if(rc)
        {
            return rc;
        }
        uint32_t crc = update_crc(UINT32_MAX, (uint32_t)info.advance, 4);
        for(unsigned i = 0; i < 32 * 32; ++i)
        {
            crc = update_crc(crc, pixels[i], 2);
        }
        report->actual = ~crc;
        if(report->actual != report->expected)
        {
            return FL_OUTPUT;
        }
        ++report->passed;
        if(info.bands > 1)
        {
            ++report->split;
        }
    }
    return FL_OK;
}
