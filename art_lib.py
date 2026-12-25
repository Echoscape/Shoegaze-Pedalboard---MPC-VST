"""art_lib.py - texture and drawing helpers for Model 6's page art (numpy + Pillow + cairo).

Everything here is drawn procedurally: no photos, no third-party artwork. Fonts are SIL OFL / Apache 2.0
display fonts from Google Fonts (see FONTS.md), rendered into the PNGs only (the MPC never loads them).
"""
import math
import os
import random

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageChops
import cairocffi as cairo

W, H = 1280, 628
SLOT_X = [23, 343, 663, 983]
SLOT_Y = [45, 196, 346, 497]
SLOT_W, SLOT_H = 278, 107

HERE = os.path.dirname(os.path.abspath(__file__))
FONT_DIR = os.path.join(HERE, "art_fonts")


def font(name, size):
    return ImageFont.truetype(os.path.join(FONT_DIR, name), size)


def slot_rect(col, row, pad=8):
    return (SLOT_X[col] - pad, SLOT_Y[row] - pad, SLOT_W + 2 * pad, SLOT_H + 2 * pad)


# ----------------------------------------------------------------------------------------------- noise

def rng(seed):
    return np.random.default_rng(seed)


def value_noise(w, h, scale, seed=0):
    """Smooth noise in 0..1: random grid upsampled bicubically. scale = feature size in pixels."""
    gw, gh = max(2, int(w / scale) + 3), max(2, int(h / scale) + 3)
    g = rng(seed).random((gh, gw)).astype(np.float32)
    im = Image.fromarray(g, "F").resize((int(gw * scale), int(gh * scale)), Image.BICUBIC)
    a = np.asarray(im, dtype=np.float32)[:h, :w]
    return np.clip(a, 0.0, 1.0)


def fbm(w, h, scale, octaves=5, seed=0, gain=0.5):
    total = np.zeros((h, w), np.float32)
    amp, norm = 1.0, 0.0
    for o in range(octaves):
        total += amp * value_noise(w, h, max(1.0, scale / (2 ** o)), seed + 31 * o)
        norm += amp
        amp *= gain
    return total / norm


def normalise(a):
    lo, hi = float(a.min()), float(a.max())
    return (a - lo) / (hi - lo + 1e-9)


def blur(a, radius):
    from scipy.ndimage import gaussian_filter
    return gaussian_filter(a.astype(np.float32), radius)


def motion_blur_x(a, length):
    k = np.ones(length, np.float32) / length
    pad = np.pad(a, ((0, 0), (length, length)), mode="wrap")
    out = np.apply_along_axis(lambda r: np.convolve(r, k, mode="same"), 1, pad)
    return out[:, length:-length]


# ----------------------------------------------------------------------------------------------- images

def to_img(rgb, alpha=None):
    rgb = np.clip(rgb, 0, 255).astype(np.uint8)
    if alpha is None:
        alpha = np.full(rgb.shape[:2], 255, np.uint8)
    else:
        alpha = np.clip(alpha * 255 if alpha.dtype != np.uint8 else alpha, 0, 255).astype(np.uint8)
    return Image.fromarray(np.dstack([rgb, alpha]), "RGBA")


def colorize(t, stops):
    """Map 0..1 array through colour stops [(pos, (r,g,b)), ...] -> HxWx3 float."""
    t = np.clip(t, 0, 1)
    out = np.zeros(t.shape + (3,), np.float32)
    ps = [s[0] for s in stops]
    cs = np.array([s[1] for s in stops], np.float32)
    for ch in range(3):
        out[..., ch] = np.interp(t, ps, cs[:, ch])
    return out


def paste(base, layer, xy=(0, 0)):
    base.alpha_composite(layer, dest=(int(xy[0]), int(xy[1])))
    return base


def glow(layer, radius, strength=1.0):
    """Blurred copy of a layer (for glows / overspray)."""
    g = layer.filter(ImageFilter.GaussianBlur(radius))
    if strength != 1.0:
        a = np.asarray(g, np.float32)
        a[..., 3] = np.clip(a[..., 3] * strength, 0, 255)
        g = Image.fromarray(a.astype(np.uint8), "RGBA")
    return g


def shape_mask(w, h, draw_fn):
    m = Image.new("L", (w, h), 0)
    draw_fn(ImageDraw.Draw(m))
    return m


def rounded_mask(w, h, rect, radius):
    x, y, rw, rh = rect
    return shape_mask(w, h, lambda d: d.rounded_rectangle([x, y, x + rw, y + rh], radius, fill=255))


def fill_mask(w, h, mask, rgba):
    layer = Image.new("RGBA", (w, h), rgba)
    layer.putalpha(ImageChops.multiply(mask, Image.new("L", (w, h), rgba[3])) if rgba[3] < 255 else mask)
    return layer


def text_layer(w, h, xy, text, fnt, fill, anchor="la", stroke=0, stroke_fill=None):
    layer = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.text(xy, text, font=fnt, fill=fill, anchor=anchor, stroke_width=stroke, stroke_fill=stroke_fill)
    return layer


def text_mask(w, h, xy, text, fnt, anchor="la"):
    m = Image.new("L", (w, h), 0)
    ImageDraw.Draw(m).text(xy, text, font=fnt, fill=255, anchor=anchor)
    return m


def texture_fill(mask, rgb_array):
    """RGBA image: the texture where the mask is."""
    img = to_img(rgb_array)
    img.putalpha(mask)
    return img


# ----------------------------------------------------------------------------------------------- cairo

class Cairo:
    """A cairo ARGB surface for anti-aliased vector drawing, converted to Pillow at the end."""

    def __init__(self, w, h):
        self.w, self.h = w, h
        self.surf = cairo.ImageSurface(cairo.FORMAT_ARGB32, w, h)
        self.ctx = cairo.Context(self.surf)

    def rgba(self, c):
        r, g, b = c[0] / 255, c[1] / 255, c[2] / 255
        a = (c[3] / 255) if len(c) > 3 else 1.0
        self.ctx.set_source_rgba(r, g, b, a)

    def image(self):
        buf = self.surf.get_data()
        a = np.ndarray((self.h, self.w, 4), np.uint8, buf).copy()
        # cairo is premultiplied BGRA
        b, g, r, al = a[..., 0].astype(np.float32), a[..., 1].astype(np.float32), a[..., 2].astype(np.float32), a[..., 3].astype(np.float32)
        safe = np.where(al > 0, al, 1)
        out = np.dstack([r * 255 / safe, g * 255 / safe, b * 255 / safe, al])
        return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), "RGBA")


def jitter_line(cr, x0, y0, x1, y1, rnd, amount=1.5, seg=18):
    """A hand-drawn wobbly line (for the scratchy filter page)."""
    n = max(2, int(math.hypot(x1 - x0, y1 - y0) / seg))
    cr.move_to(x0 + rnd.uniform(-amount, amount), y0 + rnd.uniform(-amount, amount))
    for i in range(1, n + 1):
        t = i / n
        cr.line_to(x0 + (x1 - x0) * t + rnd.uniform(-amount, amount), y0 + (y1 - y0) * t + rnd.uniform(-amount, amount))


def film_strip(frames):
    w, h = frames[0].size
    strip = Image.new("RGBA", (w, h * len(frames)), (0, 0, 0, 0))
    for i, f in enumerate(frames):
        strip.paste(f, (0, i * h))
    return strip
