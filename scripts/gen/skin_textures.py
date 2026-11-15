# skin_textures.py – make the SmartPanel skin images assets/skins/<id>/800x480.png (photo skins from the CC0 photo
# textures kept next to them in assets/skins/<id>/source.jpg, carbon procedurally), and render the preview sheet.
# Usage: python3 scripts/gen/skin_textures.py [import <id> <file> | preview [<out.png> [<old_carbon.jpg>]]]
# Exit codes: 0 done, 1 unknown arguments (prints the usage) or an error.
"""
skin_textures.py – SmartPanel skin images from CC0 photo textures (ambientCG) and the procedural carbon weave.

Usage:
    python3 scripts/gen/skin_textures.py                      # all skins: 800x480.png (photo skins from source.jpg)
    python3 scripts/gen/skin_textures.py import <id> <file>   # store a downloaded colour map as source.jpg
    python3 scripts/gen/skin_textures.py preview [<out.png> [<old_carbon.jpg>]]
                                                              # preview sheet (default build/skins-preview.png) from
                                                              # assets/gen/skin_*.jpg; an old carbon JPEG is shown
                                                              # next to the new one

Carbon (0.3.27) is the only generated skin (operator 2026-10-15): a fine 2/2 twill drawn at 4x resolution and
box-filtered down (no aliasing), see make_carbon().

Pipeline per photo skin (deterministic, numpy + Pillow): the seamless source texture is scaled (Lanczos) so that its
structure has the size wanted on the 800 x 480 screen and wrapped/cropped to 800 x 480 (a texture larger than the
screen is only cropped, so no repetition is visible); large-scale brightness blotches are partly flattened, colour
is desaturated, the tone is set to a target mean and contrast so white and black text and icons stay readable, a
soft vignette and an optional diagonal light gradient (sheen) are applied, and the result is dithered (fixed-seed
triangular noise of +-1 LSB) to 8 bits so smooth areas show no banding. The images are produced once
and committed; scripts/gen/smartpanel_skins.py then converts them to assets/gen/skin_<id>.jpg and the build only
packs those (scripts/build/build_assets.py).

Licence of the photo sources: CC0 1.0 (assets/skins/<id>/LICENSE-CC0.txt); carbon has no third-party source
(assets/skins/carbon/ORIGIN.txt).
"""

import os
import re
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

_BASE = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
_SKINS_DIR = os.path.join(_BASE, "assets", "skins")
_GEN_DIR = os.path.join(_BASE, "assets", "gen")
_ICONS_H = os.path.join(_BASE, "lib", "smartpanel", "smartpanel_oled", "src", "panel_icons.h")
_PREVIEW = os.path.join(_BASE, "build", "skins-preview.png")

SCREEN_W = 800
SCREEN_H = 480
SOURCE_MAX = 1600  # long side of the stored source.jpg (the 2K downloads are downscaled to this)
SOURCE_QUALITY = 92

# Per-skin recipe of the photo skins.
#   scale    – output pixels per source pixel (source.jpg is 1600 px square)
#   offset   – (x, y) of the crop in the scaled texture
#   flatten  – 0..1, share of the large-scale brightness variation removed (blotches, uneven lighting)
#   flat_r   – Gaussian sigma (output px) that defines "large scale" for `flatten`
#   sat      – saturation factor (1 = unchanged)
#   mean     – target mean luminance (0..255)
#   std      – target luminance standard deviation (texture contrast)
#   tint     – per-channel gain applied after the tone (cool metal, warm wood)
#   vignette – darkening of the corners (0 = none)
#   sheen    – diagonal light gradient: gain 1 + sheen at the top-left corner, 1 - sheen at the bottom-right
SKINS = {
    "concrete": dict(scale=0.5, offset=(0, 160), flatten=0.6, flat_r=80, sat=0.15, mean=118, std=9,
                     tint=(1.0, 1.0, 1.01), vignette=0.18, sheen=0.0),
    "dark-wood": dict(scale=0.5, offset=(0, 120), flatten=0.5, flat_r=90, sat=0.85, mean=76, std=14,
                      tint=(1.0, 1.0, 1.0), vignette=0.20, sheen=0.0),
    "leather": dict(scale=0.5, offset=(0, 200), flatten=0.6, flat_r=80, sat=0.9, mean=80, std=12,
                    tint=(1.0, 1.0, 1.0), vignette=0.20, sheen=0.0),
    "titanium": dict(scale=0.5, offset=(0, 160), flatten=0.5, flat_r=90, sat=0.0, mean=124, std=9,
                     tint=(0.97, 1.0, 1.04), vignette=0.16, sheen=0.08),
}

# Procedural carbon twill.
#   cell     – width of one tow crossing in output pixels (operator 2026-10-16: fine weave, about 4-6 px)
#   ss       – supersampling factor (the weave is drawn at ss x resolution and box-filtered down)
#   mean/std – target luminance mean and contrast (low, so white and black text and icons stay readable)
#   warp/weft – (base, swing) of the brightness of the vertical / horizontal tows; the swing is a slow cosine over
#              the screen width (warp) or height (weft), so the two directions catch the light differently
#   tow_var  – +-share of a random brightness per tow float (breaks the perfect repeat)
#   falloff  – darkening of a soft light spot centred at `light` (x, y as screen fractions)
CARBON = dict(cell=5.0, ss=4, mean=60, std=7.0, warp=(0.82, 0.18), weft=(0.68, 0.18), tow_var=0.03,
              falloff=0.35, light=(0.40, 0.35), tint=(0.97, 1.0, 1.05), seed=7)

# Separators drawn by src/ui/smartpanel/smartpanel_screen.cpp: names of the constants of the skin table
# (lib/smartpanel/smartpanel_skins/src/smartpanel_skins.cpp) used by each skin, read from that file for the preview:
# (line colour, line width, shade colour, shade width per side, shade opacity at the line 0..255).
_SKINS_CPP = os.path.join(_BASE, "lib", "smartpanel", "smartpanel_skins", "src", "smartpanel_skins.cpp")
_SEPARATOR_NAMES = {
    "black": ("kBlackSeparator", "kSepLineW", "kBlackSepShade", "kSepShadeW", "kBlackSepShadeOpa"),
    "white": ("kWhiteSeparator", "kSepLineW", "kWhiteSepShade", "kSepShadeW", "kWhiteSepShadeOpa"),
    "photo": ("kSeparatorPhoto", "kSepLineW", "kSepShadePhoto", "kSepShadeW", "kSepShadeOpaPhoto"),
}

# Luminance weights (Rec. 601, as the JPEG / RGB565 path of the firmware).
_LUMA = np.array([0.299, 0.587, 0.114])


# ---------------------------------------------------------------------------
# Source import

def import_source(skin_id: str, downloaded: str) -> str:
    """Store `downloaded` (a CC0 colour map) as assets/skins/<skin_id>/source.jpg, downscaled to SOURCE_MAX px.

    Returns the written path.
    """
    img = Image.open(downloaded).convert("RGB")
    if max(img.size) > SOURCE_MAX:
        k = SOURCE_MAX / max(img.size)
        img = img.resize((round(img.width * k), round(img.height * k)), Image.LANCZOS)
    out_dir = os.path.join(_SKINS_DIR, skin_id)
    os.makedirs(out_dir, exist_ok=True)
    path = os.path.join(out_dir, "source.jpg")
    img.save(path, format="JPEG", quality=SOURCE_QUALITY, subsampling=0)
    return path


# ---------------------------------------------------------------------------
# Texture processing

def _wrap_crop(tex: np.ndarray, offset: tuple) -> np.ndarray:
    """Return the SCREEN_W x SCREEN_H window of the seamless texture `tex` at `offset`, wrapping at its edges."""
    h, w = tex.shape[:2]
    ys = (np.arange(SCREEN_H) + offset[1]) % h
    xs = (np.arange(SCREEN_W) + offset[0]) % w
    return tex[ys][:, xs]


def _blur(chan: np.ndarray, sigma: float) -> np.ndarray:
    """Separable Gaussian blur (standard deviation `sigma` px, edges mirrored) of one float channel."""
    r = int(3 * sigma)
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    k /= k.sum()
    out = np.pad(chan, r, mode="reflect")
    out = np.apply_along_axis(lambda v: np.convolve(v, k, mode="valid"), 0, out)
    return np.apply_along_axis(lambda v: np.convolve(v, k, mode="valid"), 1, out)


def _vignette(strength: float) -> np.ndarray:
    """Multiplicative vignette mask (1 in the centre, 1 - strength in the corners, smooth quadratic falloff)."""
    y = (np.arange(SCREEN_H) - (SCREEN_H - 1) / 2) / (SCREEN_H / 2)
    x = (np.arange(SCREEN_W) - (SCREEN_W - 1) / 2) / (SCREEN_W / 2)
    r2 = (x[None, :] ** 2 + y[:, None] ** 2) / 2.0
    return 1.0 - strength * r2


def _sheen(strength: float) -> np.ndarray:
    """Multiplicative diagonal gradient: 1 + strength at the top-left corner, 1 - strength at the bottom-right."""
    t = (np.arange(SCREEN_W)[None, :] / (SCREEN_W - 1) + np.arange(SCREEN_H)[:, None] / (SCREEN_H - 1)) / 2.0
    return 1.0 + strength * (1.0 - 2.0 * t)


def make_skin(skin_id: str, recipe: dict) -> np.ndarray:
    """Build the 800 x 480 uint8 RGB image of `skin_id` from its source.jpg with `recipe` (see SKINS)."""
    src = Image.open(os.path.join(_SKINS_DIR, skin_id, "source.jpg")).convert("RGB")
    size = (max(1, round(src.width * recipe["scale"])), max(1, round(src.height * recipe["scale"])))
    tex = np.asarray(src.resize(size, Image.LANCZOS), dtype=np.float64)
    rgb = _wrap_crop(tex, recipe["offset"])

    # Large-scale flattening: divide out part of the blurred luminance so blotches and lighting gradients of the
    # photo do not read as stains on the panel; the fine structure (grain, weave, brushing) stays.
    luma = rgb @ _LUMA
    if recipe["flatten"] > 0:
        low = _blur(luma, recipe["flat_r"])
        gain = (low.mean() / np.maximum(low, 1.0)) ** recipe["flatten"]
        rgb = rgb * gain[..., None]
        luma = rgb @ _LUMA

    # Saturation: mix each pixel with its own grey value.
    rgb = luma[..., None] + (rgb - luma[..., None]) * recipe["sat"]

    # Tone: affine map of the luminance to the target mean and contrast, applied to all channels alike so the hue
    # stays.
    luma = rgb @ _LUMA
    k = recipe["std"] / max(luma.std(), 1e-6)
    rgb = (rgb - luma.mean()) * k + recipe["mean"]
    rgb = rgb * np.array(recipe["tint"])[None, None, :]
    rgb = rgb * (_vignette(recipe["vignette"]) * _sheen(recipe["sheen"]))[..., None]

    # Dither to 8 bits: triangular noise of +-1 LSB, fixed seed per skin so the output is reproducible.
    rng = np.random.default_rng(sum(skin_id.encode()))
    noise = rng.random(rgb.shape) - rng.random(rgb.shape)
    return np.clip(np.round(rgb + noise), 0, 255).astype(np.uint8)


def make_carbon(recipe: dict) -> np.ndarray:
    """Build the 800 x 480 uint8 RGB carbon image: a 2/2 twill of `recipe["cell"]` px tow crossings (see CARBON).

    Every tow floats over two crossings. Across the tow the brightness follows a half sine (round tow with a narrow
    highlight), along the float it falls off softly towards the ends where the tow dives under the crossing one.
    """
    ss, cell = recipe["ss"], recipe["cell"]
    rng = np.random.default_rng(recipe["seed"])
    y, x = np.mgrid[0:SCREEN_H * ss, 0:SCREEN_W * ss].astype(np.float64)
    fx = (x + 0.5) / ss / cell
    fy = (y + 0.5) / ss / cell
    i = np.floor(fx).astype(np.int64)
    j = np.floor(fy).astype(np.int64)
    u, v = fx - i, fy - j
    # 2/2 twill: phase 0, 1 = the vertical (warp) tow is on top, phase 2, 3 = the horizontal (weft) one.
    phase = (i + j) % 4
    warp = phase < 2
    along = np.where(warp, (phase + v) / 2, (phase - 2 + u) / 2)  # 0..1 along the two-crossing float
    across = np.sin(np.pi * np.where(warp, u, v))
    along = np.sin(np.pi * along) ** 0.3

    # Random gain per float (indexed by its first crossing), so the weave is not a perfect repeat.
    fi = np.where(warp, i, i - (phase - 2))
    fj = np.where(warp, j - phase, j)
    gains = 1.0 + recipe["tow_var"] * (2.0 * rng.random((64, 64)) - 1.0)
    gain = gains[fj % 64, fi % 64]

    # Anisotropic sheen: warp brightness drifts over the width, weft over the height (slow cosines).
    sx = x / (SCREEN_W * ss)
    sy = y / (SCREEN_H * ss)
    warp_b = recipe["warp"][0] + recipe["warp"][1] * np.cos(np.pi * (sx * 0.9 - 0.25))
    weft_b = recipe["weft"][0] + recipe["weft"][1] * np.cos(np.pi * (sy * 0.9 - 0.35))
    lum = np.where(warp, warp_b, weft_b) * gain * (0.40 + 0.50 * across ** 0.6 * along + 0.10 * across ** 8 * along)
    del x, y, fx, fy, i, j, u, v, phase, warp, across, along, fi, fj, gain, warp_b, weft_b

    # Box filter down to the screen resolution: averages every ss x ss block, so the tow edges are anti-aliased.
    img = np.asarray(Image.fromarray(lum.astype(np.float32), mode="F").resize((SCREEN_W, SCREEN_H), Image.BOX),
                     dtype=np.float64)
    img = (img - img.mean()) / max(img.std(), 1e-6) * recipe["std"] + recipe["mean"]
    # Gentle large-scale light falloff around a soft spot (no flat repeat across the screen).
    ly = (np.arange(SCREEN_H)[:, None] - SCREEN_H * recipe["light"][1]) / SCREEN_H
    lx = (np.arange(SCREEN_W)[None, :] - SCREEN_W * recipe["light"][0]) / SCREEN_W
    img = img * (1.0 - recipe["falloff"] * (lx ** 2 + ly ** 2))
    rgb = img[..., None] * np.array(recipe["tint"])[None, None, :]

    # Dither to 8 bits as make_skin() does.
    noise = rng.random(rgb.shape) - rng.random(rgb.shape)
    return np.clip(np.round(rgb + noise), 0, 255).astype(np.uint8)


def generate_all() -> None:
    """Write assets/skins/<id>/800x480.png for every skin of SKINS and carbon, and print its tone statistics."""
    jobs = [(skin_id, lambda sid=skin_id, r=recipe: make_skin(sid, r)) for skin_id, recipe in SKINS.items()]
    jobs.append(("carbon", lambda: make_carbon(CARBON)))
    for skin_id, build in sorted(jobs, key=lambda job: job[0]):
        out = build()
        path = os.path.join(_SKINS_DIR, skin_id, "800x480.png")
        Image.fromarray(out, mode="RGB").save(path, optimize=True)
        luma = out.astype(np.float64) @ _LUMA
        print(f"  [skin_textures] {skin_id}: mean {luma.mean():.1f}, std {luma.std():.1f}, "
              f"min {luma.min():.0f}, max {luma.max():.0f}")


# ---------------------------------------------------------------------------
# Preview sheet

def _load_icons(names: list) -> dict:
    """Read the 1-bpp icons `names` from panel_icons.h; returns {name: (w, h, bool array h x w)}."""
    text = open(_ICONS_H, encoding="utf-8").read()
    icons = {}
    for name in names:
        m = re.search(r"// Icon '%s': (\d+)×(\d+) px, (\d+) bpr.*?\{(.*?)\};" % re.escape(name), text, re.S)
        if m is None:
            raise ValueError(f"icon {name!r} not in {_ICONS_H}")
        w, h, bpr = int(m.group(1)), int(m.group(2)), int(m.group(3))
        data = np.array([int(v, 16) for v in re.findall(r"0x[0-9a-fA-F]+", m.group(4))], dtype=np.uint8)
        bits = np.unpackbits(data.reshape(h, bpr), axis=1)[:, :w].astype(bool)
        icons[name] = (w, h, bits)
    return icons


def _draw_icon(img: Image.Image, icon: tuple, pos: tuple, color: tuple, scale: int) -> None:
    """Draw the 1-bpp `icon` at `pos` in `color`, each icon pixel as a `scale` x `scale` square."""
    _, _, bits = icon
    mask = Image.fromarray((bits * 255).astype(np.uint8), mode="L")
    mask = mask.resize((mask.width * scale, mask.height * scale), Image.NEAREST)
    img.paste(Image.new("RGB", mask.size, color), pos, mask)


def _shade(img: np.ndarray, box: tuple, color: tuple, opa: int, axis: int, towards_low: bool) -> None:
    """Blend a linear shade into the float RGB array `img` inside `box` (x0, y0, x1, y1 exclusive): opacity
    `opa` / 255 at the separator line, falling by opa / w per pixel along `axis` (1 = x, 0 = y) as the LVGL
    gradient of a band one pixel longer than the w drawn pixels does. `towards_low`: the line is at the low end."""
    x0, y0, x1, y1 = box
    w = (x1 - x0) if axis == 1 else (y1 - y0)
    k = np.arange(w, dtype=np.float64)
    a = (opa / 255.0) * (1.0 - (k if towards_low else (w - 1 - k)) / w)
    a = a[None, :, None] if axis == 1 else a[:, None, None]
    img[y0:y1, x0:x1] = img[y0:y1, x0:x1] * (1.0 - a) + np.array(color, dtype=np.float64) * a


def _separator_style(skin_id: str) -> tuple:
    """Return (line colour, line width, shade colour, shade width, shade opacity) of `skin_id` from the constants of
    the C++ skin table, colours as (r, g, b)."""
    text = open(_SKINS_CPP, encoding="utf-8").read()
    values = {m.group(1): int(m.group(2), 0)
              for m in re.finditer(r"constexpr\s+[\w:]+\s+(k\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+)u?\s*;", text)}
    names = _SEPARATOR_NAMES.get(skin_id, _SEPARATOR_NAMES["photo"])
    rgb = lambda v: ((v >> 16) & 0xff, (v >> 8) & 0xff, v & 0xff)  # noqa: E731
    line, line_w, shade, shade_w, opa = (values[n] for n in names)
    return rgb(line), line_w, rgb(shade), shade_w, opa


def _draw_separators(img: Image.Image, skin_id: str, fw: int, fh: int) -> Image.Image:
    """Return `img` with the field separators of `skin_id` (centre line + shade on both sides), interrupted by the
    OLED frame of fw x fh px as on the panel (Z-130)."""
    line_col, line_w, shade_col, shade_w, opa = _separator_style(skin_id)
    a = np.asarray(img, dtype=np.float64).copy()
    hy = SCREEN_H // 2 - line_w // 2
    vx = SCREEN_W // 2 - line_w // 2
    left_w, top_h = (SCREEN_W - fw) // 2, (SCREEN_H - fh) // 2
    for x0, x1 in ((0, left_w), (left_w + fw, SCREEN_W)):  # horizontal separators left and right of the OLED
        a[hy:hy + line_w, x0:x1] = line_col
        _shade(a, (x0, hy - shade_w, x1, hy), shade_col, opa, 0, False)
        _shade(a, (x0, hy + line_w, x1, hy + line_w + shade_w), shade_col, opa, 0, True)
    for y0, y1 in ((0, top_h), (top_h + fh, SCREEN_H)):  # vertical separators above and below the OLED
        a[y0:y1, vx:vx + line_w] = line_col
        _shade(a, (vx - shade_w, y0, vx, y1), shade_col, opa, 1, False)
        _shade(a, (vx + line_w, y0, vx + line_w + shade_w, y1), shade_col, opa, 1, True)
    return Image.fromarray(np.clip(np.round(a), 0, 255).astype(np.uint8), mode="RGB")


def _skin_screen(skin_id: str, icons: dict, font: ImageFont.ImageFont, jpeg: str = "") -> Image.Image:
    """Render one 800 x 480 screen of `skin_id`: background (committed JPEG, `jpeg` when given, or plain colour),
    the separators between the four 400 x 240 fields, the OLED frame, the four LEDs, and white and black sample
    labels and icons."""
    plain = {"black": (0, 0, 0), "white": (255, 255, 255)}
    if skin_id in plain:
        img = Image.new("RGB", (SCREEN_W, SCREEN_H), plain[skin_id])
    else:
        img = Image.open(jpeg or os.path.join(_GEN_DIR, f"skin_{skin_id}.jpg")).convert("RGB")
    # OLED frame and OLED (geometry of src/ui/smartpanel/smartpanel_screen.cpp: 384 x 192 + 6 px frame).
    fw, fh = 384 + 12, 192 + 12
    fx, fy = (SCREEN_W - fw) // 2, (SCREEN_H - fh) // 2
    img = _draw_separators(img, skin_id, fw, fh)
    d = ImageDraw.Draw(img)
    d.rectangle([fx, fy, fx + fw - 1, fy + fh - 1], fill=(0x2a, 0x2d, 0x2b))
    d.rectangle([fx + 6, fy + 6, fx + fw - 7, fy + fh - 7], fill=(0, 0, 0))
    _draw_icon(img, icons["temp"], (fx + 6 + 32, fy + 6 + 48), (255, 255, 255), 3)
    d.text((fx + 6 + 240, fy + 6 + 80), "21,5°", fill=(255, 255, 255), font=font)
    # LEDs (lib/smartpanel/smartpanel_ui make_geometry(): 30 x 10, margin 10, y 204 / 448).
    for (x, y), col in (((10, 204), (0, 0x70, 0)), ((SCREEN_W - 40, 204), (0x0d, 0x0e, 0x0e)),
                        ((10, 448), (0, 0xe0, 0)), ((SCREEN_W - 40, 448), (0xe0, 0, 0))):
        d.rectangle([x, y, x + 29, y + 9], fill=col)
    # Sample labels and icons on the skin itself: white on the left fields, black on the right ones.
    d.text((14, 14), f"{skin_id}{' (old)' if jpeg else ''} – Salon", fill=(255, 255, 255), font=font)
    _draw_icon(img, icons["alarm"], (14, 60), (255, 255, 255), 2)
    _draw_icon(img, icons["arrup"], (14, 300), (255, 255, 255), 2)
    d.text((SCREEN_W - 230, 14), "Kuchnia 22°", fill=(0, 0, 0), font=font)
    _draw_icon(img, icons["alarm"], (SCREEN_W - 142, 60), (0, 0, 0), 2)
    _draw_icon(img, icons["arrup"], (SCREEN_W - 142, 300), (0, 0, 0), 2)
    return img


def render_preview(ids: list, out: str = _PREVIEW, old_carbon: str = "") -> str:
    """Write the preview sheet `out`: the screens of `ids` in two columns at full size; with `old_carbon` (a JPEG)
    that image is shown right after the new carbon. Returns the path."""
    icons = _load_icons(["temp", "alarm", "arrup"])
    try:
        font = ImageFont.truetype("DejaVuSans.ttf", 26)
    except OSError:
        font = ImageFont.load_default(size=26)
    screens = []
    for skin_id in ids:
        screens.append(_skin_screen(skin_id, icons, font))
        if skin_id == "carbon" and old_carbon:
            screens.append(_skin_screen(skin_id, icons, font, old_carbon))
    cols = 2
    rows = (len(screens) + cols - 1) // cols
    gap = 16
    sheet = Image.new("RGB", (cols * SCREEN_W + (cols + 1) * gap, rows * SCREEN_H + (rows + 1) * gap),
                      (128, 128, 128))
    for i, screen in enumerate(screens):
        x = gap + (i % cols) * (SCREEN_W + gap)
        y = gap + (i // cols) * (SCREEN_H + gap)
        sheet.paste(screen, (x, y))
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    sheet.save(out)
    return out


# ---------------------------------------------------------------------------
# Command-line entry point

if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "import":
        print(import_source(sys.argv[2], sys.argv[3]))
    elif 2 <= len(sys.argv) <= 4 and sys.argv[1] == "preview":
        print(render_preview(["black", "carbon", "concrete", "dark-wood", "leather", "titanium", "white"],
                             sys.argv[2] if len(sys.argv) > 2 else _PREVIEW,
                             sys.argv[3] if len(sys.argv) > 3 else ""))
    elif len(sys.argv) == 1:
        generate_all()
    else:
        sys.exit(__doc__)
