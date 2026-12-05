#!/usr/bin/env python3
"""Generate the EndfieldIME brand application and installer icon.

Source art: resource/endfield-industries.svg (the Endfield Industries lockup,
black paths on a transparent 512x512 canvas). The brand icon is composed here
as a #161616 plate, the complete source lockup in white, and a white keyline.
The same complete lockup is used at every size, so the brand identity does not
change between the 16 px taskbar icon and the 256 px shell icon.

Sizes written into the icon: 16 20 24 32 40 48 64 128 256.
128/256 are PNG-compressed entries; the rest are 32-bit DIB entries.

Brand outputs (the only files this script writes):
  resource/weasel.ico          application / TSF profile / notification area
  WeaselSetup/WeaselSetup.ico  installer executable (IDR_WEASELSETUP)

The original English / Chinese / full-width / half-width / reload state icons
(resource/en.ico, zh.ico, full.ico, half.ico, reload.ico) are NOT generated
here. They are restored legacy assets used by the language bar and the
candidate inline status, and this script must never overwrite them.

Preview sheets are written to dist/brand-icons/ and are not product assets.

Rasterizer: resvg via Node (@resvg/resvg-js), driven by
scripts/brand-icons-render.cjs. Install the module where the script can see
it, for example:
  npm install --no-save --prefix dist/iconwork @resvg/resvg-js@2.6.2
or set RESVG_JS_DIR to a directory containing node_modules/@resvg/resvg-js.
Pillow is used for ICO packing and previews.

Usage:
  python scripts/generate-brand-icons.py            # write brand icons only
  python scripts/generate-brand-icons.py --out dist/brand-icons/tmp
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:  # pragma: no cover
    sys.exit("Pillow is required: python -m pip install pillow")

ROOT = Path(__file__).resolve().parents[1]
SVG_PATH = ROOT / "resource" / "endfield-industries.svg"
RESOURCE_ICON = ROOT / "resource" / "weasel.ico"
SETUP_ICON = ROOT / "WeaselSetup" / "WeaselSetup.ico"
PREVIEW_DIR = ROOT / "dist" / "brand-icons"

WHITE = "#FFFFFF"
INK = "#161616"
SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)

# Bounding box of the complete source lockup inside the 512x512 viewBox.
FULL_VB = "0 30 512 453"


def load_source() -> str:
    if not SVG_PATH.is_file():
        sys.exit(f"missing source SVG: {SVG_PATH}")
    raw = SVG_PATH.read_text(encoding="utf-8")
    start = raw.find('<g id="svg-def-game-logo">')
    end = raw.find("</g>", start)
    if start < 0 or end < 0:
        sys.exit('source SVG has no <g id="svg-def-game-logo"> group')
    return raw[start + len('<g id="svg-def-game-logo">'):end]


def art_svg(size: int, frame: int, fill: str = WHITE,
            pad_ratio: float = 0.03) -> str:
    vb = FULL_VB
    vx, vy, vw, vh = (float(v) for v in vb.split())
    pad = size * pad_ratio
    avail_w = size - 2 * frame - 2 * pad
    avail_h = size - 2 * frame - 2 * pad
    scale = min(avail_w / vw, avail_h / vh)
    w, h = vw * scale, vh * scale
    x, y = (size - w) / 2, (size - h) / 2
    return (
        f'<svg x="{x:.3f}" y="{y:.3f}" width="{w:.3f}" height="{h:.3f}" '
        f'viewBox="{vb}" preserveAspectRatio="xMidYMid meet">'
        f'<g fill="{fill}">{ART}</g></svg>'
    )


def tile_svg(size: int) -> str:
    frame = max(1, round(size * 0.034))
    parts = [f'<rect width="{size}" height="{size}" fill="{INK}"/>']
    # Full source lockup, white on the #161616 plate.
    parts.append(art_svg(size, frame, fill=WHITE))
    parts.append(
        f'<rect x="{frame / 2}" y="{frame / 2}" width="{size - frame}" height="{size - frame}" '
        f'fill="none" stroke="{WHITE}" stroke-width="{frame}"/>'
    )
    return (
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{size}" height="{size}" '
        f'viewBox="0 0 {size} {size}">' + "".join(parts) + "</svg>"
    )


def find_node() -> str:
    node = os.environ.get("NODE") or shutil.which("node")
    if not node:
        sys.exit("Node.js is required to run resvg (scripts/brand-icons-render.cjs)")
    return node


def node_paths() -> str:
    dirs = [
        os.environ.get("RESVG_JS_DIR"),
        str(PREVIEW_DIR.parent / "iconwork" / "node_modules"),
        str(ROOT / "scripts" / "node_modules"),
        str(ROOT / "node_modules"),
    ]
    old = os.environ.get("NODE_PATH")
    if old:
        dirs.append(old)
    return os.pathsep.join(d for d in dirs if d)


def render_tiles(manifest: dict, out_dir: Path) -> None:
    manifest_path = out_dir / "manifest.json"
    manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
    env = dict(os.environ)
    env["NODE_PATH"] = node_paths()
    cmd = [find_node(), str(ROOT / "scripts" / "brand-icons-render.cjs"),
           str(manifest_path), str(out_dir)]
    proc = subprocess.run(cmd, env=env, text=True, capture_output=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        sys.exit("resvg rendering failed")


def dib_bytes(im: Image.Image) -> bytes:
    w, h = im.size
    rgba = im.tobytes()
    header = struct.pack("<IiiHHIIiiII", 40, w, h * 2, 1, 32, 0, w * h * 4, 0, 0, 0, 0)
    rows = []
    for y in range(h - 1, -1, -1):
        src = rgba[y * w * 4:(y + 1) * w * 4]
        row = bytearray(w * 4)
        row[0::4] = src[2::4]
        row[1::4] = src[1::4]
        row[2::4] = src[0::4]
        row[3::4] = src[3::4]
        rows.append(bytes(row))
    mask_row = ((w + 31) // 32) * 4
    mask = bytearray()
    for y in range(h - 1, -1, -1):
        bits = bytearray(mask_row)
        for x in range(w):
            if rgba[(y * w + x) * 4 + 3] == 0:
                bits[x >> 3] |= 0x80 >> (x & 7)
        mask += bits
    return header + b"".join(rows) + bytes(mask)


def pack_ico(pngs: dict[int, bytes], dest: Path) -> None:
    entries = []
    for size in SIZES:
        blob = pngs[size]
        if size >= 128:
            data = blob
        else:
            data = dib_bytes(Image.open(io.BytesIO(blob)).convert("RGBA"))
        entries.append((size, data))

    header = struct.pack("<HHH", 0, 1, len(entries))
    offset = 6 + 16 * len(entries)
    directory = bytearray()
    payload = bytearray()
    for size, data in entries:
        directory += struct.pack(
            "<BBBBHHII", 0 if size >= 256 else size, 0 if size >= 256 else size,
            0, 0, 1, 32, len(data), offset
        )
        payload += data
        offset += len(data)
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".tmp")
    tmp.write_bytes(header + bytes(directory) + bytes(payload))
    tmp.replace(dest)


def verify_ico(path: Path) -> list[int]:
    with Image.open(path) as im:
        sizes = sorted(im.info.get("sizes", []))
        got = [s[0] for s in sizes]
        if got != list(SIZES):
            sys.exit(f"{path.name}: expected sizes {SIZES}, got {got}")
        for size in sizes:
            im.size = size
            im.load()
    return got


def font(name: str, size: int, bold: bool = False) -> ImageFont.FreeTypeFont:
    for candidate in (
        f"C:/Windows/Fonts/{'segoeuib' if bold else 'segoeui'}.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans%s.ttf" % ("-Bold" if bold else ""),
    ):
        try:
            return ImageFont.truetype(candidate, size)
        except OSError:
            continue
    return ImageFont.load_default()


def previews(rendered: dict[int, Image.Image], out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    display = 84
    cell_w, cell_h = 104, 112
    sheet = Image.new("RGB", (24 + len(SIZES) * cell_w, 18 + cell_h), (238, 238, 236))
    draw = ImageDraw.Draw(sheet)
    bold = font("", 15, True)
    for col, size in enumerate(SIZES):
        draw.text((24 + col * cell_w + cell_w // 2 - 14, 2), f"{size}px",
                  font=bold, fill=(20, 20, 20))
    y0 = 18
    draw.text((10, y0 + cell_h // 2 - 8), "weasel", font=bold, fill=(20, 20, 20))
    for col, size in enumerate(SIZES):
        im = rendered[size]
        shown = im.resize((display, display), Image.LANCZOS)
        x = 24 + col * cell_w + (cell_w - display) // 2
        y = y0 + (cell_h - display) // 2
        draw.rectangle([x, y, x + display - 1, y + display - 1], fill=(228, 228, 226))
        sheet.paste(shown, (x, y), shown)
    sheet.save(out_dir / "brand.png")

    # 1:1 and zoomed 16 px views on both taskbar backgrounds.
    for bg_name, bg in (("dark", (32, 32, 32)), ("light", (244, 244, 242))):
        strip = Image.new("RGB", (24 + 2 * 136, 232), bg)
        native = rendered[24]
        zoom = rendered[16].resize((128, 128), Image.NEAREST)
        strip.paste(native, (20 + 24, 18), native)
        strip.paste(zoom, (20, 70), zoom)
        strip.save(out_dir / f"taskbar-{bg_name}.png")

    large = Image.new("RGB", (3 * 290 + 24, 290 + 24), (238, 238, 236))
    d = ImageDraw.Draw(large)
    for col, size in enumerate((64, 128, 256)):
        d.text((24 + col * 290 + 8, 4), f"{size}px", font=bold, fill=(20, 20, 20))
        large.paste(rendered[size], (24 + col * 290 + 8, 22), rendered[size])
    large.save(out_dir / "large.png")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=None,
                        help="write weasel.ico to this directory instead of resource/ and WeaselSetup/")
    parser.add_argument("--skip-setup", action="store_true",
                        help="do not write WeaselSetup/WeaselSetup.ico")
    args = parser.parse_args()

    global ART
    ART = load_source()

    build = Path(tempfile.mkdtemp(prefix="endfield-icons-"))
    try:
        manifest = {
            "icons": [
                {"name": f"weasel_{size}", "size": size,
                 "svg": tile_svg(size), "fontFiles": []}
                for size in SIZES
            ]
        }
        render_tiles(manifest, build)

        rendered: dict[int, Image.Image] = {}
        pngs: dict[int, bytes] = {}
        for size in SIZES:
            blob = (build / f"weasel_{size}.png").read_bytes()
            im = Image.open(io.BytesIO(blob)).convert("RGBA")
            if im.size != (size, size):
                sys.exit(f"weasel_{size}: renderer produced {im.size}")
            if im.getextrema()[3] != (255, 255):
                sys.exit(f"weasel_{size}: plate must be fully opaque")
            rendered[size] = im
            pngs[size] = blob

        previews(rendered, PREVIEW_DIR)

        out_root = args.out
        if out_root is not None:
            dest = out_root / "weasel.ico"
            pack_ico(pngs, dest)
            verify_ico(dest)
            written = [dest]
        else:
            written = []
            pack_ico(pngs, RESOURCE_ICON)
            verify_ico(RESOURCE_ICON)
            written.append(RESOURCE_ICON)
            if not args.skip_setup:
                pack_ico(pngs, SETUP_ICON)
                verify_ico(SETUP_ICON)
                written.append(SETUP_ICON)

        print("sizes:", " ".join(str(s) for s in SIZES))
        for path in written:
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
            try:
                shown = path.relative_to(ROOT)
            except ValueError:
                shown = path
            print(f"  {shown}  {path.stat().st_size:>7} bytes  sha256:{digest}")
        print("previews:", PREVIEW_DIR.relative_to(ROOT))
        print("state icons untouched: resource/en.ico zh.ico full.ico half.ico reload.ico")
        return 0
    finally:
        shutil.rmtree(build, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
