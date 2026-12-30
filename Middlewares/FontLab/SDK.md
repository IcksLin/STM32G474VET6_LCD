# FontLab MCU 0.2.0

将 FLC4 压缩矢量字库绘制到已有的 RGB565 缓冲区。库用 C99 实现，支持 C++ 调用。
不依赖 HAL、操作系统、浮点库、堆分配或特定屏幕。输入字库可直接放在可寻址的 Flash。

从 [fontlab_mcu.h](fontlab_mcu.h) 和 [最小示例](examples/quickstart.c) 开始。
下文相对路径以解压后的 SDK 根目录为准。

## 接入工程

**CMake** 将解压目录改名为 `FontLab`，放入工程的 `third_party`。在定义应用目标后加入以下两行。

```cmake
add_subdirectory(third_party/FontLab)
target_link_libraries(my_app PRIVATE FontLab::MCU FontLab::Subset)
```

`FontLab::MCU` 只包含运行库。用自己的字库时，去掉 `FontLab::Subset`，改为链接自己的数据。
库不设置处理器、浮点 ABI、优化级别或链接脚本，这些选项跟随应用工具链。

**Make、Keil 或 CubeIDE** 将包根目录和 `assets/` 加到头文件搜索路径，按以下清单加入源文件。

```text
fontlab_mcu.c   outline.c   raster.c   serial_draw.c   flc4.c   blend.c
assets/font_data.c
```

所有使用这些头文件的 C 和 C++ 文件统一设置 `FL_SIDE=128`、`FL_CARRY=16`、
`FL_COMPACT_EDGES=0`。裸头文件未定义 FL_SIDE 时沿用原库的 256。
库和字库文件按 C 编译。C++ 先包含 `fontlab_mcu.h` 再包含 `font_data.h`。
源文件和执行字符集均使用 UTF-8。不要将 tests、tools 和 examples 整个递归加入固件。

## 最短调用示例

```c
#include "fontlab_mcu.h"
#include "font_data.h"

static fl_mcu font;
static fl_workspace ws;
static fl_edge pool[256];
static uint8_t scratch[FB_FONT_SCRATCH_BYTES];

int text_init(void)
{
    fl_draw_buffers b = {&ws, pool, 256, scratch, sizeof scratch};
    return fl_mcu_init(&font, fb_font_data, fb_font_size, &b);
}

/* panel 指向一块已填好背景的 280 × 80 RGB565 画布。 */
int text_frame(uint16_t *panel)
{
    fl_surface565 dst = {panel, 280, 80, 280};
    fl_text_style s = fl_mcu_style(24, 0xffff);
    s.fallback = '?';
    return fl_mcu_draw_utf8(&font, &dst, 8, 34, &s, "你好，世界！", NULL);
}
```

启动时调用一次 `text_init()` 并检查返回值。每次先准备背景，再调用 `text_frame()`。
成功后由应用提交脏区、启动 DMA 或调用屏幕刷新函数。DMA 读取完毕前，避免改写同一块缓冲区。
如果只刷新一块 100 × 36 的区域，例如从画布坐标 (20, 12) 开始，可用
`fl_surface565 dst = {panel + 12 * 280 + 20, 100, 36, 280};`，传入的坐标相对这块区域。
库只处理本机字节序的 RGB565。屏幕要求高字节先发时，请在传输层处理。

## 公开 API

| 接口 | 用途 |
| --- | --- |
| `fl_mcu_init` | 校验 FLC4 并复制缓冲区描述。字库和工作内存由调用者持有，无需释放函数。初始化失败保留原上下文 |
| `fl_mcu_style` | 返回默认样式，字号为每 em 像素数，前景色为 RGB565，正立，容差 1/32 px，缺字时报错 |
| `fl_mcu_measure_utf8` | 测量单行文本，返回沿基线的字进，适合对齐。需要解包暂存区，不写画面 |
| `fl_mcu_draw_utf8` | 按 UTF-8 顺序绘制，旋转时基线也跟随旋转 |
| `fl_mcu_draw_glyph` | 按 Unicode 标量绘制单字，适合逐字动画，例如 `0x4E2D` 表示“中” |

- 原点为首字基线笔尖，x 向右、y 向下，单位为像素，可为负数。字号范围 1 至 1024。
  `fl_text_result.advance_q12` 是旋转前的字进，除以 `FL_ONE` 得到像素长度。可见笔画可能越过字进。
  `glyphs` 和 `bytes` 表示已完成的字形数与原文本字节数，单字接口的 bytes 为零。
  `peak_edges` 为本次绘制成功分带的最大用边数。测量时为零。
- `style.cos_q15` 与 `style.sin_q15` 各为 −32768 至 32768。顺时针 90° 取 `0, 32768`，
  顺时针 45° 取 `23170, 23170`。旋转中心为传入的基线原点。平移改 x、y，缩放改 ppem。
- 输入为以 NUL 结束的单行 UTF-8。逐码点绘制，不进行换行、字偶距调整、双向排版或复杂文字塑形。
  `fallback = 0` 遇到缺字立即停止，设置为 `'?'` 会在缺字时重试一次。非法编码总是报错。
- 成功返回 `FL_OK`。失败时已画内容保留。传入非空结果可用 `text + result.bytes` 定位未完成的字符。
  可先测量来检查编码与字符覆盖。测量不校验最终屏幕坐标，极端坐标仍可能导致绘制失败。

| 错误 | 含义与处理 |
| --- | --- |
| `FL_ARGUMENT` | 检查指针、步长、旋转系数、字号和工作区 |
| `FL_FORMAT` | 检查 UTF-8、FLC4 校验和及字形数据 |
| `FL_MISSING` | 补充字表或指定可用的缺字替代字符 |
| `FL_CAPACITY` | 高层接口需加大单字解包区，默认使用随字库生成的宏 |
| `FL_RANGE` | 减小字号、坐标或单行长度。内核坐标限制约为正负 32768 像素 |
| `FL_OUTPUT` | 底层 A8 回调中止或自检输出不符 |

## 内存与并发

| 资源 | 默认 | 紧凑布局 |
| --- | ---: | ---: |
| 工作区，FL_SIDE 128、FL_CARRY 16 | 1,000 B | 1,000 B |
| 256 条边 | 5,120 B | 3,072 B |
| 默认字库的单字暂存区 | 2,811 B | 2,811 B |
| 上述三项合计 | 8,931 B | 6,883 B |

以上按 Cortex-M4 ABI 计算，不含对齐、上下文、调用栈和目标像素。可用 `sizeof` 在目标平台确认。
内核不会自动分配帧缓冲或字形缓存。每个并发调用需要独占工作区、边池及解包区，只读字库可共享。
避免在主循环和中断中同时使用同一上下文。库不会保留输出缓冲指针。

大于 FL_SIDE 的画布按不重叠的窗口绘制，步长始终以像素计。窗口越多，轮廓遍历次数越多。
每块使用局部坐标，曲线中点的定点取整可能让分块与单窗渲染在边缘有细微差异。
需要单窗一致性时，令 FL_SIDE 覆盖目标区域长边，或传入合适的局部视口。
边池不足会自动按需分带，单行仍超限时逐行重放。允许 `edges = NULL, capacity = 0` 来节省整个边池。

CMake 通过 `FONTLAB_SIDE`、`FONTLAB_CARRY`、`FONTLAB_COMPACT` 控制布局并向应用传递宏。
设 `-DFONTLAB_COMPACT=ON` 可切换 12 B 边。该设置影响 ABI，手动配置时须统一重编所有相关文件。

## 进阶接口与动画

- [serial_draw.h](serial_draw.h) 提供 Q12 亚像素笔尖、单字旋转和分带统计。
  用 `fl_draw_transformed_rgb565` 可读取 `fl_draw_info` 的分带数、重放行数和准备次数。
- [flc4.h](flc4.h) 中的 `fl4_extract` 可将单个字形还原为 FLC2。其字节保存在传入的暂存区内。
  如需缓存，保留该区直至最后一次使用。普通高层调用会覆盖共享暂存区。
- [fontlab.h](fontlab.h) 支持 `fl_open` 打开 FLV1 或 FLC1 至 FLC3。对解包后的字形调用
  `fl_prepare` 和 `fl_raster` 可得到 A8 覆盖率回调。其他像素格式可在回调内处理。
  [blend.h](blend.h) 提供 RGB565 软件混合与可选的同步 DMA2D 混合回调。
- `examples/animation/fb_scene.c` 保留板测的五种动画、可选命令缓存和脏区打包，可单独链接
  `FontLab::Animation`。该示例使用 C11 和 280 × 80 画布，建议 FL_SIDE 至少 128。
  `FbRenderer r = {0}; r.font = font.font; r.buffers = font.buffers;` 后调用
  `fb_render(&r, panel, scene, elapsed_ms, &frame)`，其中 `FbFrame frame;`，scene 为 0 至 4。
  需脏区时维护零初始化的 `FbHistory`，调用 `fb_pack(panel, &history, &frame, first_frame)`。
  它会原地打包。按 `frame.rect[i]` 的位置和尺寸发送 `panel + frame.rect[i].offset`，首帧强制全量刷新。

## 在 PC 验证

以下命令使用 CMake 3.20 或以上版本、Ninja 和主机 GCC。在包根目录运行。

```sh
cmake -S . -B build -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_BUILD_TYPE=Release -DFONTLAB_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

测试包括 UTF-8、字进、旋转、跨窗口、非连续行距、边界错误、零边池，以及原始 8 字自检和变换回归。
主机示例生成 `build/fontlab.ppm`。在 MCU 上可单独编入 `embedded/probe.c`，
用 `fl_probe_run_with_workspace` 做无屏验证，8 字全部通过时最后一字 CRC 为 `2B531345`。

## 按项目重新裁字

默认 `assets/font_data.c` 包含 2,102 个码点，FLC4 为 424,309 B。字表含 2,000 个常用汉字、
95 个可打印 ASCII、6 个中文标点和一个压力字形。字库及源文件无需在设备端重新压缩。

保持原字库时不需要 Python。重新裁字需 Python 3.11 或以上版本及主机 GCC。
将需要的字符写入 UTF-8 文件 `my_chars.txt`，空格有效，换行忽略。完整包内含
`tools/encoder-0.1.0.zip`，其中只有原版全量 FLV1、压缩器和离线校验所需的源码。
运行版可给同一脚本传入原始 `FontLab-MCU-0.1.0.zip`，路径作为第一个参数。

```sh
python -B tools/build_font.py --charset my_chars.txt --output-dir custom --output-flc4 custom.flc4
```

脚本执行 FLV1 → FLC1 → FLC2 → FLC3 → FLC4，校验逐字节还原、轮廓与 RGB565。
仅能选择原始全量字库已有的字符。默认压缩预算 415 KiB，可用 `--max-bytes` 指定字节数。
替换时同时使用新生成的 `font_data.c` 和 `font_data.h`，移除旧数据目标，重新编译所有使用
`FB_FONT_SCRATCH_BYTES` 的文件。省略 `--output-dir` 会改写默认 assets 下的两个文件。
主机测试和五场动画依赖原字表，建议将自定义字库放在单独目录中。

## 来源和许可

本版本基于用户提供的 FontLab MCU 0.1.0 和 STM32G474 工程已验证的光栅内核。
Noto 字体轮廓经过筛选、转换与压缩，字体数据适用 SIL OFL 1.1。
随字体保留 [fonts](fonts/) 下的六份原版权和许可声明。
原始包未给 C 和 Python 源码单列许可，字体许可不涵盖这些代码。本包未另行授予源码许可。
文件校验清单位于 `SHA256SUMS.txt`。
