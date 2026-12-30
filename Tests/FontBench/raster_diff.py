"""Compare both raster outputs against FontLab-MCU 0.1.0, without a board.

    python Tests/FontBench/raster_diff.py [path/to/FontLab-MCU-0.1.0.zip]
    python Tests/FontBench/raster_diff.py build/raster-before/raster.c --carry 1
    python Tests/FontBench/raster_diff.py --model-smmulr

Only the pinned C scan conversion code is taken from the reference. All inputs,
including the FLC4 subset and the edge generator, come from the current project.
"""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile


ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
BUILD = ROOT / "build"
SCAN_SHA256 = "64d96b1d913ad793725e68aa99f8ab7458f0cc96bca767d74036c108d8cee101"


def reference(path):
    if path is None:
        path = BUILD / "raster-before/raster.c"
        if not path.is_file():
            path = Path.home() / "Downloads/FontLab-MCU-0.1.0.zip"
    if not path.is_file():
        raise SystemExit("Pass the path to FontLab-MCU-0.1.0.zip or the baseline raster.c")
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as z:
            code = z.read("FontLab/raster.c")
    else:
        code = path.read_bytes()
    # The first struct starts the single-row replay adapter. It acquired a rotation
    # argument in the MCU port. Neither public raster entry point calls that adapter.
    scan = code.replace(b"\r", b"").split(b"typedef struct", 1)[0].rstrip()
    if hashlib.sha256(scan).hexdigest() != SCAN_SHA256:
        raise SystemExit(f"Expected the unmodified 0.1.0 raster baseline in {path}")
    print(f"Baseline: {path}", flush=True)
    return scan + b"\n"


def model_smmulr(directory):
    """Use the integer semantics of the ARM-only instruction on a PC."""
    code = (FL / "raster.c").read_text(encoding="utf-8")
    guard = "#if defined(__ARM_FEATURE_DSP) && defined(__GNUC__) && defined(__arm__)"
    asm = '__asm__("smmulr %0, %1, %2" : "=r"(alpha) : "r"(area), "r"(32640));'
    if code.count(guard) != 1 or code.count(asm) != 1:
        raise SystemExit("The ARM opacity implementation changed. Review the SMMULR model.")
    # Only the temporary file is modified. Keep sign handling and saturation in
    # the actual candidate; replace just the ARM instruction and its guard.
    code = code.replace(guard, "#if 1").replace(
        asm, "alpha = (uint32_t)(((int64_t)(int32_t)area * 32640 + (INT64_C(1)<<31)) >> 32);")
    path = directory / "smmulr.c"
    path.write_text(code, encoding="utf-8")
    print("SMMULR integer model, host only", flush=True)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, nargs="?")
    parser.add_argument("--carry", type=int, default=16, help="FL_CARRY, default 16")
    parser.add_argument("--model-smmulr", action="store_true",
                        help="exercise the ARM opacity branch using a C model of SMMULR")
    args = parser.parse_args()
    if not 1 <= args.carry <= 32:
        parser.error("choose a carry capacity between 1 and 32 to exercise spills")
    scan = reference(args.reference)
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="raster-diff-") as tmp:
        directory = Path(tmp)
        (directory / "before.c").write_bytes(scan)
        cc = [os.getenv("HOST_CC", "gcc"), "-std=c11", "-O3", "-Wall", "-Wextra",
              "-DFL_SIDE=128", f"-DFL_CARRY={args.carry}", "-DFL_INSTRUMENT", "-I", FL, "-I", FB]
        subprocess.run([*cc, "-Dfl_raster=before_a8", "-Dfl_raster_rgb565=before_rgb",
                        "-Dfl_count=before_count", "-c", "before.c", "-o", "before.o"],
                       cwd=directory, check=True)
        exe = directory / ("raster.exe" if os.name == "nt" else "raster")
        candidate = model_smmulr(directory) if args.model_smmulr else FL / "raster.c"
        subprocess.run([*cc, ROOT / "Tests/FontBench/raster_diff.c", "before.o",
                        FB / "font_data.c", FL / "outline.c", FL / "flc4.c", candidate,
                        FL / "serial_draw.c", "-o", exe], cwd=directory, check=True)
        subprocess.run([exe], cwd=directory, check=True)


if __name__ == "__main__":
    main()
