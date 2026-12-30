"""Run `python Tests/FontBench/edge_sweep.py` from any directory.

The two CSVs under build/ contain individual glyphs and nearest-rank summaries.
All counts except strip8 and compact-layout projections use the current C engine.
The 128x80 window rotates about (64, 40) with nearest-Q15 trigonometric values.
edges = whole non-horizontal demand, actual_peak = observed bounded pool use.
strip8_peak = max demand in ten fixed strips on the visible 80 rows. Tested for
agreement with the real band filter on every glyph exceeding 256 whole edges.
"""
import csv
from itertools import groupby
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
BUILD = ROOT / "build"


def measure(path):
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="edge-sweep-") as tmp:
        exe = Path(tmp) / ("edges.exe" if os.name == "nt" else "edges")
        cc = [os.getenv("HOST_CC", "gcc"), "-O3", "-std=c11", "-Wall", "-Wextra",
              "-DFL_SIDE=128", "-DFL_CARRY=16", "-DFL_COMPACT_EDGES=0", "-I", FL, "-I", FB]
        sources = [FL / name for name in ("outline.c", "flc4.c", "raster.c", "serial_draw.c")]
        subprocess.run([*cc, Path(__file__).resolve().with_suffix(".c"), FB / "font_data.c",
                        *sources, "-o", exe], cwd=tmp, check=True)
        raw = subprocess.check_output([exe], cwd=tmp)
        path.write_bytes(raw)


def summary(group, rows):
    row = rows[0]
    n = len(rows)
    s = dict(group=group, ppem=row["ppem"], angle=row["angle"], glyphs=n)
    for field in ("edges", "segments", "horizontal", "vertical", "visible",
                  "actual_peak", "strip8_peak"):
        values = sorted(r[field] for r in rows)
        s[field + "_mean"] = round(sum(values)/n, 4)
        for p in (50, 95, 99):
            s[f"{field}_p{p}"] = values[(p*n-1)//100]
        s[field + "_max"] = values[-1]
    s["max_cp"] = max(rows, key=lambda r: r["edges"])["cp"]
    # 320 compact edges fit in 3840 B, 426 fit in the former 5120 B.
    for limit in (128, 192, 256, 320, 426):
        s[f"over_{limit}"] = sum(r["edges"] > limit for r in rows)
    s["adaptive_splits"] = sum(r["bands"] > 1 for r in rows)
    s["adaptive_replay_rows"] = sum(r["stream_rows"] for r in rows)
    s["adaptive_prepares"] = sum(r["prepares"] for r in rows)
    s["strip8_over_256_glyphs"] = sum(r["strip8_over256"] > 0 for r in rows)
    s["strip8_repeated_edges"] = sum(r["strip8_sum"] - r["visible"] for r in rows)
    s["segments_total"] = sum(r["segments"] for r in rows)
    total = s["edges_total"] = sum(r["edges"] for r in rows)
    for field in ("dx16", "dy16", "both16"):
        s[field + "_pct"] = round(100*sum(r[field] for r in rows)/total, 4)

    # Projection only. Each base record has Q12 x,y (int32), dx,dy (int16),
    # next and escape index (uint16). Store two int32 deltas per exception.
    # Space comes from one 5120 B arena with overflow pairs allocated at the end.
    projected = [16*r["edges"] + 8*(r["edges"] - r["both16"]) for r in rows]
    s["model_mean_bytes_per_edge"] = round(sum(projected)/total, 4)
    s["model_over_5120_glyphs"] = sum(b > 5120 for b in projected)
    # Count each non-horizontal edge once if ANY endpoint coordinate is outside
    # the representable range. Exclude whitespace from coordinate extrema.
    for mode in ("bad20", "bad21", "bad22", "strip8_bad20", "strip8_bad21", "strip8_bad22",
                 "bad_delta19", "bad_delta20"):
        bad = [r[mode] for r in rows]
        s[f"{mode}_glyphs"] = sum(b > 0 for b in bad)
        s[f"{mode}_edges"] = sum(bad)
    for axis in ("x", "y"):
        for name, op in (("min", min), ("max", max)):
            field = f"{axis}_{name}"
            s[field + "_px"] = op(r[field + "_q12"] for r in rows if r["edges"]) / 4096
    return s


def aggregate(path):
    with path.open(encoding="ascii", newline="") as f:
        for _, group in groupby(csv.DictReader(f), lambda row: (row["ppem"], row["angle"])):
            rows = [{k: v if k in ("cp", "angle") else int(v) for k, v in row.items()}
                    for row in group]
            han = [r for r in rows if 0x4e00 <= int(r["cp"][2:], 16) <= 0x9fff]
            stress = [r for r in rows if r["cp"] == "U+FDFD"]
            yield summary("all", rows)
            yield summary("no_stress", [r for r in rows if r["cp"] != "U+FDFD"])
            if han:
                yield summary("han", han)
            if stress:
                yield summary("U+FDFD", stress)


def main():
    BUILD.mkdir(exist_ok=True)
    detail = BUILD / "edge-sweep-glyphs.csv"
    output = BUILD / "edge-sweep.csv"
    measure(detail)
    stats = list(aggregate(detail))
    with output.open("w", encoding="ascii", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(stats[0]))
        writer.writeheader()
        writer.writerows(stats)
    print(f"{stats[0]['glyphs']} glyphs, 128x80, adaptive pool=256, modeled strip=8")
    print(" Han px angle    seg    edge  p50 p95 p99 max    >128 >192 >256   both16  strip95 max")
    for r in stats:
        if r["group"] == "han":
            print("{glyphs:4} {ppem:2} {angle:>5} {segments_mean:7.2f} {edges_mean:7.2f}"
                  " {edges_p50:4}{edges_p95:4}{edges_p99:4}{edges_max:4}"
                  " {over_128:6}{over_192:5}{over_256:5} {both16_pct:8.2f}%"
                  " {strip8_peak_p95:7} {strip8_peak_max:3}".format(**r))
    print(output)
    print(detail)


if __name__ == "__main__":
    main()
