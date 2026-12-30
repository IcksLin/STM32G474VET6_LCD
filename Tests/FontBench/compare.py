"""Compare two complete STM32 FontBench reports. Positive timing gains mean improvement."""
import argparse
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
SAVED = ROOT / "Tests/FontBench/baseline"
LIVE = ROOT / "build/fontbench-report/report.json"


def load(path):
    report = json.loads(path.read_text(encoding="utf-8"))
    h = report["baseline"]
    if (h["status"] != 2 or h["completed_mask"] != 31 or h["self_pass"] != 8
            or h["checked_draws"] != 864 or h["errors"] or h["dma_errors"]
            or h["error"] or len(report["scenes"]) != 5 or len(report["micro"]) != 18):
        raise ValueError(f"{path} is incomplete or contains device errors")
    return report


def compare_memory(a, b):
    print("Memory (bytes)                base        new   delta (new - base)")
    dynamic = min(a["baseline"]["version"], b["baseline"]["version"]) >= 4
    keys = ["static_bytes", "heap_reserved_bytes", "stack_high_bytes",
            "ram_used_bytes", "ram_free_bytes", "flash_used_bytes"]
    if dynamic:
        keys.extend(["boot_stack_bytes", "cache_capacity_bytes"])
    for key in keys:
        old, new = a["baseline"][key], b["baseline"][key]
        print(f"{key:26} {old:7}    {new:7}    {new-old:+7}")
    for key in ("ram_percent", "flash_percent"):
        old, new = a["baseline"][key], b["baseline"][key]
        print(f"{key:26} {old:6.1f}%    {new:6.1f}%    {new-old:+7.1f} pp")
    print("Command cache payload (bytes, included in static RAM)")
    for before, after in zip(a["scenes"], b["scenes"]):
        old, new = before["cache_used_bytes"], after["cache_used_bytes"]
        print(f"{after['name']:26} {old:7}    {new:7}    {new-old:+7}")
    if dynamic:
        print(f"Frame peak edge use (capacity {a['baseline']['pool_capacity']} -> "
              f"{b['baseline']['pool_capacity']} edges)")
        print("scene      base min/mean/max    new min/mean/max     pool mean %     cache %")
        for old, new in zip(a["scenes"], b["scenes"]):
            peaks = [f"{s['pool_min']:3}/{s['pool_mean']:5.1f}/{s['pool_max']:3}" for s in (old, new)]
            print(f"{new['name']:10} {peaks[0]}     {peaks[1]}     "
                  f"{old['pool_mean_percent']:5.1f} -> {new['pool_mean_percent']:5.1f}   "
                  f"{old['cache_percent']:5.1f} -> {new['cache_percent']:5.1f}")


def compare_raster(a, b, require_same_replay):
    print("Raster + RGB565 (us/frame)     base        new       saved")
    for old, new in zip(a["scenes"], b["scenes"]):
        x, y = old["raster_us_per_frame"], new["raster_us_per_frame"]
        print(f"{new['name']:25} {x:9.2f}  {y:9.2f}   {100*(1-y/x):+8.2f}%")
    # Different FPS means different frame timestamps. CPU-only replays
    # isolate the same 16 inputs, even when the panel is the bottleneck.
    if len(a["replays"]) != 5 or len(b["replays"]) != 5:
        raise ValueError("expected five CPU replays per report")
    print("Fixed replays (us/frame)       prepare: base -> new       raster: base -> new"
          "         draw: base -> new")
    gains = []
    for old, new in zip(a["replays"], b["replays"]):
        mismatch = [k for k in ("name", "frames", "glyphs", "segments", "edges") if old[k] != new[k]]
        if mismatch:
            message = f"{new['name']}: replay workload changed ({', '.join(mismatch)})"
            if require_same_replay:
                raise ValueError(message)
            print(message + ", skipped")
            continue
        line = f"{new['name']:24}"
        for stage in ("prepare", "raster", "draw"):
            key = stage + "_us_per_frame"
            x, y = old[key], new[key]
            gain = 100 * (1 - y / x)
            gains.append(gain)
            line += f" {x:7.1f} -> {y:7.1f} {gain:+6.1f}%"
        print(line)
    return gains


def compare_bands(a, b):
    # A single pathological glyph is invisible at p95. Report both code points
    # because the identity of the worst sample can change after an optimization.
    print("px   pool    worst glyph and ms: base -> new        saved    total prepares   replay rows")
    for old, new in zip(a["micro"], b["micro"]):
        if not new["name"].startswith("draw"):
            continue
        gain = 100 * (1 - new["max_cycles"] / old["max_cycles"])
        print(f"{new['ppem']:2}   {new['capacity']:4}    "
              f"U+{old['worst_cp']:04X} {old['max_us']/1000:8.3f} -> "
              f"U+{new['worst_cp']:04X} {new['max_us']/1000:8.3f} {gain:+7.2f}%   "
              f"{old['prepares']:5} -> {new['prepares']:5}   "
              f"{old['stream_rows']:3} -> {new['stream_rows']:3}")
        yield gain


def memory_growth(before, after):
    # Do not let smaller buffers elsewhere conceal a larger raster workspace.
    keys = ("workspace_bytes", "scratch_bytes", "cache_capacity_bytes", "static_bytes",
            "heap_reserved_bytes", "stack_high_bytes", "ram_used_bytes", "flash_used_bytes")
    def sizes(h):
        return {**{k: h[k] for k in keys}, "edge_pool_bytes": h["pool_capacity"] * h["edge_bytes"]}
    old, new = sizes(before), sizes(after)
    return [f"{k} +{v-old[k]} B" for k, v in new.items() if v > old[k]]


def main():
    if sys.platform == "win32" and not sys.stdout.isatty() and hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("current", type=Path, nargs="?", default=LIVE)
    parser.add_argument("--base", type=Path, default=SAVED / "reference.json")
    parser.add_argument("--max-regression", type=float,
                        help="fail on scene FPS loss or microbenchmark p95 increase above this %%")
    parser.add_argument("--check-worst-draw", action="store_true",
                        help="also apply --max-regression to worst draw time per size and pool")
    parser.add_argument("--same-replay", action="store_true",
                        help="require matching fixed replay counts and apply --max-regression "
                             "to replay prepare, raster and draw times too")
    parser.add_argument("--no-memory-growth", action="store_true",
                        help="fail if RAM, peak stack, fixed pools or Flash grow (two v4 reports)")
    args = parser.parse_args()
    a, b = load(args.base), load(args.current)
    versions = {a["baseline"]["version"], b["baseline"]["version"]}
    if versions != {1} and not versions <= {2, 3, 4}:
        parser.error("incompatible report versions")
    if args.no_memory_growth and versions != {4}:
        parser.error("--no-memory-growth requires two v4 reports")
    if args.same_replay and min(versions) < 2:
        parser.error("--same-replay requires v2 or newer reports")
    for key in ("hz", "glyphs", "font_bytes", "scratch_bytes", "side",
                "tolerance", "carry", "self_crc", "spi_hz"):
        if a["baseline"][key] != b["baseline"][key]:
            parser.error(f"configuration mismatch: {key}")
    diffs = []
    print("scene        base FPS    new FPS     change    pack us/frame    p95 ms")
    for old, new in zip(a["scenes"], b["scenes"]):
        if old["name"] != new["name"]:
            parser.error("different scene order")
        gain = 100*(new["fps"]/old["fps"]-1)
        diffs.append(gain)
        print(f"{new['name']:10} {old['fps']:10.2f} {new['fps']:10.2f} {gain:+9.2f}% "
              f" {old['pack_us_per_frame']:5.0f} -> {new['pack_us_per_frame']:5.0f} "
              f"  {old['p95_us']/1000:5.2f} -> {new['p95_us']/1000:5.2f}")
    if min(versions) >= 2:
        try:
            gains = compare_raster(a, b, args.same_replay)
        except ValueError as error:
            parser.error(str(error))
        if args.same_replay:
            diffs.extend(gains)
    print("px   stage       base p95 us   new p95 us    time saved")
    for old, new in zip(a["micro"], b["micro"]):
        if any(old[k] != new[k] for k in ("ppem", "stage", "capacity", "n")):
            parser.error("different microbenchmark setup")
        gain = 100*(1-new["p95_cycles"]/old["p95_cycles"])
        diffs.append(gain)
        print(f"{new['ppem']:2}   {new['name']:10} {old['p95_us']:11.2f} {new['p95_us']:12.2f} {gain:+11.2f}%")
    worst = list(compare_bands(a, b))
    if args.check_worst_draw:
        diffs.extend(worst)
    if min(versions) >= 3:
        compare_memory(a, b)
    elif len(versions) > 1:
        print("Memory comparison requires both reports to be v3 or newer.")
    if args.no_memory_growth:
        increases = memory_growth(a["baseline"], b["baseline"])
        if increases:
            parser.exit(1, "Memory growth: " + ", ".join(increases) + "\n")
    if args.max_regression is not None and min(diffs) < -args.max_regression:
        parser.exit(1, f"Worst regression {-min(diffs):.2f}% exceeds the selected limit.\n")


if __name__ == "__main__":
    main()
