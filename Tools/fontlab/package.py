"""Export a portable, reproducible FontLab source SDK from the project tree."""
import argparse
import hashlib
import io
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZIP_STORED, ZipFile, ZipInfo

from build_font import ARCHIVE_SHA256, ENCODER_FILES, ENCODER_SHA256


ROOT = Path(__file__).resolve().parents[2]
LIB = ROOT / "Middlewares/FontLab"
FB = ROOT / "Code/FontBench"
VERSION = re.search(r'#define FL_MCU_VERSION "([^"]+)"',
                    (LIB / "fontlab_mcu.h").read_text(encoding="utf-8"))[1]
NAME = "FontLab-MCU-" + VERSION
SOURCES = """
    fontlab_mcu.c fontlab_mcu.h fontlab.h outline.c outline_math.h raster.c edge_storage.h
    flc4.c flc4.h serial_draw.c serial_draw.h serial_row.h serial_meter.h
    blend.c blend.h blend_pixel.h CMakeLists.txt
    embedded/bringup.inc embedded/probe.c embedded/probe.h embedded/charset.txt
    examples/quickstart.c tests/test_transform.c tests/test_mcu.c
""".split()


def digest(data):
    return hashlib.sha256(data).hexdigest()


def put(archive, name, data, method=ZIP_DEFLATED):
    entry = ZipInfo(name)  # fixed timestamp and permissions on Windows and Unix
    entry.create_system = 3
    entry.external_attr = 0o100644 << 16
    archive.writestr(entry, data, compress_type=method)


def encoder(path):
    # Keep the original host verifier isolated from the device build. Include only
    # the pinned sources used by build_font.py and its input, never the whole ZIP.
    buf = io.BytesIO()
    with path.open("rb") as src:
        if hashlib.file_digest(src, "sha256").hexdigest() != ARCHIVE_SHA256:
            raise ValueError("expected the original FontLab-MCU-0.1.0.zip")
        src.seek(0)
        with ZipFile(src) as original, ZipFile(buf, "w") as trimmed:
            for item in sorted(ENCODER_FILES + ["out/full.flv"]):
                name = "FontLab/" + item
                put(trimmed, name, original.read(name), ZIP_STORED)
    return buf.getvalue()


def read(path):
    return path.read_bytes().replace(b"\r\n", b"\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--with-tools", type=Path, metavar="ORIGINAL_ZIP",
                        help="include the offline encoder and full FLV1 source from the original ZIP")
    parser.add_argument("--out", type=Path, default=ROOT / "dist")
    args = parser.parse_args()
    files = {name: read(LIB / name) for name in SOURCES}
    files["README.md"] = read(LIB / "SDK.md")
    for name in ("NotoSans", "NotoSansArabic", "NotoSansDevanagari", "NotoSansKR",
                 "NotoSansSC", "NotoSansThai"):
        notice = f"fonts/{name}-OFL.txt"
        files[notice] = read(LIB / notice)
    for name in ("font_data.c", "font_data.h", "charset.txt"):
        files["assets/" + name] = read(FB / name)
    for name in ("fb_scene.h", "fb_scene.c"):
        files["examples/animation/" + name] = read(FB / name)
    files["tools/build_font.py"] = read(Path(__file__).with_name("build_font.py"))
    if args.with_tools:
        data = encoder(args.with_tools)
        if digest(data) != ENCODER_SHA256:
            raise ValueError("unexpected encoder archive hash: " + digest(data))
        files["tools/encoder-0.1.0.zip"] = data
    files["SHA256SUMS.txt"] = "".join(
        f"{digest(data)}  {name}\n" for name, data in sorted(files.items())).encode("ascii")
    args.out.mkdir(parents=True, exist_ok=True)
    target = args.out / (NAME + ("" if args.with_tools else "-runtime") + ".zip")
    with ZipFile(target, "w") as archive:
        for name, data in sorted(files.items()):
            put(archive, NAME + "/" + name, data)
    checksum = digest(target.read_bytes())
    target.with_suffix(".zip.sha256").write_text(f"{checksum}  {target.name}\n", encoding="ascii")
    print(f"{target} ({len(files)} files, {target.stat().st_size} bytes)\nSHA-256 {checksum}")


if __name__ == "__main__":
    main()
