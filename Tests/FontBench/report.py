"""Read the live FontBench counters over DAPLink/SWD, or decode a saved snapshot."""

import argparse
import csv
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
STAGES = ("extract", "prepare", "raster", "draw128", "draw256", "draw512")
SCENES = ("slide", "rotate", "scale", "flow", "dense")
REPLAYS = ("scale_uncached", "scale_cached", "dense_uncached", "dense_cached", "dense_cached_upright")
PPEM = (16, 32, 64)
SAMPLES = 96
ALL_SCENES = (1 << len(SCENES)) - 1
SCREEN = 280 * 240

# Code/FontBench/fb_bench.h, SWD ABI v4. Also accept saved v1-v3 snapshots.
HEADER = """magic version size hz status error error_cp errors font_bytes glyphs
    scratch_bytes workspace_bytes edge_bytes side carry tolerance self_pass self_split
    self_crc open_cycles checked_draws wire_frames wire8_cycles wire4_cycles spi_hz
    frames scene fps10 dma_errors stack_high_bytes completed_mask""".split()
MICRO = """ppem stage capacity n p50_cycles p95_cycles max_cycles worst_cp
    split stream_rows prepares peak_edges""".split()
SCENE_V1 = """scene frames elapsed_cycles draw_cycles pack_cycles dma_cycles wait_cycles
    pixels windows glyphs split stream_rows prepares p50_us p95_us max_us hud_cycles""".split()
PROFILE = "extract_cycles prepare_cycles raster_cycles extracts edges segments".split()
SCENE = SCENE_V1 + PROFILE
REPLAY = "scene frames glyphs draw_cycles".split() + PROFILE
MEMORY = "ram_bytes static_bytes heap_reserved_bytes flash_bytes flash_used_bytes".split()
CAPACITIES = "boot_stack_bytes cache_capacity_bytes pool_capacity".split()
POOL = "pool_min pool_max pool_sum".split()
SIZE_V1 = 4 * (len(HEADER) + len(PPEM)*len(STAGES)*len(MICRO) + len(SCENES)*len(SCENE_V1))
SIZE_V2 = SIZE_V1 + 4 * (len(SCENES)*len(PROFILE) + len(REPLAYS)*len(REPLAY))
SIZE_V3 = SIZE_V2 + 4 * (len(MEMORY) + len(SCENES))
SIZE = SIZE_V3 + 4 * (len(CAPACITIES) + len(SCENES)*len(POOL))


def run(cmd, cwd=None):
    result = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, errors="replace", timeout=15)
    if result.returncode:
        raise ValueError(f"{cmd[0]} failed:\n{result.stdout.strip()}")
    return result.stdout


def locate(elf):
    output = run(["arm-none-eabi-nm", "-S", "--defined-only", elf])
    match = re.search(r"^([\da-fA-F]+)\s+([\da-fA-F]+)\s+\w\s+g_fontbench\s*$", output, re.M)
    if not match:
        raise ValueError("missing g_fontbench; build and flash the FontBench application first")
    address, size = (int(value, 16) for value in match.groups())
    if size != SIZE or not 0x20000000 <= address <= 0x20020000 - SIZE:
        raise ValueError(f"unexpected g_fontbench address or size: 0x{address:08x}, {size} B")
    return address


def snapshot(address, speed):
    # An AP-only target avoids the debug settings changed by a normal CPU attach.
    # Relative filenames also avoid Tcl escaping issues in Windows TEMP paths.
    BUILD.mkdir(exist_ok=True)  # A compact-only build creates build_compact/ instead.
    with TemporaryDirectory(dir=BUILD) as temp:
        cmd = ["openocd", "-f", "interface/cmsis-dap.cfg"]
        for command in (
            "transport select swd", f"adapter speed {speed}",
            "swd newdap board cpu -expected-id 0x2ba01477",
            "dap create board.dap -chain-position board.cpu",
            "target create board.mem mem_ap -dap board.dap -ap-num 0",
            "gdb_port disabled", "tcl_port disabled", "telnet_port disabled", "init",
            f"dump_image a.bin 0x{address:08x} {SIZE}",
            f"dump_image b.bin 0x{address:08x} {SIZE}", "shutdown",
        ):
            cmd.extend(["-c", command])
        run(cmd, cwd=temp)
        a, b = ((Path(temp) / name).read_bytes() for name in ("a.bin", "b.bin"))
    # Frames, scene, live FPS, error counters and stack watermark can change while
    # reading. Require identical boot measurements, committed mask and all rows.
    if a[:25*4] == b[:25*4] and a[30*4:] == b[30*4:]:
        return b
    return None


def profile(row, hz):
    frames = row["frames"]
    # Subtract raw cycles before rounding the individual means.
    row["other_cycles"] = row["draw_cycles"] - sum(row[k] for k in PROFILE[:3])
    for key in ("draw", "extract", "prepare", "raster", "other"):
        row[key+"_us_per_frame"] = round(row[key+"_cycles"] * 1e6 / hz / frames, 3)
    for key in ("glyphs", "extracts", "edges", "segments"):
        row[key+"_per_frame"] = round(row[key] / frames, 3)


def usage_percent(used, total):
    # Match fb_ram_permille's integer rounding and saturation on the LCD.
    return min(1000, (used * 1000 + total // 2) // total) / 10


def decode(raw):
    version = {SIZE_V1: 1, SIZE_V2: 2, SIZE_V3: 3, SIZE: 4}.get(len(raw))
    if not version or struct.unpack_from("<3I", raw) != (0x46424E31, version, len(raw)):
        raise ValueError("wrong report magic/version/size; check firmware, ELF and boot status")
    words = iter(struct.unpack(f"<{len(raw)//4}I", raw))

    def fields(keys):
        return {key: next(words) for key in keys}

    h = fields(HEADER)
    if h["error"] >= 1 << 31:
        h["error"] -= 1 << 32
    hz = h["hz"]
    if not hz or h["status"] not in (1, 2, 3) or h["completed_mask"] & ~ALL_SCENES:
        raise ValueError("invalid report header")
    h["open_ms"] = round(h["open_cycles"] * 1000 / hz, 4)
    h["live_fps"] = h["fps10"] / 10
    h["spi_fullscreen_ceiling_fps"] = round(h["spi_hz"] / (SCREEN * 16), 3)
    for div in (8, 4):
        cycles = h[f"wire{div}_cycles"]
        h[f"wire{div}_hz"] = hz // div
        h[f"wire{div}_fps"] = round(h["wire_frames"] * hz / cycles, 3) if cycles else None

    micro, scenes = [], []
    for px in PPEM:
        for stage, name in enumerate(STAGES):
            m = fields(MICRO)
            if h["status"] != 2 and not m["n"]:
                continue
            if (m["ppem"], m["stage"], m["n"]) != (px, stage, SAMPLES):
                raise ValueError(f"invalid microbenchmark record for {px}px {name}")
            m["name"] = name
            for stat in ("p50", "p95", "max"):
                m[stat+"_us"] = round(m[stat+"_cycles"] * 1e6 / hz, 3)
            micro.append(m)
    for index, name in enumerate(SCENES):
        s = fields(SCENE if version >= 2 else SCENE_V1)
        if not h["completed_mask"] & (1 << index):
            continue
        frames, elapsed = s["frames"], s["elapsed_cycles"]
        if s["scene"] != index or not frames or not elapsed:
            raise ValueError(f"invalid completed scene record for {name}")
        s["name"] = name
        s["fps"] = round(frames * hz / elapsed, 3)
        s["elapsed_ms"] = round(elapsed * 1000 / hz, 3)
        for key in ("draw", "pack", "dma", "wait", "hud"):
            s[key+"_us_per_frame"] = round(s[key+"_cycles"] * 1e6 / hz / frames, 3)
            s[key+"_percent"] = round(s[key+"_cycles"] * 100 / elapsed, 3)
        for key in ("pixels", "windows", "glyphs"):
            s[key+"_per_frame"] = round(s[key] / frames, 3)
        if version >= 2:
            profile(s, hz)
        scenes.append(s)
    replays = []
    if version >= 2:
        for name in REPLAYS:
            row = fields(REPLAY)
            if not row["frames"]:
                continue
            row["name"] = name
            profile(row, hz)
            replays.append(row)
    if version >= 3:
        h.update(fields(MEMORY))
        if not h["ram_bytes"] or not h["flash_bytes"]:
            raise ValueError("invalid RAM or Flash capacity")
        h["ram_used_bytes"] = h["static_bytes"] + h["heap_reserved_bytes"] + h["stack_high_bytes"]
        h["ram_free_bytes"] = max(0, h["ram_bytes"] - h["ram_used_bytes"])
        h["ram_percent"] = usage_percent(h["ram_used_bytes"], h["ram_bytes"])
        h["flash_percent"] = usage_percent(h["flash_used_bytes"], h["flash_bytes"])
        # A partial report can contain non-contiguous scene IDs. The command
        # cache is part of static RAM and must not be added to ram_used_bytes.
        caches = [next(words) for _ in SCENES]
        for s in scenes:
            s["cache_used_bytes"] = caches[s["scene"]]
    if version >= 4:
        h.update(fields(CAPACITIES))
        if not h["pool_capacity"] or not h["cache_capacity_bytes"]:
            raise ValueError("invalid edge pool or cache capacity")
        pools = [fields(POOL) for _ in SCENES]
        for s in scenes:
            s.update(pools[s["scene"]])
            frames = s["frames"]
            if not (s["pool_min"] * frames <= s["pool_sum"] <= s["pool_max"] * frames
                    and s["pool_max"] <= h["pool_capacity"]
                    and s["cache_used_bytes"] <= h["cache_capacity_bytes"]):
                raise ValueError(f"invalid memory counters for {s['name']}")
            s["cache_percent"] = usage_percent(s["cache_used_bytes"], h["cache_capacity_bytes"])
            s["pool_mean"] = round(s["pool_sum"] / frames, 3)
            s["pool_mean_percent"] = usage_percent(s["pool_sum"], frames * h["pool_capacity"])
    return {"baseline": h, "micro": micro, "scenes": scenes, "replays": replays}


def summary(report):
    h = report["baseline"]
    lines = [
        f"FontBench v{h['version']}   status={h['status']}   core={h['hz']} Hz   SPI={h['spi_hz']} Hz",
        f"FLC4 {h['glyphs']} glyphs / {h['font_bytes']} B   open {h['open_ms']} ms   "
        f"scratch {h['scratch_bytes']} B   workspace {h['workspace_bytes']} B   stack watermark {h['stack_high_bytes']} B",
        f"Self-test {h['self_pass']}/8 CRC={h['self_crc']:08X}   RGB565 {h['checked_draws']}/864   "
        f"errors={h['errors']} DMA={h['dma_errors']} code={h['error']} cp=U+{h['error_cp']:04X}",
        f"Full screen FPS   {h['wire8_hz']/1e6:g} MHz {h['wire8_fps']}   "
        f"{h['wire4_hz']/1e6:g} MHz {h['wire4_fps']}   "
        f"payload-only ceiling at current SPI {h['spi_fullscreen_ceiling_fps']}",
        f"Live {h['live_fps']} FPS   frames={h['frames']}   completed={len(report['scenes'])}/{len(SCENES)}",
        "", "px   stage      n     p50_us    p95_us     max_us    worst   split  replay",
    ]
    if h["version"] >= 3:
        lines[2:2] = [
            f"RAM {h['ram_used_bytes']}/{h['ram_bytes']} B ({h['ram_percent']:.1f}%)   "
            f"static {h['static_bytes']} + heap reserve {h['heap_reserved_bytes']} + "
            f"stack peak {h['stack_high_bytes']} B   free {h['ram_free_bytes']} B",
            f"Flash {h['flash_used_bytes']}/{h['flash_bytes']} B ({h['flash_percent']:.1f}%)",
        ]
    for m in report["micro"]:
        lines.append(f"{m['ppem']:2}   {m['name']:<8} {m['n']:3} {m['p50_us']:10.2f} {m['p95_us']:9.2f} "
                     f"{m['max_us']:10.2f}  U+{m['worst_cp']:04X} {m['split']:7} {m['stream_rows']:7}")
    lines += ["", "scene   frames     FPS   p50_us   p95_us   max_us   draw_us  pack_us   dma_us  wait_us"]
    for s in report["scenes"]:
        lines.append(f"{s['name']:<7} {s['frames']:6} {s['fps']:7.2f} {s['p50_us']:8} {s['p95_us']:8} "
                     f"{s['max_us']:8} {s['draw_us_per_frame']:9.1f} {s['pack_us_per_frame']:8.1f} "
                     f"{s['dma_us_per_frame']:8.1f} {s['wait_us_per_frame']:8.1f}")
    lines.append("Scene FPS includes HUD time. DMA and CPU times overlap. FPS counts application updates.")
    if h["version"] >= 4:
        lines += [
            "", f"启动栈峰值 / Boot stack peak {h['boot_stack_bytes']} B   "
            f"cache capacity {h['cache_capacity_bytes']} B   pool capacity {h['pool_capacity']} edges",
            "缓存为场景结束时的有效字节，边池按每帧峰值统计。两者已计入静态 RAM。",
            "scene      cache B   cache %    pool min / mean / max    mean %    draw %    DMA %    wait %",
        ]
        for s in report["scenes"]:
            lines.append(f"{s['name']:<8} {s['cache_used_bytes']:9} {s['cache_percent']:8.1f} "
                         f" {s['pool_min']:9} / {s['pool_mean']:6.1f} / {s['pool_max']:3}"
                         f" {s['pool_mean_percent']:9.1f} {s['draw_percent']:9.2f}"
                         f" {s['dma_percent']:8.2f} {s['wait_percent']:9.3f}")
        lines.append("时间占比按场景总时长计算，各阶段可重叠。Time shares overlap and need not sum to 100%.")
    elif h["version"] >= 3:
        lines.append("Command cache payload (B, included in static RAM)   " +
                     "   ".join(f"{s['name']} {s['cache_used_bytes']}" for s in report["scenes"]))
    if h["version"] >= 2:
        for key, label in (("scenes", "实时动画 / Live"), ("replays", "无 DMA 重放 / CPU replay")):
            lines += ["", label + "   每帧平均耗时 / us per frame   计数 / counts per frame",
                      "name                     frames     draw  extract  prepare   raster    other   glyphs extracts    edges segments"]
            for row in report[key]:
                times = "".join(f"{row[k+'_us_per_frame']:9.2f}" for k in ("draw", "extract", "prepare", "raster", "other"))
                counts = "".join(f"{row[k+'_per_frame']:9.2f}" for k in ("glyphs", "extracts", "edges", "segments"))
                lines.append(f"{row['name']:<24} {row['frames']:5}{times}{counts}")
        lines.append("解包 extract / 轮廓准备 prepare / 光栅混合 raster / 其他绘制开销 other")
    return "\n".join(lines)


def read_live(args):
    address = locate(args.elf)
    deadline = time.monotonic() + args.wait
    retries = 0
    while True:
        raw = snapshot(address, args.speed)
        if raw is None or (raw == bytes(SIZE) and time.monotonic() < deadline):
            retries += 1
            if time.monotonic() >= deadline and retries >= 3:
                raise ValueError("unstable measurement; retry after the startup tests")
            time.sleep(0.1)
            continue
        h = decode(raw)["baseline"]
        if h["completed_mask"] == ALL_SCENES or h["status"] == 3 or time.monotonic() >= deadline:
            return raw
        time.sleep(min(1, max(0, deadline - time.monotonic())))


def main():
    if sys.platform == "win32" and not sys.stdout.isatty() and hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", type=Path, help="offline snapshot.bin, no probe or ELF needed")
    parser.add_argument("--elf", type=Path, default=BUILD / "STM32G474VET6_LCD.elf")
    parser.add_argument("--out", type=Path, default=BUILD / "fontbench-report")
    parser.add_argument("--speed", type=int, default=1000, help="SWD kHz")
    parser.add_argument("--wait", type=float, default=0, help="seconds to wait for all five scenes")
    args = parser.parse_args()
    if args.speed <= 0 or not 0 <= args.wait < float("inf"):
        parser.error("--speed must be positive and --wait must be finite and nonnegative")
    try:
        raw = args.input.read_bytes() if args.input else read_live(args)
        report = decode(raw)
        text = summary(report)
        print(text)
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / "snapshot.bin").write_bytes(raw)
        (args.out / "summary.txt").write_text(text + "\n", encoding="utf-8")
        (args.out / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        version = report["baseline"]["version"]
        scene_fields = SCENE if version >= 2 else SCENE_V1
        if version >= 3:
            scene_fields = scene_fields + ["cache_used_bytes"]
        if version >= 4:
            scene_fields += POOL + ["cache_percent", "pool_mean", "pool_mean_percent",
                                    "draw_percent", "pack_percent", "dma_percent", "wait_percent", "hud_percent"]
        for name, keys in (("baseline", HEADER), ("micro", MICRO), ("scenes", scene_fields), ("replays", REPLAY)):
            rows = [report[name]] if name == "baseline" else report[name]
            with (args.out / f"{name}.csv").open("w", newline="", encoding="utf-8") as f:
                writer = csv.DictWriter(f, fieldnames=list(rows[0]) if rows else keys)
                writer.writeheader()
                writer.writerows(rows)
    except (ValueError, OSError, subprocess.TimeoutExpired) as exc:
        parser.error(str(exc))
    h = report["baseline"]
    if h["status"] == 3 or h["error"] or h["errors"] or h["dma_errors"]:
        parser.exit(1, "Device reported an error. See report.json.\n")
    if h["status"] != 2 or h["self_pass"] != 8 or h["checked_draws"] != 864:
        parser.exit(1, "Startup tests incomplete.\n")
    if args.wait and h["completed_mask"] != ALL_SCENES:
        parser.exit(1, "Partial report saved. Not all scene windows completed.\n")


if __name__ == "__main__":
    main()
