#!/usr/bin/env python3
"""art.py - paints every picture Shoegaze Board's skin uses into assets/.

    python3 "plugins/Shoegaze Board/art.py"              # all
    python3 "plugins/Shoegaze Board/art.py" speck prism  # some

Each pedal page is a top-down view of a stompbox enclosure in the style of the user's reference renders
(glossy vintage yellow with a CRT, rusted orange, neon lilac, cyberpunk teal, grunge red, rusted pink with a
VU meter, deep indigo with tubes, chrome). Every control sits in a recessed well; each pedal has a centerpiece
that lights up when the pedal is on (a 2-frame strip following its On switch). Original artwork only: no
logos, names or trade dress of any real pedal maker.
"""
import json
import math
import os
import random
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from art_lib import *  # noqa: F401,F403

ASSETS = os.path.join(HERE, "assets")
FACES = os.path.join(HERE, "build", "art_faces")
UI = json.load(open(os.path.join(HERE, "ui.json")))
FACE_MODE = False
ART = {}           # page name -> list of art entries for ui.json (written at the end)


def save(img, name):
    if FACE_MODE and name.startswith("bg_"):
        os.makedirs(FACES, exist_ok=True)
        img.save(os.path.join(FACES, "face_" + name[3:]))
        return
    img.save(os.path.join(ASSETS, name))
    print("wrote", name, img.size)


def used_slots(page_name):
    if FACE_MODE:
        return []
    pg = next(p for p in UI["pages"] if p["name"] == page_name)
    return [(k % 4, k // 4) for k, c in enumerate(pg["controls"]) if c != "empty"]


def add_art(page, image, x, y, w, h, param=None, frames=1, **kw):
    e = {"image": image, "x": int(x), "y": int(y), "w": int(w), "h": int(h)}
    if param:
        e.update({"param": param, "frames": frames})
    e.update(kw)
    ART.setdefault(page, []).append(e)


# Boxes that never cross a Q-Link rectangle (rows orientation: row r's rectangle is y SLOT_Y[r]-10 .. +117).
def box_row(row, c0, c1):
    """Inside row `row`'s rectangle, columns c0..c1."""
    return (SLOT_X[c0] - 8, SLOT_Y[row] - 8, SLOT_X[c1] + SLOT_W - SLOT_X[c0] + 16, SLOT_H + 16)


BAND3 = (18, 316, W - 36, 168)          # the gap between rows 2 and 4 when row 3 has no controls


# ================================================================================================ enclosure

def rr(cr, x, y, w, h, r):
    cr.new_sub_path()
    cr.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    cr.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    cr.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    cr.arc(x + r, y + r, r, math.pi, 1.5 * math.pi)
    cr.close_path()


BODY = (6, 6, W - 12, H - 12)
RADIUS = 40


def enclosure(base, finish="gloss", seed=1, accent=None, screws=False):
    """The pedal body filling the page: paint + finish + lighting + bevel + corner screws."""
    x0, y0, bw, bh = BODY
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    col = np.array(base, np.float32)
    light = 1.12 - 0.26 * (yy / H) + 0.05 * (1 - xx / W)
    rgb = col[None, None, :] * light[..., None]
    if finish == "gloss":
        rgb *= (0.97 + 0.06 * fbm(W, H, 3, 2, seed))[..., None]
    elif finish == "sparkle":
        rgb *= (0.95 + 0.1 * fbm(W, H, 2, 1, seed))[..., None]
        flakes = (rng(seed).random((H, W)) > 0.993).astype(np.float32)
        rgb += 140.0 * blur(flakes, 0.6)[..., None] * (0.5 + 0.5 * fbm(W, H, 60, 2, seed + 1))[..., None]
    elif finish == "matte":
        rgb *= (0.92 + 0.12 * fbm(W, H, 2, 2, seed))[..., None]
    elif finish == "rust":
        rgb *= (0.93 + 0.1 * fbm(W, H, 2.5, 2, seed))[..., None]
        chips = fbm(W, H, 70, 5, seed + 3)
        chip = np.clip((chips - 0.62) * 7.0, 0, 1)
        rust_c = colorize(fbm(W, H, 18, 4, seed + 4), [(0, (80, 36, 16)), (0.5, (140, 66, 26)), (1, (190, 110, 50))])
        steel = np.array((120, 118, 112), np.float32) * (0.8 + 0.3 * fbm(W, H, 4, 2, seed + 5))[..., None]
        under = steel * 0.4 + rust_c * 0.6
        rgb = rgb * (1 - chip[..., None]) + under * chip[..., None]
        stain = np.clip((fbm(W, H, 120, 4, seed + 6) - 0.55) * 3.0, 0, 0.6)
        rgb = rgb * (1 - stain[..., None] * 0.5) + rust_c * stain[..., None] * 0.5
        rgb *= (1 - 0.35 * np.clip(fbm(W, H, 40, 4, seed + 7) - 0.5, 0, 1))[..., None]
    elif finish == "chrome":
        t = (yy / H * 3.0 + fbm(W, H, 300, 3, seed) * 1.2) % 1.0
        refl = colorize(t, [(0, (40, 42, 50)), (0.25, (200, 204, 214)), (0.45, (250, 250, 255)), (0.5, (70, 72, 84)),
                            (0.75, (150, 154, 166)), (1, (40, 42, 50))])
        brushed = normalise(motion_blur_x(rng(seed).random((H, W)).astype(np.float32), 40))
        rgb = refl * (0.88 + 0.2 * brushed)[..., None] * (col[None, None, :] / 255.0 * 0.6 + 0.4)
    # Soft diagonal sheen.
    d = (xx * 0.6 + yy) / (W * 0.6 + H)
    sheen = np.exp(-((d - 0.28) ** 2) / 0.004) * (0.0 if finish in ("matte", "rust") else 0.22)
    rgb = rgb + 255.0 * sheen[..., None]
    body = to_img(rgb)
    mask = rounded_mask(W, H, BODY, RADIUS)
    page = Image.new("RGBA", (W, H), (10, 9, 14, 255))
    sh = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([x0 + 4, y0 + 6, x0 + bw + 2, y0 + bh + 4], RADIUS, fill=(0, 0, 0, 255))
    page.alpha_composite(sh.filter(ImageFilter.GaussianBlur(5)))
    page.paste(body, (0, 0), mask)
    # Bevel: light top-left inner edge, dark bottom-right.
    c = Cairo(W, H); cr = c.ctx
    c.rgba((255, 255, 255, 90)); cr.set_line_width(3); rr(cr, x0 + 3, y0 + 3, bw - 6, bh - 6, RADIUS - 3); cr.stroke()
    c.rgba((0, 0, 0, 140)); cr.set_line_width(4); rr(cr, x0 + 1, y0 + 2, bw - 2, bh - 2, RADIUS); cr.stroke()
    if accent:
        c.rgba(accent + (200,)); cr.set_line_width(2.5); rr(cr, x0 + 16, y0 + 16, bw - 32, bh - 32, RADIUS - 14); cr.stroke()
    page.alpha_composite(c.image())
    if screws:
        for sx, sy in [(x0 + 22, y0 + 22), (x0 + bw - 22, y0 + 22), (x0 + 22, y0 + bh - 22), (x0 + bw - 22, y0 + bh - 22)]:
            screw(page, sx, sy, 9, seed=sx * 0.37 + sy)
    return page


def screw(img, cx, cy, r=9, seed=0.0):
    c = Cairo(img.width, img.height); cr = c.ctx
    c.rgba((0, 0, 0, 150)); cr.arc(cx + 1.2, cy + 2, r + 1.5, 0, 2 * math.pi); cr.fill()
    g = cairo.RadialGradient(cx - r * 0.4, cy - r * 0.4, 1, cx, cy, r)
    g.add_color_stop_rgba(0, 0.95, 0.95, 0.97, 1); g.add_color_stop_rgba(1, 0.42, 0.42, 0.46, 1)
    cr.set_source(g); cr.arc(cx, cy, r, 0, 2 * math.pi); cr.fill()
    c.rgba((30, 30, 34, 230)); cr.set_line_width(2.2)
    for a in (seed, seed + math.pi / 2):
        cr.move_to(cx + math.cos(a) * r * 0.62, cy + math.sin(a) * r * 0.62)
        cr.line_to(cx - math.cos(a) * r * 0.62, cy - math.sin(a) * r * 0.62); cr.stroke()
    img.alpha_composite(c.image())


def wells(img, slots, fill=(16, 14, 22, 236), rim=(255, 255, 255, 55), neon=None, radius=16, pad=6):
    """Recessed panels under the controls (kept dark so names and values stay readable)."""
    c = Cairo(W, H); cr = c.ctx
    for (col, row) in slots:
        x, y, w, h = slot_rect(col, row, pad)
        c.rgba((0, 0, 0, 170)); rr(cr, x - 2, y - 2, w + 2, h + 2, radius); cr.fill()
        c.rgba(rim); rr(cr, x + 1.5, y + 2.5, w, h, radius); cr.fill()
        c.rgba(fill); rr(cr, x, y, w, h, radius); cr.fill()
    lay = c.image()
    if neon:
        n = Cairo(W, H); ncr = n.ctx
        n.rgba(neon + (230,)); ncr.set_line_width(2.4)
        for (col, row) in slots:
            x, y, w, h = slot_rect(col, row, pad)
            rr(ncr, x, y, w, h, radius); ncr.stroke()
        nl = n.image()
        img.alpha_composite(lay); img.alpha_composite(glow(nl, 6, 1.6)); img.alpha_composite(nl)
    else:
        img.alpha_composite(lay)


def glow_text(img, xy, text, fnt, colour, lit=True, anchor="mm", blur_r=10, tube=True):
    """Neon-tube text: bright core + coloured glow when lit; a dull glass tube when unlit."""
    w, h = img.size
    if lit:
        g = text_layer(w, h, xy, text, fnt, colour + (255,), anchor)
        img.alpha_composite(glow(g, blur_r * 1.8, 1.4))
        img.alpha_composite(glow(g, blur_r * 0.6, 1.8))
        core = tuple(min(255, int(v * 0.35 + 255 * 0.65)) for v in colour)
        img.alpha_composite(text_layer(w, h, xy, text, fnt, core + (255,), anchor))
    else:
        dull = tuple(int(v * 0.25 + 40) for v in colour)
        img.alpha_composite(text_layer(w, h, (xy[0] + 2, xy[1] + 3), text, fnt, (0, 0, 0, 150), anchor))
        img.alpha_composite(text_layer(w, h, xy, text, fnt, dull + (230,), anchor))


def crop_box(img, box):
    x, y, w, h = box
    return img.crop((x, y, x + w, y + h))


def lit_strip(page, name, box, draw_fn, param):
    """A centerpiece in `box`: draw_fn(canvas, lit) paints it onto a page-sized transparent canvas; the box
    is cut out as a 2-frame strip (off, on) following `param`."""
    frames = []
    for lit in (False, True):
        canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        draw_fn(canvas, lit)
        frames.append(crop_box(canvas, box))
    if not FACE_MODE:
        save(film_strip(frames), name)
        add_art(page, name, *box, param=param, frames=2)
    return frames


def bake(bg, box, draw_fn, lit=False):
    """Also paint the unlit centerpiece into the background itself (so faces and previews show it)."""
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    draw_fn(canvas, lit)
    bg.alpha_composite(canvas)


# ================================================================================================ SPECK

def page_speck():
    PAGE = "SPECK"
    img = enclosure((232, 186, 40), "gloss", seed=11)
    wells(img, used_slots(PAGE))
    box = box_row(3, 2, 3)
    x, y, w, h = box
    def crt(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        # Bezel and glass.
        g = cairo.LinearGradient(x, y, x, y + h)
        g.add_color_stop_rgba(0, 0.25, 0.24, 0.22, 1); g.add_color_stop_rgba(1, 0.08, 0.08, 0.08, 1)
        cr.set_source(g); rr(cr, x + 4, y + 4, w - 8, h - 8, 18); cr.fill()
        gx, gy, gw, gh = x + 16, y + 14, w - 32, h - 28
        c.rgba((10, 22, 14, 255) if lit else (16, 18, 16, 255)); rr(cr, gx, gy, gw, gh, 14); cr.fill()
        cv.alpha_composite(c.image())
        if lit:
            # Phosphor waveform + text, scanlines, glow.
            s = Cairo(W, H); sc = s.ctx
            s.rgba((90, 255, 140, 255)); sc.set_line_width(2.6)
            for i in range(0, int(gw * 0.52), 3):
                t = i / (gw * 0.52)
                yv = gy + gh * 0.5 - math.sin(t * math.pi * 6) * gh * 0.28 * (0.6 + 0.4 * math.sin(t * 9))
                xv = gx + 14 + i
                (sc.move_to if i == 0 else sc.line_to)(xv, yv)
            sc.stroke()
            lay = s.image()
            lay.alpha_composite(text_layer(W, H, (gx + gw * 0.78, gy + gh * 0.46), "SPECK", font("VT323-Regular.ttf", 64),
                                           (110, 255, 160, 255), "mm"))
            lay.alpha_composite(text_layer(W, H, (gx + gw * 0.78, gy + gh * 0.84), "seq  ▸  synth", font("VT323-Regular.ttf", 26),
                                           (90, 220, 140, 220), "mm"))
            cv.alpha_composite(glow(lay, 7, 1.6)); cv.alpha_composite(lay)
            lines = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(lines)
            for yy in range(gy, gy + gh, 3):
                d.line([(gx, yy), (gx + gw, yy)], fill=(0, 0, 0, 70))
            cv.alpha_composite(lines)
        else:
            cv.alpha_composite(text_layer(W, H, (gx + gw * 0.78, gy + gh * 0.5), "SPECK", font("VT323-Regular.ttf", 64),
                                          (40, 52, 44, 255), "mm"))
        # Glass reflection.
        r = Cairo(W, H); rc = r.ctx
        gr = cairo.LinearGradient(gx, gy, gx, gy + gh * 0.5)
        gr.add_color_stop_rgba(0, 1, 1, 1, 0.16); gr.add_color_stop_rgba(1, 1, 1, 1, 0.0)
        rc.set_source(gr); rr(rc, gx + 6, gy + 4, gw - 12, gh * 0.45, 10); rc.fill()
        cv.alpha_composite(r.image())
    bake(img, box, crt)
    save(img, "bg_speck.png")
    lit_strip(PAGE, "glow_speck.png", box, crt, "Speck On")


# ================================================================================================ PRISM

def page_prism():
    PAGE = "PRISM"
    img = enclosure((214, 112, 34), "rust", seed=21)
    # Colour bands behind the three drive rows: purple, green, blue (like the drive voices).
    c = Cairo(W, H); cr = c.ctx
    for row, colr in [(0, (150, 70, 220)), (1, (60, 190, 110)), (2, (60, 140, 240))]:
        y = SLOT_Y[row] - 12
        c.rgba(colr + (150,)); rr(cr, 14, y, W - 28, SLOT_H + 24, 22); cr.fill()
    band = c.image()
    a = np.asarray(band, np.float32); a[..., 3] *= np.clip(fbm(W, H, 30, 4, 23) * 1.7 - 0.2, 0.35, 1)   # worn paint
    img.alpha_composite(Image.fromarray(a.astype(np.uint8), "RGBA"))
    wells(img, used_slots(PAGE))
    box = box_row(3, 3, 3)
    x, y, w, h = box
    def prism(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((18, 14, 20, 235)); rr(cr, x + 4, y + 4, w - 8, h - 8, 16); cr.fill()
        cx, cy = x + 70, y + h / 2 + 4
        tri = [(cx, cy - 40), (cx - 42, cy + 32), (cx + 42, cy + 32)]
        if lit:
            c.rgba((255, 255, 255, 230)); cr.set_line_width(5)
            cr.move_to(x + 8, cy + 8); cr.line_to(cx - 18, cy - 2); cr.stroke()
            for k, colr in enumerate([(170, 80, 255), (70, 220, 120), (70, 150, 255)]):
                c.rgba(colr + (235,)); cr.set_line_width(6)
                cr.move_to(cx + 16, cy - 2 + k * 3); cr.line_to(x + w - 120, cy - 34 + k * 30); cr.stroke()
        g = cairo.LinearGradient(cx - 40, cy - 40, cx + 40, cy + 30)
        g.add_color_stop_rgba(0, 0.9, 0.95, 1, 0.75 if lit else 0.35); g.add_color_stop_rgba(1, 0.4, 0.5, 0.7, 0.55 if lit else 0.25)
        cr.set_source(g); cr.move_to(*tri[0]); cr.line_to(*tri[1]); cr.line_to(*tri[2]); cr.close_path(); cr.fill_preserve()
        c.rgba((255, 255, 255, 200)); cr.set_line_width(2); cr.stroke()
        lay = c.image()
        if lit: cv.alpha_composite(glow(lay, 8, 1.3))
        cv.alpha_composite(lay)
        glow_text(cv, (x + 196, y + h / 2), "PRISM", font("Bungee-Regular.ttf", 26), (255, 220, 160), lit, blur_r=6)
    bake(img, box, prism)
    save(img, "bg_prism.png")
    lit_strip(PAGE, "glow_prism.png", box, prism, "Prism On")


# ================================================================================================ VIOLET

def neon_flower(cv, cx, cy, r, colr, lit, petals=6):
    c = Cairo(W, H); cr = c.ctx
    c.rgba(colr + (255 if lit else 120,)); cr.set_line_width(4)
    for k in range(petals):
        a = 2 * math.pi * k / petals
        px, py = cx + math.cos(a) * r * 0.55, cy + math.sin(a) * r * 0.55
        cr.save(); cr.translate(px, py); cr.rotate(a); cr.scale(1.0, 0.55)
        cr.arc(0, 0, r * 0.48, 0, 2 * math.pi); cr.restore(); cr.stroke()
    c.rgba((255, 230, 140, 255 if lit else 120)); cr.arc(cx, cy, r * 0.16, 0, 2 * math.pi); cr.stroke()
    lay = c.image()
    if lit:
        cv.alpha_composite(glow(lay, 12, 1.6)); cv.alpha_composite(glow(lay, 4, 1.3))
    else:
        dull = np.asarray(lay, np.float32); dull[..., :3] = dull[..., :3] * 0.35 + 30
        lay = Image.fromarray(dull.astype(np.uint8), "RGBA")
    cv.alpha_composite(lay)


def page_violet():
    PAGE = "VIOLET"
    img = enclosure((176, 138, 214), "sparkle", seed=31, accent=(255, 150, 230))
    wells(img, used_slots(PAGE), neon=(255, 140, 230))
    # A neon sine wave along the footswitch row (static).
    c = Cairo(W, H); cr = c.ctx
    bx, by, bw, bh = box_row(3, 1, 3)
    c.rgba((120, 230, 255, 200)); cr.set_line_width(3.5)
    for i in range(0, bw - 40, 4):
        xv = bx + 20 + i; yv = by + bh / 2 + math.sin(i / 34.0) * bh * 0.28
        (cr.move_to if i == 0 else cr.line_to)(xv, yv)
    cr.stroke()
    lay = c.image(); img.alpha_composite(glow(lay, 6, 1.3)); img.alpha_composite(lay)
    box = BAND3
    x, y, w, h = box
    def sign(cv, lit):
        neon_flower(cv, x + 120, y + h / 2, 70, (255, 120, 220), lit)
        neon_flower(cv, x + w - 120, y + h / 2 + 6, 56, (160, 140, 255), lit, petals=5)
        glow_text(cv, (x + w / 2, y + h / 2 + 4), "Shrinking Violet", font("Pacifico-Regular.ttf", 72), (255, 140, 225), lit, blur_r=12)
    bake(img, box, sign)
    save(img, "bg_violet.png")
    lit_strip(PAGE, "glow_violet.png", box, sign, "Violet On")


# ================================================================================================ QUARK

def circuit(img, seed, colr):
    rnd = random.Random(seed)
    c = Cairo(W, H); cr = c.ctx; cr.set_line_cap(cairo.LINE_CAP_ROUND)
    for _ in range(46):
        x = rnd.randrange(30, W - 30); y = rnd.randrange(30, H - 30)
        c.rgba(colr + (rnd.randint(60, 120),)); cr.set_line_width(rnd.choice([2, 3]))
        cr.move_to(x, y)
        for _ in range(rnd.randint(2, 4)):
            if rnd.random() < 0.5: x += rnd.choice([-1, 1]) * rnd.randint(30, 140)
            else: y += rnd.choice([-1, 1]) * rnd.randint(20, 90)
            cr.line_to(x, y)
        cr.stroke()
        cr.arc(x, y, 5, 0, 2 * math.pi); cr.fill()
    lay = c.image(); img.alpha_composite(glow(lay, 4, 1.0)); img.alpha_composite(lay)


def page_quark():
    PAGE = "QUARK"
    img = enclosure((30, 120, 136), "gloss", seed=41, accent=(90, 240, 255))
    circuit(img, 42, (90, 240, 255))
    wells(img, used_slots(PAGE), neon=(80, 230, 255))
    box = BAND3
    x, y, w, h = box
    def lcd(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        lx, ly, lw, lh = x + 250, y + 14, w - 500, h - 28
        c.rgba((12, 14, 18, 255)); rr(cr, lx - 10, ly - 10, lw + 20, lh + 20, 16); cr.fill()
        c.rgba((20, 60, 70, 255) if lit else (20, 28, 32, 255)); rr(cr, lx, ly, lw, lh, 10); cr.fill()
        cv.alpha_composite(c.image())
        col = (120, 255, 255) if lit else (40, 70, 76)
        t = text_layer(W, H, (lx + lw / 2, ly + lh / 2 - 6), "QUARK SWARM", font("Orbitron-VF.ttf", 56), col + (255,), "mm")
        t2 = text_layer(W, H, (lx + lw / 2, ly + lh - 22), "spectral decomposer", font("VT323-Regular.ttf", 28), col + (230,), "mm")
        if lit: cv.alpha_composite(glow(t, 8, 1.5))
        cv.alpha_composite(t); cv.alpha_composite(t2)
        # Atoms orbiting on both sides.
        for ax in (x + 120, x + w - 120):
            a = Cairo(W, H); acr = a.ctx
            a.rgba(((255, 120, 230) if lit else (80, 60, 80)) + (255,)); acr.set_line_width(3)
            for k in range(3):
                acr.save(); acr.translate(ax, y + h / 2); acr.rotate(k * math.pi / 3); acr.scale(1.0, 0.36)
                acr.arc(0, 0, 62, 0, 2 * math.pi); acr.restore(); acr.stroke()
            a.rgba(((255, 255, 255) if lit else (90, 90, 100)) + (255,)); acr.arc(ax, y + h / 2, 9, 0, 2 * math.pi); acr.fill()
            al = a.image()
            if lit: cv.alpha_composite(glow(al, 8, 1.4))
            cv.alpha_composite(al)
    bake(img, box, lcd)
    save(img, "bg_quark.png")
    lit_strip(PAGE, "glow_quark.png", box, lcd, "Quark On")


# ================================================================================================ OIL SLICK

def drips(img, seed, n, y0, x0, x1, colr=(12, 10, 10)):
    rnd = random.Random(seed)
    c = Cairo(W, H); cr = c.ctx; cr.set_line_cap(cairo.LINE_CAP_ROUND)
    c.rgba(colr + (245,))
    cr.rectangle(x0, y0 - 18, x1 - x0, 18); cr.fill()
    for _ in range(n):
        x = rnd.uniform(x0 + 8, x1 - 8); ln = rnd.uniform(15, 90); wd = rnd.uniform(5, 13)
        cr.set_line_width(wd); cr.move_to(x, y0 - 2); cr.line_to(x, y0 + ln); cr.stroke()
        cr.arc(x, y0 + ln, wd * 0.75, 0, 2 * math.pi); cr.fill()
    lay = c.image()
    hi = Cairo(W, H); hc = hi.ctx; hi.rgba((255, 255, 255, 60)); hc.set_line_width(2)
    img.alpha_composite(lay)


def page_oil():
    PAGE = "OIL"
    img = enclosure((168, 38, 34), "rust", seed=51)
    drips(img, 52, 26, 24, 14, W - 14)            # oil pouring over the top edge
    wells(img, used_slots(PAGE))
    box = box_row(2, 2, 3)
    x, y, w, h = box
    def can(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((14, 10, 10, 235)); rr(cr, x + 4, y + 4, w - 8, h - 8, 16); cr.fill()
        # A spinning oil-can drum (side view) with a lit window.
        dx, dy = x + 80, y + h / 2
        g = cairo.LinearGradient(dx - 50, 0, dx + 50, 0)
        for p, v in [(0, 0.35), (0.4, 0.85), (1, 0.3)]:
            g.add_color_stop_rgba(p, v, v * 0.95, v * 0.9, 1)
        cr.set_source(g); rr(cr, dx - 48, dy - 40, 96, 80, 14); cr.fill()
        c.rgba((255, 170, 60, 255) if lit else (70, 50, 30, 255)); cr.arc(dx, dy, 18, 0, 2 * math.pi); cr.fill()
        lay = c.image()
        if lit:
            halo = Image.new("RGBA", (W, H), (0, 0, 0, 0)); ImageDraw.Draw(halo).ellipse([dx - 40, dy - 40, dx + 40, dy + 40], fill=(255, 160, 50, 200))
            cv.alpha_composite(halo.filter(ImageFilter.GaussianBlur(14)))
        cv.alpha_composite(lay)
        glow_text(cv, (x + w / 2 + 50, y + h / 2), "OIL SLICK", font("Shrikhand-Regular.ttf", 60), (255, 180, 80), lit, blur_r=8)
    bake(img, box, can)
    # Static: oily drips under the footswitch row.
    drips(img, 53, 12, H - 40, 330, W - 20, (20, 14, 12))
    save(img, "bg_oil.png")
    lit_strip(PAGE, "glow_oil.png", box, can, "Oil On")
    if not FACE_MODE:
        for name, l1, l2, xcol, choice in [("oil_sync_note.png", "SYNCED", "to the MPC tempo", 2, "Sync"),
                                            ("oil_free_note.png", "FREE TIME", "set in ms", 3, "Free")]:
            f = Image.new("RGBA", (SLOT_W, SLOT_H), (0, 0, 0, 0))
            glow_text(f, (SLOT_W / 2, 40), l1, font("Shrikhand-Regular.ttf", 32), (255, 180, 80), True, blur_r=5)
            f.alpha_composite(text_layer(SLOT_W, SLOT_H, (SLOT_W / 2, 80), l2, font("Audiowide-Regular.ttf", 20), (255, 236, 220, 255), "mm"))
            save(f, name)
            add_art(PAGE, name, SLOT_X[xcol], SLOT_Y[0], SLOT_W, SLOT_H, visibleWhen={"param": "Oil Sync", "choice": choice})


# ================================================================================================ RIG

def page_rig():
    PAGE = "RIG"
    img = enclosure((26, 40, 36), "matte", seed=81, accent=(120, 230, 190), screws=True)
    # Tolex-style grain and a faint grille weave over the whole body.
    weave = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(weave)
    for x in range(30, W - 30, 9):
        d.line([(x, 24), (x, H - 24)], fill=(0, 0, 0, 26), width=1)
    for y in range(30, H - 30, 9):
        d.line([(24, y), (W - 24, y)], fill=(255, 255, 255, 10), width=1)
    img.alpha_composite(weave)
    wells(img, used_slots(PAGE), neon=(120, 230, 190))
    box = box_row(3, 2, 3)
    x, y, w, h = box
    def head(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((12, 16, 14, 235)); rr(cr, x + 4, y + 4, w - 8, h - 8, 16); cr.fill()
        # A small amp head: cream panel, dark grille, a row of tubes behind the grille.
        ax, ay, aw, ah = x + 18, y + 14, 250, h - 28
        c.rgba((44, 40, 36, 255)); rr(cr, ax, ay, aw, ah, 10); cr.fill()
        c.rgba((226, 214, 186, 255)); rr(cr, ax + 8, ay + ah - 26, aw - 16, 18, 4); cr.fill()
        for k in range(6):
            c.rgba((40, 36, 30, 255)); cr.arc(ax + 30 + k * 38, ay + ah - 17, 5, 0, 2 * math.pi); cr.fill()
        c.rgba((24, 22, 20, 255)); rr(cr, ax + 8, ay + 8, aw - 16, ah - 40, 6); cr.fill()
        cv.alpha_composite(c.image())
        for k in range(4):
            tube(cv, ax + 52 + k * 49, ay + 8 + (ah - 40) / 2, ah - 52, lit)
        glow_text(cv, (x + w - 150, y + h / 2), "RIG", font("Audiowide-Regular.ttf", 78), (140, 255, 210), lit, blur_r=12)
    bake(img, box, head)
    save(img, "bg_rig.png")
    lit_strip(PAGE, "glow_rig.png", box, head, "Rig On")


# ================================================================================================ SULK

def page_sulk():
    PAGE = "SULK"
    img = enclosure((196, 96, 128), "rust", seed=61, accent=(255, 120, 180))
    wells(img, used_slots(PAGE))
    box = box_row(3, 1, 3)
    x, y, w, h = box
    def vu(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((16, 12, 16, 240)); rr(cr, x + 4, y + 4, w - 8, h - 8, 16); cr.fill()
        mx, my, mw, mh = x + 18, y + 14, 250, h - 28
        c.rgba((250, 236, 200, 255) if lit else (150, 140, 120, 255)); rr(cr, mx, my, mw, mh, 8); cr.fill()
        # Scale arc + red zone.
        pcx, pcy, pr = mx + mw / 2, my + mh - 6, mh + 4
        c.rgba((40, 30, 30, 255)); cr.set_line_width(2)
        cr.arc(pcx, pcy, pr - 30, math.radians(-145), math.radians(-35)); cr.stroke()
        c.rgba((210, 40, 40, 255)); cr.set_line_width(5)
        cr.arc(pcx, pcy, pr - 30, math.radians(-62), math.radians(-35)); cr.stroke()
        for k in range(9):
            a = math.radians(-145 + k * 110 / 8)
            c.rgba((40, 30, 30, 255)); cr.set_line_width(2)
            cr.move_to(pcx + math.cos(a) * (pr - 36), pcy + math.sin(a) * (pr - 36))
            cr.line_to(pcx + math.cos(a) * (pr - 24), pcy + math.sin(a) * (pr - 24)); cr.stroke()
        # Needle: slumped when off, pinned to the red when on (it's in a bad mood).
        a = math.radians(-50 if lit else -138)
        c.rgba((20, 16, 16, 255)); cr.set_line_width(2.5)
        cr.move_to(pcx, pcy - 8); cr.line_to(pcx + math.cos(a) * (pr - 20), pcy + math.sin(a) * (pr - 20)); cr.stroke()
        cv.alpha_composite(c.image())
        cv.alpha_composite(text_layer(W, H, (mx + 34, my + mh - 16), "MOOD", font("Bungee-Regular.ttf", 16), (60, 40, 40, 255), "mm"))
        if lit:
            halo = Image.new("RGBA", (W, H), (0, 0, 0, 0)); ImageDraw.Draw(halo).rounded_rectangle([mx, my, mx + mw, my + mh], 8, fill=(255, 200, 120, 120))
            cv.alpha_composite(halo.filter(ImageFilter.GaussianBlur(12)))
        glow_text(cv, (x + 300 + (w - 300) / 2, y + h / 2), "SULK", font("Monoton-Regular.ttf", 84), (255, 110, 170), lit, blur_r=10)
    bake(img, box, vu)
    save(img, "bg_sulk.png")
    lit_strip(PAGE, "glow_sulk.png", box, vu, "Sulk On")


# ================================================================================================ COLLAPSAR

def tube(cv, cx, cy, hgt, lit):
    c = Cairo(W, H); cr = c.ctx
    wdt = hgt * 0.42
    # Base.
    c.rgba((30, 26, 30, 255)); rr(cr, cx - wdt * 0.62, cy + hgt * 0.32, wdt * 1.24, hgt * 0.2, 6); cr.fill()
    # Glass envelope.
    g = cairo.LinearGradient(cx - wdt / 2, 0, cx + wdt / 2, 0)
    g.add_color_stop_rgba(0, 0.7, 0.75, 0.85, 0.35); g.add_color_stop_rgba(0.3, 1, 1, 1, 0.45); g.add_color_stop_rgba(1, 0.5, 0.55, 0.65, 0.3)
    cr.set_source(g); rr(cr, cx - wdt / 2, cy - hgt * 0.5, wdt, hgt * 0.84, wdt * 0.48); cr.fill()
    # Filament / plates.
    c.rgba((255, 140, 40, 255) if lit else (90, 70, 60, 255)); cr.set_line_width(3)
    for k in (-1, 0, 1):
        cr.move_to(cx + k * wdt * 0.18, cy + hgt * 0.25); cr.line_to(cx + k * wdt * 0.18, cy - hgt * 0.2); cr.stroke()
    lay = c.image()
    if lit:
        halo = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        ImageDraw.Draw(halo).ellipse([cx - wdt, cy - hgt * 0.4, cx + wdt, cy + hgt * 0.4], fill=(255, 120, 30, 190))
        cv.alpha_composite(halo.filter(ImageFilter.GaussianBlur(hgt * 0.18)))
    cv.alpha_composite(lay)


def starfield(img, seed, n=420):
    rnd = random.Random(seed)
    lay = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(lay)
    for _ in range(n):
        x, y = rnd.uniform(10, W - 10), rnd.uniform(10, H - 10); r = rnd.choice([0.6, 0.8, 1.0, 1.4, 2.0])
        d.ellipse([x - r, y - r, x + r, y + r], fill=(255, 255, 255, rnd.randint(90, 230)))
    img.alpha_composite(glow(lay, 2, 1.2)); img.alpha_composite(lay)


def page_collapsr():
    PAGE = "COLLAPSR"
    img = enclosure((40, 30, 86), "sparkle", seed=71, accent=(180, 120, 255))
    # A nebula glow and stars on the dark body.
    neb = colorize(fbm(W, H, 160, 5, 72), [(0, (0, 0, 0)), (0.55, (0, 0, 0)), (0.75, (120, 50, 200)), (1, (255, 120, 200))])
    na = np.clip((fbm(W, H, 160, 5, 72) - 0.5) * 2.0, 0, 0.7)
    img.alpha_composite(to_img(neb, na * rounded_mask_arr()))
    starfield(img, 73)
    wells(img, used_slots(PAGE), neon=(170, 110, 255))
    tbox = box_row(2, 2, 3)
    x, y, w, h = tbox
    def title(cv, lit):
        glow_text(cv, (x + w / 2, y + h / 2), "COLLAPSAR", font("Audiowide-Regular.ttf", 66), (190, 140, 255), lit, blur_r=12)
    bbox = box_row(3, 1, 3)
    bx, by, bw, bh = bbox
    def tubes(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((14, 10, 26, 220)); rr(cr, bx + 4, by + 4, bw - 8, bh - 8, 16); cr.fill()
        cv.alpha_composite(c.image())
        for k in range(5):
            tube(cv, bx + 110 + k * (bw - 220) / 4, by + bh / 2 + 4, bh - 20, lit)
    bake(img, tbox, title); bake(img, bbox, tubes)
    save(img, "bg_collapsr.png")
    lit_strip(PAGE, "glow_collapsr_title.png", tbox, title, "Collapsar On")
    lit_strip(PAGE, "glow_collapsr_tubes.png", bbox, tubes, "Collapsar On")


def rounded_mask_arr():
    return np.asarray(rounded_mask(W, H, BODY, RADIUS), np.float32) / 255.0


# ================================================================================================ ECLIPSE

def page_eclipse():
    PAGE = "ECLIPSE"
    dark = enclosure((14, 14, 22), "chrome", seed=81)
    light = enclosure((240, 240, 250), "chrome", seed=82)
    # Split diagonally: the dark half on the left, the light half on the right.
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    t = np.clip((xx - (W * 0.5 + (yy - H / 2) * 0.35)) / 40.0 + 0.5, 0, 1)
    da, la = np.asarray(dark, np.float32), np.asarray(light, np.float32)
    da = da.copy(); da[..., :3] *= 0.38                      # the eclipsed half
    mixed = da * (1 - t[..., None]) + la * t[..., None]
    img = Image.fromarray(mixed.astype(np.uint8), "RGBA")
    wells(img, used_slots(PAGE), rim=(255, 255, 255, 90))
    box = box_row(3, 3, 3)
    x, y, w, h = box
    def orb(cv, lit):
        c = Cairo(W, H); cr = c.ctx
        c.rgba((10, 10, 14, 240)); rr(cr, x + 4, y + 4, w - 8, h - 8, 16); cr.fill()
        cv.alpha_composite(c.image())
        ox, oy, r = x + 64, y + h / 2, 34
        if lit:
            halo = Image.new("RGBA", (W, H), (0, 0, 0, 0))
            ImageDraw.Draw(halo).ellipse([ox - r * 1.9, oy - r * 1.9, ox + r * 1.9, oy + r * 1.9], fill=(255, 210, 140, 220))
            cv.alpha_composite(halo.filter(ImageFilter.GaussianBlur(14)))
            ring = Image.new("RGBA", (W, H), (0, 0, 0, 0))
            ImageDraw.Draw(ring).ellipse([ox - r - 4, oy - r - 4, ox + r + 4, oy + r + 4], outline=(255, 240, 210, 255), width=4)
            cv.alpha_composite(glow(ring, 4, 1.5)); cv.alpha_composite(ring)
        m = Cairo(W, H); mc = m.ctx; m.rgba((6, 6, 8, 255)); mc.arc(ox, oy, r, 0, 2 * math.pi); mc.fill()
        cv.alpha_composite(m.image())
        glow_text(cv, (x + 196, y + h / 2), "ECLIPSE", font("Orbitron-VF.ttf", 24), (255, 230, 190), lit, blur_r=6)
    bake(img, box, orb)
    save(img, "bg_eclipse.png")
    lit_strip(PAGE, "glow_eclipse.png", box, orb, "Eclipse On")


# ================================================================================================ BOARD

MINI_W, MINI_H = 278, 293
SPLIT = 166                       # top piece / footswitch piece (the row 2 and row 4 Q-Link rectangles start here)
MINI = [  # key, page bg, title, font, size, title colour, LED colour, face focus x
    ("speck", "speck", "SPECK", "VT323-Regular.ttf", 46, (40, 30, 10), (90, 255, 140), 0.92, (240, 200, 60)),
    ("prism", "prism", "PRISM", "Bungee-Regular.ttf", 34, (255, 230, 200), (255, 150, 60), 1.0, None),
    ("violet", "violet", "Violet", "Pacifico-Regular.ttf", 38, (255, 150, 230), (255, 120, 220), 0.5, None),
    ("quark", "quark", "QUARK", "Orbitron-VF.ttf", 36, (130, 255, 255), (80, 230, 255), 0.5, None),
    ("oil", "oil", "OIL SLICK", "Shrikhand-Regular.ttf", 32, (255, 190, 90), (255, 170, 60), 0.85, None),
    ("sulk", "sulk", "SULK", "Monoton-Regular.ttf", 44, (255, 130, 180), (255, 80, 150), 0.3, None),
    ("collapsr", "collapsr", "COLLAPSAR", "Audiowide-Regular.ttf", 28, (200, 160, 255), (180, 110, 255), 0.75, None),
    ("eclipse", "eclipse", "ECLIPSE", "Orbitron-VF.ttf", 32, (255, 230, 190), (255, 210, 140), 1.0, None),
]


def led(img, cx, cy, colour, lit, r=9):
    c = Cairo(img.width, img.height); cr = c.ctx
    c.rgba((10, 10, 12, 255)); cr.arc(cx, cy, r + 3, 0, 2 * math.pi); cr.fill()
    if lit:
        g = cairo.RadialGradient(cx - r * 0.3, cy - r * 0.3, 1, cx, cy, r)
        g.add_color_stop_rgba(0, 1, 1, 1, 1)
        g.add_color_stop_rgba(0.35, colour[0] / 255, colour[1] / 255, colour[2] / 255, 1)
        g.add_color_stop_rgba(1, colour[0] / 400, colour[1] / 400, colour[2] / 400, 1)
        cr.set_source(g)
        hl = Image.new("RGBA", img.size, (0, 0, 0, 0))
        ImageDraw.Draw(hl).ellipse([cx - r * 2.6, cy - r * 2.6, cx + r * 2.6, cy + r * 2.6], fill=colour + (200,))
        img.alpha_composite(hl.filter(ImageFilter.GaussianBlur(r * 1.2)))
    else:
        c.rgba((colour[0] // 5 + 20, colour[1] // 5 + 20, colour[2] // 5 + 20, 255))
    cr.arc(cx, cy, r, 0, 2 * math.pi); cr.fill()
    img.alpha_composite(c.image())


def mini_pedal(spec, lit):
    key, pg, title, fnt, size, tcol, lcol, fx, band = spec
    face_src = Image.open(os.path.join(FACES, "face_" + pg + ".png")).convert("RGBA")
    out = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0))
    bx, by, bw, bh = 6, 4, MINI_W - 12, MINI_H - 10
    sh = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0))
    ImageDraw.Draw(sh).rounded_rectangle([bx + 3, by + 6, bx + bw + 3, by + bh + 6], 22, fill=(0, 0, 0, 210))
    out.alpha_composite(sh.filter(ImageFilter.GaussianBlur(5)))
    s = max(bw / face_src.width, bh / face_src.height)
    rsz = face_src.resize((int(face_src.width * s) + 1, int(face_src.height * s) + 1), Image.LANCZOS)
    ox = int((rsz.width - bw) * fx)
    face = rsz.crop((ox, 0, ox + bw, bh))
    if not lit:
        face = Image.alpha_composite(face, Image.new("RGBA", face.size, (0, 0, 0, 70)))
    out.paste(face, (bx, by), rounded_mask(bw, bh, (0, 0, bw - 1, bh - 1), 20))
    ed = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0)); d = ImageDraw.Draw(ed)
    d.rounded_rectangle([bx, by, bx + bw, by + bh], 20, outline=(0, 0, 0, 230), width=2)
    d.rounded_rectangle([bx + 2, by + 2, bx + bw - 2, by + bh - 2], 18, outline=(255, 255, 255, 60), width=2)
    if lit:
        rim = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0))
        ImageDraw.Draw(rim).rounded_rectangle([bx - 1, by - 1, bx + bw + 1, by + bh + 1], 21, outline=lcol + (255,), width=4)
        out.alpha_composite(rim.filter(ImageFilter.GaussianBlur(5))); out.alpha_composite(rim)
    out.alpha_composite(ed)
    # Name plate + LED.
    pl = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0))
    ImageDraw.Draw(pl).rounded_rectangle([bx + 12, 18, bx + bw - 12, 76], 12, fill=(10, 8, 14, 215), outline=(255, 255, 255, 40), width=1)
    out.alpha_composite(pl)
    glow_text(out, (MINI_W / 2, 47), title, font(fnt, size), tcol, True, blur_r=4)
    led(out, MINI_W / 2, 112, lcol, lit, 9)
    # Footswitch plate behind the switch widget.
    fs = Image.new("RGBA", (MINI_W, MINI_H), (0, 0, 0, 0))
    ImageDraw.Draw(fs).rounded_rectangle([10, SPLIT + 2, MINI_W - 10, MINI_H - 12], 14, fill=(12, 10, 16, 255), outline=(255, 255, 255, 50), width=2)
    out.alpha_composite(fs)
    return out


def page_board():
    global FACE_MODE
    FACE_MODE = True
    for k in ["speck", "prism", "violet", "quark", "oil", "sulk", "collapsr", "eclipse"]:
        PAGES[k]()
    FACE_MODE = False
    PAGE = "BOARD"
    # Pedalboard: dark ribbed board with velcro and patch cables.
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    rib = 0.5 + 0.5 * np.sin(yy / 5.0)
    tone = 26 + 10 * rib + 10 * fbm(W, H, 1.6, 2, 901) + 8 * fbm(W, H, 90, 3, 902)
    img = to_img(np.dstack([tone * 0.92, tone * 0.9, tone * 1.05]))
    c = Cairo(W, H); cr = c.ctx; cr.set_line_cap(cairo.LINE_CAP_ROUND)
    cables = [((301, 110), (343, 110), (322, 60), (322, 160)), ((621, 110), (663, 110), (642, 160), (642, 60)),
              ((941, 110), (983, 110), (962, 60), (962, 160)),
              ((301, 420), (343, 420), (322, 370), (322, 470)), ((621, 420), (663, 420), (642, 470), (642, 370)),
              ((941, 420), (983, 420), (962, 370), (962, 470))]
    cols = [(255, 120, 200), (140, 120, 255), (90, 220, 255), (255, 120, 200), (140, 120, 255), (90, 220, 255)]
    for ((x0, y0), (x1, y1), (ax, ay), (bx, by)), col in zip(cables, cols):
        for wdt, colr, off in [(13, (0, 0, 0, 200), 3), (10, col + (255,), 0)]:
            c.rgba(colr); cr.set_line_width(wdt)
            cr.move_to(x0 + off, y0 + off); cr.curve_to(ax + off, ay + off, bx + off, by + off, x1 + off, y1 + off); cr.stroke()
    img.alpha_composite(c.image())
    save(img, "bg_board.png")
    for i, spec in enumerate(MINI):
        col, rowA = i % 4, i // 4
        x = SLOT_X[col]
        y0 = 20 if rowA == 0 else 321
        param = [p["param"] for p in next(p for p in UI["pages"] if p["name"] == "BOARD")["controls"] if p != "empty"][i]
        frames = [mini_pedal(spec, False), mini_pedal(spec, True)]
        top = [f.crop((0, 0, MINI_W, SPLIT)) for f in frames]
        bot = [f.crop((0, SPLIT, MINI_W, MINI_H)) for f in frames]
        save(film_strip(top), f"mini_{spec[0]}_top.png"); save(film_strip(bot), f"mini_{spec[0]}_fs.png")
        add_art(PAGE, f"mini_{spec[0]}_top.png", x, y0, MINI_W, SPLIT, param=param, frames=2)
        add_art(PAGE, f"mini_{spec[0]}_fs.png", x, y0 + SPLIT, MINI_W, MINI_H - SPLIT, param=param, frames=2)


# ================================================================================================ OUTPUT

def page_output():
    PAGE = "OUTPUT"
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    haze = fbm(W, H, 260, 4, 991)
    t = np.clip(xx / W * 0.7 + haze * 0.6 - 0.1, 0, 1)
    rgb = colorize(t, [(0, (40, 20, 70)), (0.35, (140, 60, 150)), (0.6, (240, 130, 180)), (0.8, (150, 170, 255)), (1, (60, 40, 110))])
    rgb *= (0.55 + 0.45 * (yy / H))[..., None]
    img = to_img(rgb)
    rnd = random.Random(992)
    bok = Image.new("RGBA", (W, H), (0, 0, 0, 0)); d = ImageDraw.Draw(bok)
    for _ in range(60):
        x, y, r = rnd.uniform(0, W), rnd.uniform(140, H), rnd.uniform(8, 46)
        d.ellipse([x - r, y - r, x + r, y + r], fill=(255, 230, 255, rnd.randint(20, 70)))
    img.alpha_composite(bok.filter(ImageFilter.GaussianBlur(3)))
    wells(img, used_slots(PAGE))
    glow_text(img, (W / 2, 330), "Shoegaze Board", font("Pacifico-Regular.ttf", 110), (255, 170, 230), True, blur_r=16)
    img.alpha_composite(text_layer(W, H, (W / 2, 450), "E C H O S C A P E", font("Audiowide-Regular.ttf", 34), (255, 245, 255, 235), "mm"))
    img.alpha_composite(text_layer(W, H, (W / 2, 500), "speck · prism · violet · quark · oil slick · sulk · collapsar · eclipse · rig",
                                   font("Audiowide-Regular.ttf", 22), (255, 235, 250, 210), "mm"))
    save(img, "bg_output.png")


PAGES = {"speck": page_speck, "prism": page_prism, "violet": page_violet, "quark": page_quark, "oil": page_oil,
         "sulk": page_sulk, "collapsr": page_collapsr, "eclipse": page_eclipse, "board": page_board, "rig": page_rig, "output": page_output}


def write_ui_art():
    ui = json.load(open(os.path.join(HERE, "ui.json")))
    for pg in ui["pages"]:
        if pg["name"] in ART:
            pg["art"] = ART[pg["name"]]
    json.dump(ui, open(os.path.join(HERE, "ui.json"), "w"), indent=1)


if __name__ == "__main__":
    os.makedirs(ASSETS, exist_ok=True)
    which = sys.argv[1:] or list(PAGES)
    for k in which:
        PAGES[k]()
    if not FACE_MODE:
        write_ui_art()
