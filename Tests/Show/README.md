# Photon on the DRG ST-10

The default target runs three applications on one STM32G474VET6. It uses the
existing landscape ST7789 driver, DAPLink and the external IMU660RA. FDCAN2
is deinitialized at startup. There is no motor control or audio output in Photon.

## Controls

| Page | Tap SW2 | Hold SW2 for 600 ms | Optional PA5 |
| --- | --- | --- | --- |
| Home | Next item | Open | Open |
| Graphics MV | Next chapter | Return home | Toggle live FPS |
| IMU Tarot | Draw a card | Return home | Recenter when ready |
| FontLab Test | Next benchmark | Return home | Next benchmark |

SW2 is PD15. Optional active-low extension keys are PA4 (previous), PA6 (next),
PA5 (OK) and PA7 (back). The firmware enables input pull-ups. A long press has
one effect, and releasing the button cannot trigger a second action.
Keep the board still on entering Tarot for the first calibration. Tilt for
parallax and flick to draw. The tested sensor is on PA9 SCL and PA8 SDA
at address 0x69. A missing sensor leaves tap-to-draw usable.

## Build and inspect

Run from the repository root with Arm GCC, GNU Make, OpenOCD and Python.

```powershell
make -j8
make flash
python -B Tests/Show/report.py
```

The flash target checks the device family and Flash size, overwrites the
application, verifies the image and resets the MCU. The report reads live
counters using the matching `build_show` ELF without halting the core.
Only `--keys` writes the four-byte action mailbox. It checks the live ABI
signature and advancing clock before sending input. Starting from the first
home item, these commands play one cycle, check Tarot and FontLab, then
return to the home screen. Allow for the initial IMU configuration delay.

```powershell
python -B Tests/Show/report.py --keys enter --wait 49
python -B Tests/Show/report.py --keys back next enter --wait 4
python -B Tests/Show/report.py --keys next --wait 2
python -B Tests/Show/report.py --keys back next enter --wait 27
python -B Tests/Show/report.py --keys back next
```

`make APP=bench -j8` retains the full 2,102-glyph baseline with boot probes
and replay. `make APP=tarot -j8` builds the standalone motion demo.
`make APP=menu -j8` retains the earlier LVGL application.
Photon runs the same five animated FontLab workloads with English text, the
live dashboard, dirty rectangles, a shared edge pool and a scene cache.
Its 95-glyph FLC4 subset is 9,724 bytes. Rebuild it with the original archive.

```powershell
python -B Tools/fontlab/build_font.py path/to/FontLab-MCU-0.1.0.zip --charset Code/Show/charset.txt --output-dir Code/Show
```

## Rendering

The six 8-second chapters use a 120 BPM visual clock. Elapsed milliseconds
drive camera motion, beat envelopes, geometry, titles and the shutter between
chapters. The clip loops after 48 seconds. The MCU computes every image.
There are no movie frames or soundtrack samples in Flash.

* Perspective draws a moving road, terrain grid and striped sun.
* Rasterizer shades a rotating copper torus knot with a depth buffer.
* UV Mapping twists luminous patterned rings through a tunnel.
* Ray Tracing intersects analytic spheres against a reflective checkerboard.
* Triangles animates a 320-face core with occluded orbital trails.
* Particles moves 1,560 seeds and their trails between a galaxy, heart and knot.

The MCU computes a new 140 × 120 RGB565 frame while the previous frame is
bilinearly expanded and overlaid with 280 × 240 titles. Two eight-line DMA
strips cycle through preparation and transmission. Long inner passes yield
to `mv_pump()` in foreground code. The SPI ISR only signals completion.
Leaving a scene drains pending transfers before another page owns the buffer.

The MV view of `ShowMem` uses 67,200 B for two surfaces, 42,000 B for
renderer scratch and 8,960 B for DMA. Tarot and FontLab reuse the same RAM.
The board's 512 KiB Flash held a 418,384 B image with 105,904 B free.
Measured static RAM was 123,936 B, heap reservation 512 B and observed
stack high-water mark 1,584 B. That leaves 5,040 B relative to 128 KiB.
The 96.2% RAM reading includes the entire fixed arena and recorded stack peak.
It is a watermark and cannot show per-frame changes within reserved arrays.
Observed headroom is specific to this build and test run.

## DAPLink results

The board ran at 170 MHz with SPI1 at 42.5 MHz. Over 9,015 transmitted MV frames
there were zero DMA errors and zero retries. Each chapter's FPS is its count
divided by elapsed DWT time. Rendering excludes time inside the DMA pump.
Pump work includes strip generation and setup. The last column estimates
payload time divided by elapsed time, using 1,075,200 bits per full frame.
The theoretical wire limit is about 39.53 FPS. Timing overlaps across frames.

| Chapter | Frames | FPS | Render ms | Pump ms | SPI payload |
| --- | ---: | ---: | ---: | ---: | ---: |
| Perspective | 1,780 | 36.93 | 11.12 | 4.70 | 93.4% |
| Rasterizer | 1,602 | 33.36 | 23.98 | 4.71 | 84.4% |
| UV Mapping | 1,441 | 35.29 | 16.44 | 4.70 | 89.3% |
| Ray Tracing | 1,362 | 34.05 | 23.94 | 4.70 | 86.1% |
| Triangles | 1,410 | 35.21 | 14.16 | 4.68 | 89.1% |
| Particles | 1,420 | 29.59 | 28.98 | 4.73 | 74.9% |

The same session reached ten mode changes without a DMA error or retry.
Tarot recorded 3,345 IMU samples with zero errors, 99 Hz at the last update
and a successful test draw. The first complete FontLab rotation measured
243.5 / 192.1 / 273.4 / 195.0 / 79.0 FPS for slide, rotate, scale, flow and
dense respectively. These numbers measure changed animation windows.
The standalone Chinese baseline uses different glyphs and workloads.

## Host preview

Use a native GCC and Pillow. Set `FFMPEG` to an FFmpeg executable or put it
on PATH to export H.264. The host links the same C menu and movie renderers.
The video is sampled at fixed 30 FPS for playback, independent of board timings.

```powershell
python -B Tests/Show/preview.py --check
python -B Tests/Show/preview.py --sweep
python -B Tests/Show/preview.py --movie
```

The gallery is `build/Photon.png` and the silent 48-second movie is
`build/Photon.mp4`. To include a local 48-second score in the PC file,
add `--audio path/to/score.wav` to the movie command. The sweep renders
each millisecond twice with distinct initial memory contents, checks frame,
scratch and strip guards, and tests navigation, debounce and HAL tick wrap.
