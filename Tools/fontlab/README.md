# FontBench 字库

## 导出独立 SDK

使用 Python 3.11 或更高版本在仓库根目录运行。两种包均可直接编译和绘制。

```powershell
python -B Tools/fontlab/package.py
python -B Tools/fontlab/package.py --with-tools "$HOME/Downloads/FontLab-MCU-0.1.0.zip"
```

第一条生成 `dist/FontLab-MCU-0.2.0-runtime.zip`，第二条生成包含离线压缩器的
`dist/FontLab-MCU-0.2.0.zip`。每个归档均有 SHA-256 校验文件和包内文件清单。
导出只使用明确列出的文件，排除 HAL、板卡工程、编译产物和调试记录。
离线压缩器从校验过的原始压缩包中选取全量 FLV1、Python 编码器和主机验证源码。
压缩工具使用的原始代码保持在单独的归档内，避免与目标机运行库混编。
解压后按 [SDK 使用说明](../../Middlewares/FontLab/SDK.md) 运行 CMake 和 CTest。

## 重新生成项目字库

固件直接链接 `Code/FontBench/font_data.c`，正常构建无需 Python、字体包或外部存储。
重新生成时需要 Python 3.11 及以上版本、主机 GCC 和原始 FontLab-MCU 0.1.0 压缩包。
在工程根目录执行

```powershell
python -B Tools/fontlab/build_font.py "$HOME/Downloads/FontLab-MCU-0.1.0.zip"
```

脚本校验原始 ZIP 的 SHA-256，在临时目录中用主机编译器构建两个验证工具。
它按 `Code/FontBench/charset.txt` 筛选 `out/full.flv` 的字形记录，依次生成
FLC1、FLC2、FLC3 和启用笔画残差的 FLC4。生成 C 文件前，先逐字节还原到
FLV1，再检查 16、32、64 px 的字进、边和 A8，并以 256 条边的边池与参考
RGB565 像素对比。可用 `--output-flc4 subset.flc4` 额外保存主机实验用的二进制文件。

## 字符集与资源预算

字表为 UTF-8，回车和换行忽略，首行开头的 ASCII 空格是有效字符。
2000 个汉字由 GB2312 一级汉字中的 1993 个高频字和演示用的“啼宙帧昃猿玄矢”组成。
最初选字时采用本机 chardet 4.0.0 的 `gb2312freq.py` 中由 hz6763 得到的频序，
将 GB2312 一级字按频序升序排列，选取前 1993 个，再按 Unicode 码点排序存档。
重建字库只需存档的字符表。另有 95 个可打印 ASCII 字符、6 个中文标点和用于测试
极端复杂轮廓的 U+FDFD。合计 2102 个码点。

默认子集的 FLC4 占 424309 B，单字解包峰值 2811 B。字库预算默认 415 KiB，
更换字表后还需重新编译并检查完整固件的 Flash 和 RAM 占用。可用
`--charset PATH` 指定替代字表，保留动画及测试所用字符。使用 `--output-dir PATH`
将生成的 C 和头文件放到独立目录，避免改写当前工程字库。

## 字体许可

轮廓来自压缩包内 Noto 字体的字重 400 静态子集。生成的 FontBench 字库经过筛选、
轮廓转换和重新压缩，适用 SIL Open Font License 1.1。分发时请保留
[原始版权及许可文本](../../Middlewares/FontLab/fonts/)。
