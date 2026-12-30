"""Compare prepared edges and row replay against the committed FontBench baseline.

    python Tests/FontBench/outline_diff.py
    python Tests/FontBench/outline_diff.py path/to/reference/outline.c

Only outline.c comes from the reference. Both versions use the working tree's
headers, edge layout, FLC4 extractor and font subset. No board is required.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
BASE = "317857484979f1d0a36252d4d0a790790db0b96a:Middlewares/FontLab/outline.c"


def compare(directory, compact):
    cc = [os.getenv("HOST_CC", "gcc"), "-std=c11", "-O3", "-Wall", "-Wextra",
          "-DFL_SIDE=128", "-DFL_CARRY=16", f"-DFL_COMPACT_EDGES={compact}",
          "-I", FL, "-I", FB]
    exports = ("fl_open", "fl_prepare", "fl_prepare_rotated", "fl_prepare_window",
               "fl_prepare_band", "fl_walk_row")
    rename = [f"-D{name}=before_{name}" for name in exports]
    subprocess.run([*cc, *rename, "-c", "before.c", "-o", "before.o"],
                   cwd=directory, check=True)
    exe = directory / ("outline.exe" if os.name == "nt" else "outline")
    subprocess.run([*cc, Path(__file__).resolve().with_suffix(".c"), "before.o",
                    FL / "outline.c", FL / "flc4.c", FB / "font_data.c", "-o", exe],
                   cwd=directory, check=True)
    subprocess.run([exe], cwd=directory, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, nargs="?")
    args = parser.parse_args()
    print(f"Reference: {args.reference or BASE}", flush=True)
    source = (args.reference.read_bytes() if args.reference else
              subprocess.check_output(["git", "show", BASE], cwd=ROOT))
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="outline-diff-") as tmp:
        directory = Path(tmp)
        (directory / "before.c").write_bytes(source)
        for compact in (0, 1):
            compare(directory, compact)


if __name__ == "__main__":
    main()
