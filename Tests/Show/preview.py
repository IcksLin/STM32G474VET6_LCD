"""Render the board UI and six chapters using the firmware's C sources.

python Tests/Show/preview.py
python Tests/Show/preview.py --movie [--audio path/to/local.wav]

Requires host GCC and Pillow. For video, set FFMPEG or install FFmpeg on PATH.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
EXE = BUILD / ("photon-preview.exe" if os.name == "nt" else "photon-preview")
WIDTH, HEIGHT = 280, 240


def compile_preview(program="preview"):
    BUILD.mkdir(exist_ok=True)
    target = EXE.with_name("photon-" + program + EXE.suffix)
    show = ["show_ui.c", "show_keys.c", "mv_field.c", "mv_mesh.c", "mv_flux.c", "font_data.c"]
    core = ["fontlab_mcu.c", "outline.c", "raster.c", "flc4.c", "serial_draw.c"]
    subprocess.run([
        os.getenv("HOST_CC", "gcc"), "-std=c11", "-Wall", "-Wextra", "-Werror", "-O3",
        "-DSHOW_APP", "-DFL_SIDE=128", "-DFL_CARRY=16", "-ICode/Show", "-ICode/Tarot",
        "-ICode/FontBench", "-IMiddlewares/FontLab", "Tests/Show/" + program + ".c",
        *["Code/Show/" + f for f in show], *["Middlewares/FontLab/" + f for f in core],
        "-lm", "-o", target,
    ], cwd=ROOT, check=True)
    return target


def gallery():
    frames = subprocess.check_output([EXE])
    stride = WIDTH * HEIGHT * 2
    if len(frames) != stride * 9:
        raise RuntimeError(f"Expected nine complete RGB565 frames, got {len(frames)} bytes")
    gap = 8
    sheet = Image.new("RGB", (WIDTH*3 + gap*4, HEIGHT*3 + gap*4), "#04080e")
    for i in range(9):
        raw = frames[i*stride:(i+1)*stride]
        frame = Image.frombytes("RGB", (WIDTH, HEIGHT), raw, "raw", "BGR;16")
        sheet.paste(frame, (gap + i%3*(WIDTH+gap), gap + i//3*(HEIGHT+gap)))
    path = BUILD / "Photon.png"
    sheet.save(path)
    print(path, flush=True)


def movie(audio):
    local = BUILD / "tooling/imageio_ffmpeg/binaries"
    ffmpeg = os.getenv("FFMPEG") or shutil.which("ffmpeg") or next(local.glob("ffmpeg*.exe"), None)
    if not ffmpeg:
        raise SystemExit("Install FFmpeg or set FFMPEG to its executable")
    args = [ffmpeg, "-nostdin", "-hide_banner", "-loglevel", "error", "-y",
            "-f", "rawvideo", "-pix_fmt", "rgb565le", "-video_size", f"{WIDTH}x{HEIGHT}",
            "-framerate", "30", "-i", "pipe:0"]
    if audio:
        args += ["-i", audio, "-map", "0:v:0", "-map", "1:a:0", "-af", "apad",
                 "-c:a", "aac", "-b:a", "192k"]
    else:
        args += ["-an"]
    path = BUILD / "Photon.mp4"
    pending = path.with_suffix(".part.mp4")
    args += ["-t", "48", "-vf", "scale=840:720:flags=neighbor:out_color_matrix=bt709",
             "-colorspace", "bt709", "-pix_fmt", "yuv420p", "-c:v", "libx264",
             "-preset", "fast", "-crf", "14", "-movflags", "+faststart", pending]
    with subprocess.Popen([EXE, "--movie"], stdout=subprocess.PIPE) as render:
        try:
            subprocess.run(args, stdin=render.stdout, check=True)
        finally:
            render.stdout.close()
        if render.wait():
            raise RuntimeError("C frame render failed")
    pending.replace(path)
    print(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="also check input and render guards")
    parser.add_argument("--sweep", action="store_true", help="check every millisecond of all reels")
    parser.add_argument("--movie", action="store_true", help="also export the 48 s, 30 fps MP4")
    parser.add_argument("--audio", type=Path, help="optional local WAV, padded or trimmed to 48 s")
    args = parser.parse_args()
    if args.audio and (not args.movie or not args.audio.is_file() or args.audio.suffix.lower() != ".wav"):
        parser.error("--audio requires --movie and an existing local WAV")
    if args.check or args.sweep:
        subprocess.run([compile_preview("check"), *(["--sweep"] if args.sweep else [])], check=True)
    compile_preview()
    gallery()
    if args.movie:
        movie(args.audio)


if __name__ == "__main__":
    main()
