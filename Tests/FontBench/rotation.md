# 旋转时的边池需求与 12 字节边记录

板上默认使用 256 条 × 20 B，优先保证常规绘制速度。另提供 `EDGE=compact` 构建，
用 256 条 × 12 B 换回 2 KiB RAM。两种布局均使用原 FLC4 字库，保持 Q12 坐标精度、
曲线容差和抗锯齿算法。布局在编译时选择，同一固件中只分配一份边池。

## 小角度为什么也会增加边数

[轮廓生成](../../Middlewares/FontLab/outline.c)先变换端点与控制点，再细分曲线。
对轮廓线段，光栅器按有向的高度差积分。正好水平的线段有 `dy = 0`，可以跳过。
旋转后 `dy′ = dx × sin θ + dy × cos θ`。一条 32 px 的水平边在 1° 时已有约 0.56 px
的高度差，可能改变一整排像素的覆盖率。用阈值删去近水平边会改变笔画。
在 90° 附近，原来的竖边有机会成为水平边，边数并不随角度单调增加。曲线细分也有少量变化。

[主机扫描](edge_sweep.c)使用实际字库与 C 轮廓生成器，固定 128 × 80 单字窗口，
中心为 (64, 40)，容差 1/32 px，旋转系数取最近的 Q15 值。
[汇总 CSV](baseline/edge-sweep.csv)包含 2,102 个码点 × 3 个字号 × 7 个角度。
下表摘取其中 2,000 个汉字。每个字权重相同，未按真实语料的字频加权。

| px | 角度 | 总线段均值 | 非水平边均值 | 整字 P95 | 整字最大 | 整字超过 256 的字数 | 每 8 行分带后峰值 P95 / 最大 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 16 | 0° | 93.64 | 80.60 | 142 | 238 | 0 | 95 / 157 |
| 16 | 1° | 93.62 | 93.61 | 158 | 257 | 1 | 103 / 160 |
| 32 | 0° | 121.09 | 107.55 | 193 | 303 | 14 | 91 / 137 |
| 32 | 1° | 121.28 | 121.26 | 211 | 321 | 24 | 97 / 144 |
| 32 | 45° | 119.82 | 119.74 | 206 | 313 | 19 | 89 / 141 |
| 32 | 90° | 121.09 | 108.99 | 198 | 305 | 16 | 85 / 126 |
| 64 | 0° | 155.63 | 141.05 | 260 | 432 | 108 | 80 / 124 |
| 64 | 1° | 155.61 | 155.59 | 276 | 450 | 164 | 83 / 127 |
| 64 | 45° | 153.63 | 153.55 | 269 | 429 | 145 | 75 / 126 |
| 64 | 90° | 155.63 | 143.47 | 263 | 434 | 121 | 74 / 111 |

整字需求是未经分带的非水平边数。固定 8 行分带是按边与各带的重叠关系估算，
对整字超出 256 条的样本另用真实分带过滤器核对。跨带的边会重复处理。
所有汉字测试中，固定 8 行分带的最大需求为 160 条。压力字形 U+FDFD 在 64 px、
0° 下单带仍可达 970 条，固定带高无法保证容量。表中分带数据只反映空间需求。

[实际绘制](../../Middlewares/FontLab/serial_draw.c)先试整字，容量不足时再试可见高度。
仍超限就将带高减半，成功后下一带最多尝试两倍高度。单行仍装不下就绕过边池，
逐行重放轮廓并以宽精度累加。这样能限制用量，大字和长斜边可能增加重复解码和细分的时间。
44,142 组样本中，1,190 组实际使用多带，共 5 行需要逐行重放。

屏幕 EDGE 取最近一秒各帧中单字成功使用的最大槽数，再求平均并除以 256。
分带前需要 450 条边的字不会在仪表上读到 450。RAM MAX 包含固定边池和
89,600 B 的双页画布，EDGE 上升不会触发堆分配。当前五场动画实测单帧最高是平移的
230 条，旋转场景最高 178 条。场景使用的字不同，隔离角度影响应看上表。

板上另用相同的 16 个时间点、626 个字形实例重放密集场景，单独开关逐字倾斜。
两组都启用缓存且不发送到屏幕。[标准版原始数据](baseline/reference.json)中的
`dense_cached_upright` 和 `dense_cached` 可直接对照。

| 指标 | 正立 | 逐字倾斜 |
| --- | ---: | ---: |
| 16 帧总线段 | 46,876 | 46,847 |
| 16 帧非水平边 | 40,061 | 46,816 |
| FLC4 解包 ms/帧 | 0.405 | 0.405 |
| 轮廓准备 ms/帧 | 8.949 | 10.553 |
| 光栅与混合 ms/帧 | 8.321 | 10.311 |
| 完整 CPU 绘制 ms/帧 | 18.246 | 21.858 |

倾斜每帧多用 3.612 ms，轮廓准备多用 1.603 ms，光栅与混合多用 1.990 ms。
按原始周期求差后舍入。[上一轮标准版](baseline/before_outline.json)的倾斜额外耗时为 4.144 ms。
这组差值包含变换计算和覆盖像素变化，不能全部归因于增加的边数。

## 紧凑布局

[存储与解包](../../Middlewares/FontLab/edge_storage.h)将起点、到终点的有向增量和链表索引
装入三个对齐的 32 位字。保留原来的有向边，终点为起点加增量。

| 字段 | 位数 | 编码与范围 |
| --- | ---: | --- |
| 起点 x、y | 22 + 22 | 窗口或当前分带内的 Q12 坐标，加 128 px 偏置，各为 [−128, 896) px |
| dx、dy | 20 + 20 | 有符号 Q12，各为 [−128, 128) px |
| 下一条边 | 12 | 索引加一，0 为链尾，最多 4,095 条 |

前两个字的低 22 位分别保存 x、y，高 10 位保存对应增量的低 10 位。第三个字从低到高
依次保存 dx 高 10 位、dy 高 10 位和 12 位链接。普通布局在本平台用两个 32 位坐标对、
16 位索引和对齐填充，共 20 B。选择紧凑布局会改变 `fl_edge` 的 ABI，所有使用它的文件
需要一致的 `FL_COMPACT_EDGES` 设置。工程已隔离两套构建目录。

选择位宽时，23 + 23 位起点搭配 19 + 19 位增量的候选布局有 4 条边超界。
最终布局在本次整字扫描的 5,150,694 条边中没有超界，对应 CSV 的 `bad_delta20_edges` 列。
`bad22_edges` 测试的是直接存储四个有符号 22 位端点的另一方案。压力字形横坐标可达
655.81 px，说明该方案的 512 px 上限不足。当前扫描无法覆盖任意字号与离屏位置。
超出表示范围时返回 `FL_CAPACITY`，由上述绘制入口回退。直接调用 `fl_prepare` 的代码
须自行处理该返回值。超范围时不截断坐标。

## 板上取舍

[标准版](baseline/reference.json)和[紧凑版](baseline/compact.json)均在同一块 STM32G474VET6 上运行，
主频 170 MHz，SPI 42.5 MHz，缓存 10,752 B，光栅工作区 1,000 B。FPS 以动画窗口传输完成计数。
两次均通过 8 字自检，CRC 为 `2B531345`，864 次字进与 RGB565 对照全部通过，DMA 错误为零。
[完整优化前后数据](README.md)另列出轮廓准备、光栅混合和内存变化。

| 指标 | 标准 256 | 紧凑 256 |
| --- | ---: | ---: |
| 边池大小 | 5,120 B | 3,072 B |
| 实测 RAM MAX | 119,360 B，91.1% | 117,312 B，89.5% |
| Flash | 476,020 B | 476,348 B |
| 旋转 FPS | 140.27 | 131.63 |
| 密集 FPS | 44.33 | 39.90 |
| 固定 16 帧密集回放，轮廓准备 ms/帧 | 10.553 | 11.168 |
| 固定 16 帧密集回放，光栅混合 ms/帧 | 10.311 | 12.107 |

紧凑布局读写时需要打包与解包，非旋转场景也要付出开销。两种布局的边数相同。
按 64 px、1° 的汉字扫描结果估算，若将紧凑版扩到 320 条，边池需 3,840 B，
整字超过容量的字从 164 个降到 30 个。若用 426 条则需 5,112 B，只剩 1 个字超出容量。
320 和 426 都是容量推算，未实测帧率。当前默认保留 256 条标准记录，偶发复杂字交给自适应分带。

## 研究参考

- [FreeType 灰度光栅器的分带处理](https://github.com/freetype/freetype/blob/master/src/smooth/ftgrays.c#L1761-L1823)
  在覆盖单元池溢出时缩小垂直方向的处理范围并重试。本工程限制的资源是有向边记录，
  可借鉴其在固定内存预算内分带的思路。
- [Eric Lengyel，GPU-Centered Font Rendering Directly from Glyph Outlines，JCGT 2017，第 9 页](https://jcgt.org/published/0006/02/02/paper.pdf#page=9)
  将字形分为水平和垂直带，为每个带关联相交的曲线。若进一步优化，值得试验在字形命令中
  按轮廓块保存包围盒，用于分带重试时跳过无关曲线。需要单独测量 Flash 增量、
  旋转包围盒变换成本和实际跳过率。文中的 GPU 性能不能直接外推到 Cortex-M4。

以上是分带和曲线筛选的参考，12 B 位布局是本工程按样本范围设计的实现。

## 复现

在项目根目录用主机 GCC 和 Python 执行。前两条运行两套常规回归。
扫描会生成 `build/edge-sweep.csv` 和 `build/edge-sweep-glyphs.csv`。
最后一条需要原始压缩包，也可传入已保存的原始 raster.c。

```powershell
make bench-test
make EDGE=compact bench-test
python Tests/FontBench/edge_sweep.py
python Tests/FontBench/compact_diff.py
python Tests/FontBench/raster_diff.py "$HOME/Downloads/FontLab-MCU-0.1.0.zip" --carry 1 --model-smmulr
```

[布局对照](compact_diff.py)逐组比较 RGB565 的 64 位哈希、字进、写入范围及分带统计。
44,142 组一致，另有 5,929 组存储边界组合、3 个可表示的边界图形、6 个超范围图形，
超范围图形共触发 323 行重放，画面哈希与字进一致。[光栅器对照](raster_diff.py)独立比较
优化前后的 A8 和 RGB565 输出，每种格式逐像素比较 54,064,095 个像素。主机用整数模型
覆盖 Cortex-M4 的 SMMULR 舍入分支，真实指令由板上自检覆盖。

离线比较已存档的报告，无需连接板卡。

```powershell
python Tests/FontBench/compare.py Tests/FontBench/baseline/reference.json --base Tests/FontBench/baseline/before_outline.json --same-replay --no-memory-growth
python Tests/FontBench/compare.py Tests/FontBench/baseline/compact.json --base Tests/FontBench/baseline/before_outline_compact.json --same-replay --no-memory-growth
python Tests/FontBench/compare.py Tests/FontBench/baseline/compact.json --base Tests/FontBench/baseline/reference.json --same-replay
```

紧凑版使用 `make EDGE=compact -j8` 编译。若需要上板，运行 `make EDGE=compact flash`
会覆盖应用并复位。采集时用匹配的 ELF，独立保存两版结果。

```powershell
python Tests/FontBench/report.py --elf build_compact/STM32G474VET6_LCD.elf --wait 75 --out build/raster-compact
python Tests/FontBench/compare.py build/raster-compact/report.json --base Tests/FontBench/baseline/compact.json --no-memory-growth
```

用 `make -j8 flash` 可恢复标准版。
