# Motion tarot on the DRG ST-10

The optional `tarot` target uses the existing landscape ST7789 driver at 280 × 240
and a separate IMU660RA on PA9/PA8. The build does not start the menu, CAN motion
control or bench profiling. The default [Photon menu](../Show/README.md) also
includes this scene. In Photon, holding SW2 returns to the menu.

```sh
make APP=tarot -j8
make APP=tarot flash
python Tests/Tarot/report.py
```

The flash target verifies the device family and Flash size, replaces the application
via DAPLink and resets the board. The report uses the matching ELF and reads the
running target over SWD without resetting it. To return to FontBench use
`make APP=bench flash`. All three applications have independent output directories.

## Controls

- Hold still briefly at startup. The back turns over to reveal **The Moon**.
- Tilt the sensor to move the three planes, stars and reflected light. Travel saturates
  near 25 degrees relative to the neutral pose. The module should move with the display.
- A quick wrist turn draws another of eight cards. The detector looks for a sustained
  angular speed above 210 degrees per second at the start and at least 14 degrees of
  net rotation. Let the movement settle between draws. A flip takes 1.08 seconds.
- Short press SW2 (PD15, active low) to draw. Hold it for 0.8 s to centre the view.
- The only status messages are `HOLD STILL` and `NO IMU`. If disconnected, the
  button remains available and the firmware retries the IMU periodically.

## Hardware and implementation

The tested I2C connection uses 3.3 V, GND, PA9 for SCL and PA8 for SDA. The device
responded at 7-bit address 0x69 with CHIP_ID 0x24. CSB must select I2C. Open-drain
GPIO probes both supported addresses and both assignments of these two pins.
Only a matching device is configured. The application enables both channels at
100 Hz with ranges of ±4 g and ±1000 degrees per second.

- [IMU660RA module](https://www.seekfree.com.cn/产品资料/传感器/姿态传感器/imu660ra六轴模块/)
  uses the [BMI270](https://www.bosch-sensortec.com/media/boschsensortec/downloads/datasheets/bst-bmi270-ds000.PDF).
  The 8192-byte initialization payload and BSD notice in
  [bmi270_config.inc](../../Code/Tarot/bmi270_config.inc) come from
  [Bosch's standard SensorAPI](https://github.com/boschsensortec/BMI270_SensorAPI/blob/master/bmi270.c).
- [Fusion](../../Middlewares/Fusion) is the AHRS, bias, convention and math subset from
  [colorcard/26NUEDC-H](https://github.com/colorcard/26NUEDC-H/tree/master/firmware/libraries/fusion).
  FusionAhrs.c Git blob `7acce1cb28b672cf74b333129f2cf6c062c3860b`.
  The included [MIT license](../../Middlewares/Fusion/LICENSE.md) is from that directory.
  [Motion processing](../../Code/Tarot/tarot_motion.c) uses the six-axis no-magnetometer
  path, relative quaternions, stationary bias estimation and a debounced angular gesture.
  It does not infer an absolute compass heading. Sensor X and Y are the assumed screen
  axes. If mounting differs, remap both the accelerometer and gyro axes together.
- [Rendering](../../Code/Tarot/tarot_scene.c) uses a 144 × 216 RGB565 texture in RAM
  for the moving central card. The other two planes sample the indexed deck in Flash.
  Projected vertices, perspective UV interpolation and illumination share a single pose
  per frame. Two 280 × 16 RGB565 strips overlap rendering with SPI DMA. No full screen
  framebuffer or heap is needed. Completed full-frame transfers are counted for FPS.
- [FontLab](../../Middlewares/FontLab/SDK.md) renders only the English status text.
  The FLC4 subset is derived from the original Noto outlines. Retain the
  [font notices](../../Middlewares/FontLab/fonts/) with distribution.

## Reproduce

Run `python Tests/Tarot/check.py` from the project root with GCC and Pillow.
It tests the motion library and native rendering, including a 32-bit clock rollover,
side-on frames, extreme poses, strip guards and full-frame equivalence. The output
files `build/tarot.png` and `build/tarot.gif` are generated from the same RGB565
renderer as the firmware. The GIF uses scripted poses at 25 FPS for preview.

The compiled assets are included. Rebuilding artwork is optional. The vector drawing
script uses a local Georgia Bold font for captions, or pass a compatible serif font via
`--font`. No desktop font file is included. From the repository root in PowerShell:

```powershell
python Tests/Tarot/art.py
python -B Tools/fontlab/build_font.py "$HOME/Downloads/FontLab-MCU-0.1.0.zip" --charset Code/Tarot/charset.txt --output-dir build/tarot-titles --output-flc4 Code/Tarot/titles.flc4
make APP=tarot -j8
```
