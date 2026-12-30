"""Compare RGB565 hashes, advances and band accounting for 20 B and 12 B layouts.

Run python Tests/FontBench/compact_diff.py from the project root. Both builds
use the same 256-edge pool capacity, 128x80 window, Q15 angles and Q12 pen
as edge_sweep.py. The checks use host arithmetic and do not contact a board.
"""
import csv
from itertools import zip_longest
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
BUILD = ROOT / "build"


def render(directory, compact):
    exe = directory / (f"run{compact}.exe" if os.name == "nt" else f"run{compact}")
    cc = [os.getenv("HOST_CC", "gcc"), "-O3", "-std=c11", "-Wall", "-Wextra",
          "-DFL_SIDE=128", "-DFL_CARRY=16", f"-DFL_COMPACT_EDGES={compact}", "-I", FL, "-I", FB]
    src = [FL / name for name in ("outline.c", "flc4.c", "raster.c", "serial_draw.c")]
    subprocess.run([*cc, Path(__file__).resolve().with_suffix(".c"), FB / "font_data.c",
                    *src, "-o", exe], cwd=directory, check=True)
    path = directory / f"frames{compact}.csv"
    with path.open("wb") as f:
        subprocess.run([exe], stdout=f, cwd=directory, check=True)
    return path


def compare(original, compact):
    count = split = replays = boundary = overflow = fallback_rows = 0
    with original.open(encoding="ascii", newline="") as left, compact.open(encoding="ascii", newline="") as right:
        for a, b in zip_longest(csv.DictReader(left), csv.DictReader(right)):
            if not a or not b:
                raise SystemExit("number of test cases differs")
            kind = a["kind"]
            if kind == "glyph":
                count += 1
                split += int(b["bands"]) > 1
                replays += int(b["replays"])
            else:
                if not int(a["changed"]) or int(a["replays"]):
                    raise SystemExit(f"invalid reference case: {a}")
                if kind.startswith("wide_"):
                    if not int(b["replays"]):
                        raise SystemExit(f"expected per-row fallback for {kind}: {b}")
                    overflow += 1
                    fallback_rows += int(b["replays"])
                else:
                    boundary += 1
            # Out-of-range shapes can use more bands, but their pixels and
            # advance must match. Ordinary glyphs must also match all counters.
            fields = (("kind", "cp", "ppem", "angle", "fnv1a64", "advance", "changed")
                      if kind.startswith("wide_") else a)
            if any(a[key] != b[key] for key in fields):
                raise SystemExit(f"20-byte layout: {a}\n12-byte layout: {b}")
    if not count or not boundary or not overflow:
        raise SystemExit("incomplete comparison")
    print(f"RGB565 and advances match: {count} glyph frames; {split} split, {replays} replay rows")
    print(f"Boundaries: {boundary} representable; {overflow} overflow cases, {fallback_rows} replay rows")


def main():
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="compact-") as tmp:
        compare(render(Path(tmp), 0), render(Path(tmp), 1))


if __name__ == "__main__":
    main()
