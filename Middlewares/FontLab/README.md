# FontLab MCU 运行库

新增 [0.2.0 开发包说明](SDK.md) 和 [C/C++ 公共入口](fontlab_mcu.h)。
最小示例见 [quickstart.c](examples/quickstart.c)，导出流程见[打包工具](../../Tools/fontlab/README.md)。

此目录从用户提供的 `FontLab-MCU-0.1.0.zip` 提取 C99 绘制内核及原始 8 字自检。
打包器及 PC 基准程序保留在原压缩包中。字形数据源为 Noto 字体的静态轮廓子集，
对应的版权声明和 SIL OFL 1.1 许可位于 [fonts](fonts/)。
字体许可仅适用于字体数据。压缩包未给 C 源码单列许可。

## 本地扩展

[serial_draw.h](serial_draw.h) 中的 `fl_draw_transformed_rgb565` 在标准接口末尾增加
Q15 余弦和正弦。将 `ppem` 作为缩放参数，`origin` 作为窗口内的 Q12 基线原点。
屏幕向下为正 y，因而 `(0,32768)` 表示顺时针 90 度，`(32768,0)` 沿用普通路径。
引擎在曲线细分前变换端点和控制点，单字内部的带预检、裁剪、逐行重放使用相同的变换。
返回字进以原始基线方向的 Q12 标量表示。内核无需浮点库。

[缩放和旋转](outline_math.h)把每字的 Q32 比例拆成整数与有符号小数，
用 32 位乘法和高字舍入恢复 Q12 坐标。缩放仍先于旋转，负半格仍向远离零的方向舍入。
GNU Arm 的 Cortex-M4 构建使用 SMMULR、SMULL 和 SMLAL，主机使用等价的 C 整数运算。
坐标范围和边池上限保持不变。

所有编译单元应使用相同的 `FL_COMPACT_EDGES`。默认的 `fl_edge` 为 20 B。
用 `make EDGE=compact` 可编译 12 B 版本，保留 Q12 精度。坐标或增量超界时
`fl_prepare` 返回 `FL_CAPACITY`，串行绘制接口自动分带并在必要时逐行重放。
详见[位布局、边界与板上对照](../../Tests/FontBench/rotation.md)。

工程根目录的 `make bench-test` 会用主机 GCC 跑 [变换回归](tests/test_transform.c)。
缩放对照直接使用整数除法。对当前 em=2000 穷举全部 1 至 1024 px 和 −32768 至 32768
设计坐标，另对每个合法 em 抽查边界、奇偶和正负坐标。
矩形测试单独计算 90 度及任意角度的期望几何，FLC4 测试则在彩色背景上覆盖 8 个字、
3 组字号和原点、6 组旋转系数，以及 0 至 2048 的 8 档边池容量。
所有输出均与同条件整字渲染逐像素比较，包含目标行的填充区。
