"""Compare old and current RGB565 serial drawing with both edge layouts.

Run python Tests/FontBench/band_diff.py from a checkout containing e6cacc5,
or pass a saved reference serial_draw.c as the first argument.
Only serial_draw.c is taken from Git. Both callers share the current outline,
raster, FLC4 and font data. HOST_CC selects the native compiler (default gcc).
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
BASE = "e6cacc5a94ce1dcc605cbaafd5d75a4026dc68fd:Middlewares/FontLab/serial_draw.c"


def compare(directory, compact):
    cc = [os.getenv("HOST_CC", "gcc"), "-std=c11", "-O3", "-Wall", "-Wextra",
          "-DFL_SIDE=128", "-DFL_CARRY=16", f"-DFL_COMPACT_EDGES={compact}",
          "-I", FL, "-I", FB]
    exports = ("fl_draw_rgb565", "fl_draw_transformed_rgb565")
    rename = [f"-D{name}=old_{name}" for name in exports]
    subprocess.run([*cc, *rename, "-c", "old.c", "-o", "old.o"], cwd=directory, check=True)
    exe = directory / ("bands.exe" if os.name == "nt" else "bands")
    src = [FL / f"{name}.c" for name in ("serial_draw", "outline", "raster", "flc4")]
    subprocess.run([*cc, Path(__file__).resolve().with_suffix(".c"), "old.o",
                    *src, FB / "font_data.c", "-o", exe], cwd=directory, check=True)
    subprocess.run([exe], cwd=directory, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, nargs="?")
    args = parser.parse_args()
    print(f"Reference {args.reference or BASE}", flush=True)
    source = (args.reference.read_bytes() if args.reference else
              subprocess.check_output(["git", "show", BASE], cwd=ROOT))
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="band-diff-") as tmp:
        directory = Path(tmp)
        (directory / "old.c").write_bytes(source)
        for compact in (0, 1):
            compare(directory, compact)


if __name__ == "__main__":
    main()
