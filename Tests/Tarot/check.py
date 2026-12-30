"""Compile and replay the motion tests and the same rendering code as the board."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
cc = [os.getenv("HOST_CC", "gcc"), "-std=c11", "-O3", "-Wall", "-Wextra", "-Werror",
      "-ICode/Tarot", "-IMiddlewares/Fusion", "-IMiddlewares/FontLab", "-DFL_SIDE=96"]


def check(name, sources, *args):
    target = ROOT / "build" / (name + (".exe" if os.name == "nt" else ""))
    target.parent.mkdir(exist_ok=True)
    subprocess.run([*cc, *sources, "-lm", "-o", target], cwd=ROOT, check=True)
    subprocess.run([target, *args], cwd=ROOT, check=True)


if __name__ == "__main__":
    check("test-motion", ["Code/Tarot/tarot_motion.c", "Middlewares/Fusion/FusionAhrs.c",
                          "Middlewares/Fusion/FusionBias.c", "Tests/Tarot/test_motion.c"])
    core = ["fontlab_mcu.c", "outline.c", "raster.c", "flc4.c", "serial_draw.c"]
    check("test-tarot", ["Code/Tarot/tarot_scene.c", "Code/Tarot/tarot_assets.s",
                          "Tests/Tarot/preview.c", *["Middlewares/FontLab/" + f for f in core]],
          "build/frames.rgb565")
    subprocess.run([sys.executable, "Tests/Tarot/preview.py"], cwd=ROOT, check=True)
