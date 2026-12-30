"""Build and run the RGB565, transform, FLC4 and dirty-rectangle checks on a PC."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FL = ROOT / "Middlewares" / "FontLab"
FB = ROOT / "Code" / "FontBench"
BUILD = ROOT / "build"
REFERENCE = ROOT / "Tests/FontBench/baseline/reference.json"


def dashboard_samples():
    """Use the board's saved 5 s measurements on the host-rendered strip."""
    data = json.loads(REFERENCE.read_text(encoding="utf-8"))
    h = data["baseline"]
    rows = []
    for scene in data["scenes"]:
        hz, n = h["hz"], scene["frames"]
        ticks = scene["elapsed_cycles"]
        fields = ((n*hz*10 + ticks//2)//ticks, scene["draw_cycles"]*100000//(hz*n),
                  scene["dma_cycles"]*100000//(hz*n), scene["p95_us"]//10,
                  round(h["ram_percent"]*10), round(scene["cache_percent"]*10),
                  round(scene["pool_mean_percent"]*10))
        rows.append(" ".join(map(str, fields)))
    return ("\n".join(rows) + "\n").encode("ascii")


def preview(source):
    try:
        from PIL import Image, ImageDraw
    except ImportError:
        print("Host tests passed. Install Pillow to also generate the preview.")
        return
    with Image.open(source) as raw:
        w, h = raw.width, raw.height // 5
        gap = 12
        sheet = Image.new("RGB", ((w + gap) * 5 + gap, h + 54), "#152633")
        draw = ImageDraw.Draw(sheet)
        draw.text((gap, 14), "FONTLAB    /    280 x 240    /    HOST PREVIEW", fill="#e6eff7")
        draw.text((sheet.width - gap, 14), "Board measurements  /  5 s per scene  /  reference.json",
                  fill="#aed0e6", anchor="ra")
        for i in range(5):
            sheet.paste(raw.crop((0, i*h, w, (i+1)*h)), (gap + (w + gap)*i, 42))
        path = BUILD / "fontbench-preview.png"
        sheet.save(path)
        print(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compact", action="store_true", help="test 12-byte Q12 edge storage")
    args = parser.parse_args()
    BUILD.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="fb-host-") as tmp:
        directory = Path(tmp)
        cc = [os.getenv("HOST_CC", "gcc"), "-std=c11", "-O3", "-Wall", "-Wextra",
              "-DFL_SIDE=128", "-DFL_CARRY=16", "-I", FL, "-I", FL / "embedded", "-I", FB]
        if args.compact:
            cc.append("-DFL_COMPACT_EDGES=1")
        src = [FL / name for name in ("outline.c", "raster.c", "flc4.c", "serial_draw.c", "blend.c")]
        subprocess.run([*cc, "-c", *src], cwd=directory, check=True)
        objects = [directory / f"{name.stem}.o" for name in src]
        exe = directory / ("run.exe" if os.name == "nt" else "run")
        subprocess.run([*cc, FL / "tests/test_transform.c", FL / "embedded/probe.c",
                        *objects, "-o", exe], cwd=directory, check=True)
        subprocess.run([exe], check=True)
        subprocess.run([*cc, ROOT / "Tests/FontBench/host_check.c", FB / "font_data.c",
                        FB / "fb_scene.c", *objects, "-o", exe], cwd=directory, check=True)
        ppm = directory / "screens.ppm"
        subprocess.run([exe, ppm], input=dashboard_samples(), check=True)
        if not args.compact:
            preview(ppm)


if __name__ == "__main__":
    main()
