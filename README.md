# STM32G474VET6 LCD

**Photon** boots into an English menu on the 280 × 240 LCD. Tap **SW2** to
move, hold for **600 ms** to open or return. Choose **Graphics MV** for the
48-second real-time graphics loop, **IMU Tarot** for motion-controlled cards,
or **FontLab Test** for the vector text benchmark.

`make -j8` builds Photon. `make flash` verifies the target, programs it via
DAPLink and resets it. See the [controls, PC preview and measurements](Tests/Show/README.md)
or the [standalone tarot target](Tests/Tarot/README.md).

## 复用矢量文字库

[FontLab MCU 开发包](Middlewares/FontLab/SDK.md)提供独立的 C99 运行库和
[UTF-8 API](Middlewares/FontLab/fontlab_mcu.h)。可以直接用 CMake 的
`add_subdirectory(Middlewares/FontLab)` 链接 `FontLab::MCU` 和可选的 `FontLab::Subset`。
在工程根目录运行 `python -B Tools/fontlab/package.py` 输出可独立使用的源码包。
如果要离线重新裁字，见[完整包生成方法](Tools/fontlab/README.md)。

## 板卡演示

The full **FontBench** baseline is available with `make APP=bench -j8 flash`.
上电先执行字形自检、CPU 回放和整屏传输测试，
几秒后开始循环播放平移、旋转、缩放、流动和密集排字，每项约 5 秒。
顶部显示当前场景和动画区域传完的 FPS。底部显示三项内存指标，以及绘制耗时、
SPI 传输耗时和帧间隔 P95，耗时单位均为毫秒。进入新场景约 1 秒后显示首组数据。

| 进度条 | 含义 | 如何看 |
| --- | --- | --- |
| RAM MAX | 静态区、预留堆和启动自测以来观察到的主栈峰值之和占 128 KiB 的比例 | 跨场景保持最高值，复位重新统计 |
| CACHE | 当前场景已经存入字形命令的字节数占 10,752 B 的比例 | 换场景清空，遇到新字形才增长 |
| EDGE | 最近一秒，每帧单字最多使用的边数占 256 个槽位的比例，再取平均 | 反映轮廓复杂度，随内容和变换变化 |

CACHE 和 EDGE 都是已分配空间的使用率，已经包含在 RAM MAX 中。

默认使用 20 B 边记录。另提供保留 Q12 精度的 12 B 实验布局，256 条边节约 2 KiB，
两种布局分别编译到 `build` 和 `build_compact`。详见[旋转分带和边池实测](Tests/FontBench/rotation.md)、
[测试设计、指标口径及实测基线](Tests/FontBench/README.md)、
[字体选择与重新压缩](Tools/fontlab/README.md)和[光栅化接口](Middlewares/FontLab/README.md)。

## DAPLink 下载

使用 GNU Make、Arm GNU Toolchain 和 OpenOCD，确保命令行能找到
`make`、`arm-none-eabi-gcc` 和 `openocd`。在工程根目录执行下列命令。
GNU Make 会通过 `GNUmakefile` 加载 CubeMX 的 `Makefile` 和工程的 `project.mk`。

| 命令 | 操作 |
| --- | --- |
| `make probe` | 通过 SWD 读取设备 ID 和 Flash 容量 |
| `make -j8` | 生成 ELF、HEX 和 BIN，仅编译 |
| `make APP=bench EDGE=compact -j8` | 编译 12 B 边记录版本，可加 `flash` 烧录，采集时也需使用相同的 EDGE 参数 |
| `make -j8 flash` | 构建 ELF，检查芯片，写入内部 Flash，校验并复位运行 |
| `make bench-test` | 用主机 GCC 回归测试字形、旋转、缓存、RAM 进度条及局部刷新，安装 Pillow 后另生成预览 |
| `make APP=bench bench-report` | 用 DAPLink 只读抓取已完成的测试，不复位 |
| `python Tests/FontBench/report.py --wait 60` | 等待五个场景数据齐全，导出 JSON、CSV 和内存快照 |
| `python Tests/FontBench/compare.py` | 将最近实测与保存的参考值对比 |
| `python Tests/FontBench/compare.py --no-memory-growth` | 对照参考检查工作区、池容量折算的字节、栈峰值、RAM 和 Flash 是否增长 |
| `python Tests/FontBench/edge_sweep.py` | 主机统计 2,102 字在 3 档字号、7 种角度下的边数及分带需求 |
| `python Tests/FontBench/compact_diff.py` | 对照两种边布局的字进、RGB565 校验值和越界回退 |
| `make APP=menu -j8` | 单独在 build_menu 编译旧 LVGL 菜单，不烧录 |

下载前让电机等外设处于可安全复位的状态。默认 SWD 时钟为 1000 kHz，
连接不稳定时可先试 `make probe SWD_KHZ=100`，下载时也可传入相同参数。
设备检查要求 ID 为 `0x469`、Flash 为 512 KiB，多个型号共用此 ID。

## DRG ST-10 接线

| DAPLink 信号 | 板上 J4 | MCU |
| --- | --- | --- |
| SWCLK | 1 | PA14 |
| SWDIO | 2 | PA13 |
| GND | 3 | GND |
| NRST（可选） | 7 | PG10/NRST |

板载 Type-C 可以给核心板供电。使用独立供电时避免再将调试器的电源输出并接到板上。
若探针需要 VTref 输入，请按探针说明接目标板 3.3 V 参考电压。
保持 BOOT0 默认下拉即可使用 SWD，无需安装 J3 跳帽。DAPLink 虚拟串口与
核心板的 USB 数据线（PA11、PA12）相互独立。

测试模式停用菜单按键扫描，不启动电机通信，初始化后释放 FDCAN2 引脚。
备用菜单工程将 PB12、PB13 用作 FDCAN2 RX、TX。按 ST-10 原理图，这两个引脚也连接
外部 Flash 的片选和时钟。使用 CAN 前请确认 U3 的实际贴装及外部收发器接线。
