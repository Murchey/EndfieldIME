#!/usr/bin/env python3
"""Generate the EndfieldIME brand icon set.

Source art: resource/endfield-industries.svg (the Endfield Industries lockup,
black paths on a transparent 512x512 canvas). Every ICO is composed here:
a plate, the #161616 ink keyline, and the complete source lockup at every
size, so the brand identity is the same from the 16 px tray icon to the
256 px shell icon. Brand icons (weasel / zh / installer) use the dark
#161616 plate with the complete lockup in white and a white keyline. State
icons (en / full / half / reload) use a white plate with the ink lockup in
the upper-left and a large black corner mark in the lower-right: a square
whose side is half the canvas (1/4 of the area) with a white A / 全 / 半 /
reload arrow.

Sizes written into every icon: 16 20 24 32 40 48 64 128 256.
128/256 are PNG-compressed entries, the rest are 32-bit DIB entries (the
same layout the previous resource/*.ico files used).

Outputs (overwritten):
  resource/weasel.ico   dark brand plate, complete source lockup in white
  resource/zh.ico       same art as weasel.ico (Chinese mode = brand state)
  resource/en.ico       white plate, A corner mark (1/4 canvas)
  resource/full.ico     white plate, 全 corner mark (1/4 canvas)
  resource/half.ico     white plate, 半 corner mark (1/4 canvas)
  resource/reload.ico   white plate, reload arrow corner mark (1/4 canvas)
  WeaselSetup/WeaselSetup.ico  dark brand plate (installer)

Preview sheets are written to dist/brand-icons/ and are not product assets.

Rasterizer: resvg via Node (@resvg/resvg-js), driven by
scripts/brand-icons-render.cjs. Install the module where the script can see
it, for example:
  npm install --no-save --prefix dist/iconwork @resvg/resvg-js@2.6.2
or set RESVG_JS_DIR to a directory containing node_modules/@resvg/resvg-js.
Pillow is used for ICO packing and previews.

Usage:
  python scripts/generate-brand-icons.py            # write resource/*.ico
  python scripts/generate-brand-icons.py --out dist/brand-icons/tmp
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import math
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
RESOURCE_DIR = ROOT / "resource"
SETUP_ICON = ROOT / "WeaselSetup" / "WeaselSetup.ico"
PREVIEW_DIR = ROOT / "dist" / "brand-icons"
FONT_FILE = ROOT / "WeaselDeployer" / "res" / "Saira.ttf"

WHITE = "#FFFFFF"
INK = "#161616"
SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)

# Bounding box of the complete source lockup inside the 512x512 viewBox.
FULL_VB = "0 30 512 453"

# State mark: the black corner square covers 1/4 of the canvas, i.e. its
# side is half of the icon side. It is flush with the bottom-right corner.
STATE_MARK_SIDE = 0.5

# State glyphs. A/F/H are drawn as vectors (no font dependency); 全/半 are
# Chinese full-width / half-width markers and come from Microsoft YaHei.
STATE_GLYPHS = {
    "en": "A",
    "full": "全",
    "half": "半",
    "reload": "reload",
}
VECTOR_GLYPHS = {
    "A": '<path d="M2 98 L43 2 H57 L98 98 H77 L50 38 L23 98 Z" />'
         '<rect x="27" y="61" width="46" height="16" />',
    "F": '<path d="M2 2 H72 V20 H24 V40 H62 V58 H24 V98 H2 Z" />',
    "H": '<path d="M2 2 H24 V38 H60 V2 H82 V98 H60 V58 H24 V98 H2 Z" />',
}
CJK_FONT = "Microsoft YaHei"


def load_source() -> str:
    if not SVG_PATH.is_file():
        sys.exit(f"missing source SVG: {SVG_PATH}")
    raw = SVG_PATH.read_text(encoding="utf-8")
    start = raw.find('<g id="svg-def-game-logo">')
    end = raw.find("</g>", start)
    if start < 0 or end < 0:
        sys.exit("source SVG has no <g id=\"svg-def-game-logo\"> group")
    return raw[start + len('<g id="svg-def-game-logo">'):end]


def art_svg(size: int, frame: int, usable: float = 1.0, anchor: str = "center",
            fill: str = INK, pad_ratio: float = 0.02) -> str:
    vb = FULL_VB
    vx, vy, vw, vh = (float(v) for v in vb.split())
    # 2% breathing room from the keyline for brand icons. State icons pass a
    # smaller usable area and a top-left anchor so the corner mark never
    # covers the upper emblem or the ENDFIELD wordmark.
    pad = size * pad_ratio
    avail_w = (size - 2 * frame - 2 * pad) * usable
    avail_h = (size - 2 * frame - 2 * pad) * usable
    scale = min(avail_w / vw, avail_h / vh)
    w, h = vw * scale, vh * scale
    if anchor == "topleft":
        x, y = frame + pad, frame + pad
    else:
        x, y = (size - w) / 2, (size - h) / 2
    return (
        f'<svg x="{x:.3f}" y="{y:.3f}" width="{w:.3f}" height="{h:.3f}" '
        f'viewBox="{vb}" preserveAspectRatio="xMidYMid meet">'
        f'<g fill="{fill}">{ART}</g></svg>'
    )


def vector_glyph(glyph: str, box: float, x: float, y: float, fill: str) -> str:
    scale = box / 100.0
    return (
        f'<g transform="translate({x:.3f} {y:.3f}) scale({scale:.5f})" fill="{fill}">'
        f'{VECTOR_GLYPHS[glyph]}</g>'
    )


def reload_glyph(cx: float, cy: float, box: float, color: str) -> str:
    """Clockwise circular arrow, gap at the upper right."""
    r = box * 0.295
    stroke = box * 0.145
    a0 = math.radians(-55.0)
    a1 = math.radians(215.0)
    x0, y0 = cx + r * math.cos(a0), cy + r * math.sin(a0)
    x1, y1 = cx + r * math.cos(a1), cy + r * math.sin(a1)
    tx, ty = -math.sin(a1), math.cos(a1)  # clockwise tangent at a1
    nx, ny = math.cos(a1), math.sin(a1)
    hl, hw = box * 0.20, box * 0.38
    tip = (x1 + tx * hl * 0.85, y1 + ty * hl * 0.85)
    b1 = (x1 - tx * hl * 0.15 + nx * hw * 0.5, y1 - ty * hl * 0.15 + ny * hw * 0.5)
    b2 = (x1 - tx * hl * 0.15 - nx * hw * 0.5, y1 - ty * hl * 0.15 - ny * hw * 0.5)
    return (
        f'<path d="M {x0:.3f} {y0:.3f} A {r:.3f} {r:.3f} 0 1 1 {x1:.3f} {y1:.3f}" '
        f'fill="none" stroke="{color}" stroke-width="{stroke:.3f}"/>'
        f'<path d="M {b1[0]:.3f} {b1[1]:.3f} L {tip[0]:.3f} {tip[1]:.3f} '
        f'L {b2[0]:.3f} {b2[1]:.3f} Z" fill="{color}"/>'
    )


def cjk_text(glyph: str, box: float, cx: float, cy: float, fill: str) -> str:
    return (
        f'<text x="{cx:.3f}" y="{cy:.3f}" text-anchor="middle" '
        f'dominant-baseline="central" font-family="{CJK_FONT}" font-weight="bold" '
        f'font-size="{box:.3f}" fill="{fill}">{glyph}</text>'
    )


def state_glyph(glyph: str, plate: float, cx: float, cy: float, fill: str) -> str:
    """Draw a state glyph inside a corner plate of the given pixel size."""
    if glyph == "reload":
        return reload_glyph(cx, cy, plate * 0.74, fill)
    if glyph in VECTOR_GLYPHS:
        box = plate * 0.62
        return vector_glyph(glyph, box, cx - box / 2, cy - box / 2, fill)
    # CJK glyphs occupy less than their em square; oversize them so 全/半
    # stay legible at 24-64 px.
    return cjk_text(glyph, plate * 0.86, cx, cy, fill)


def tile_svg(size: int, kind: str, glyph: str | None) -> str:
    frame = max(1, round(size * 0.034))
    is_state = kind == "state"
    plate = size * STATE_MARK_SIDE
    if is_state:
        background, keyline, art_fill = WHITE, INK, INK
    else:
        background, keyline, art_fill = INK, WHITE, WHITE
    parts = [f'<rect width="{size}" height="{size}" fill="{background}"/>']

    # The complete lockup is used at every size, exactly as in the source.
    if is_state:
        # Keep the upper emblem and the ENDFIELD wordmark clear of the mark:
        # the lockup sits top-left at 75% and the state mark owns the
        # bottom-right quarter of the canvas.
        parts.append(art_svg(size, frame, usable=0.75, anchor="topleft"))
        x, y = size - plate, size - plate
        parts.append(f'<rect x="{x:.3f}" y="{y:.3f}" width="{plate:.3f}" height="{plate:.3f}" fill="{INK}"/>')
        parts.append(state_glyph(glyph, plate, x + plate / 2, y + plate / 2, WHITE))
    else:
        parts.append(art_svg(size, frame, fill=art_fill, pad_ratio=0.03))

    parts.append(
        f'<rect x="{frame / 2}" y="{frame / 2}" width="{size - frame}" height="{size - frame}" '
        f'fill="none" stroke="{keyline}" stroke-width="{frame}"/>'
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
        # Force decode of every frame.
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


def previews(rendered: dict[str, dict[int, Image.Image]], out_dir: Path) -> None:
    out_dir.mkdir(parents=True, exist_ok=True)
    names = ["weasel", "en", "full", "half", "reload"]
    display = 84
    cell_w, cell_h = 104, 118
    sheet = Image.new("RGB", (120 + len(SIZES) * cell_w, 18 + len(names) * cell_h), (238, 238, 236))
    draw = ImageDraw.Draw(sheet)
    small = font("", 14)
    bold = font("", 15, True)
    for col, size in enumerate(SIZES):
        draw.text((120 + col * cell_w + cell_w // 2 - 14, 2), f"{size}px", font=bold, fill=(20, 20, 20))
    for row, name in enumerate(names):
        y0 = 18 + row * cell_h
        draw.text((10, y0 + cell_h // 2 - 8), name, font=bold, fill=(20, 20, 20))
        for col, size in enumerate(SIZES):
            im = rendered[name][size]
            shown = im.resize((display, display), Image.LANCZOS)
            x = 120 + col * cell_w + (cell_w - display) // 2
            y = y0 + (cell_h - display) // 2
            draw.rectangle([x, y, x + display - 1, y + display - 1], fill=(228, 228, 226))
            sheet.paste(shown, (x, y), shown)
    sheet.save(out_dir / "family.png")

    # 1:1 taskbar strips: a row of 24 px tray icons (the usual 150% DPI
    # size) plus an 8x zoom so 16 px decisions are inspectable.
    for bg_name, bg in (("dark", (32, 32, 32)), ("light", (244, 244, 242))):
        strip = Image.new("RGB", (24 + len(names) * 136, 232), bg)
        for row, name in enumerate(names):
            native = rendered[name][24]
            zoom = rendered[name][16].resize((128, 128), Image.NEAREST)
            strip.paste(native, (20 + row * 136 + 24, 18), native)
            strip.paste(zoom, (20 + row * 136, 70), zoom)
        strip.save(out_dir / f"taskbar-{bg_name}.png")

    # Large sizes 1:1.
    large = Image.new("RGB", (24 + 3 * 290, 24 + len(names) * 290), (238, 238, 236))
    d = ImageDraw.Draw(large)
    for col, size in enumerate((64, 128, 256)):
        d.text((24 + col * 290 + 8, 4), f"{size}px", font=bold, fill=(20, 20, 20))
        for row, name in enumerate(names):
            large.paste(rendered[name][size], (24 + col * 290 + 8, 22 + row * 290), rendered[name][size])
    large.save(out_dir / "large.png")

    # Dark/light 256 side by side.
    for bg_name, bg in (("dark", (32, 32, 32)), ("light", (244, 244, 242))):
        duo = Image.new("RGB", (len(names) * 272 + 16, 280), bg)
        for i, name in enumerate(names):
            duo.paste(rendered[name][256], (8 + i * 272, 12), rendered[name][256])
        duo.save(out_dir / f"large-{bg_name}.png")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=None,
                        help="write ICOs to this directory instead of resource/ and WeaselSetup/")
    parser.add_argument("--skip-setup", action="store_true", help="do not write WeaselSetup/WeaselSetup.ico")
    args = parser.parse_args()

    global ART
    ART = load_source()

    icons = {
        "weasel": ("base", None),
        "zh": ("base", None),
        "en": ("state", STATE_GLYPHS["en"]),
        "full": ("state", STATE_GLYPHS["full"]),
        "half": ("state", STATE_GLYPHS["half"]),
        "reload": ("state", STATE_GLYPHS["reload"]),
    }

    build = Path(tempfile.mkdtemp(prefix="endfield-icons-"))
    try:
        manifest = {
            "icons": [
                {"name": f"{name}_{size}", "size": size,
                 "svg": tile_svg(size, kind, glyph),
                 "fontFiles": [str(FONT_FILE)] if FONT_FILE.is_file() else []}
                for name, (kind, glyph) in icons.items()
                for size in SIZES
            ]
        }
        render_tiles(manifest, build)

        rendered: dict[str, dict[int, Image.Image]] = {}
        pngs: dict[str, dict[int, bytes]] = {}
        for name in icons:
            rendered[name] = {}
            pngs[name] = {}
            for size in SIZES:
                blob = (build / f"{name}_{size}.png").read_bytes()
                im = Image.open(io.BytesIO(blob)).convert("RGBA")
                if im.size != (size, size):
                    sys.exit(f"{name}_{size}: renderer produced {im.size}")
                if im.getextrema()[3] != (255, 255):
                    sys.exit(f"{name}_{size}: plate must be fully opaque")
                rendered[name][size] = im
                pngs[name][size] = blob

        previews(rendered, PREVIEW_DIR)

        out_root = args.out
        written = []
        for name in icons:
            dest = (out_root / f"{name}.ico") if out_root else (RESOURCE_DIR / f"{name}.ico")
            pack_ico(pngs[name], dest)
            verify_ico(dest)
            written.append(dest)
        if not args.skip_setup and out_root is None:
            pack_ico(pngs["weasel"], SETUP_ICON)
            verify_ico(SETUP_ICON)
            written.append(SETUP_ICON)

        print("sizes:", " ".join(str(s) for s in SIZES))
        for path in written:
            digest = hashlib.sha256(path.read_bytes()).hexdigest()[:16]
            shown = path.relative_to(ROOT) if path.is_relative_to(ROOT) else path
        print(f"  {shown}  {path.stat().st_size:>7} bytes  sha256:{digest}")
        print("previews:", PREVIEW_DIR.relative_to(ROOT))
        return 0
    finally:
        shutil.rmtree(build, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
