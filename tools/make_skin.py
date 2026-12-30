#!/usr/bin/env python3
"""Hivez skin: a full software panel drawn from code (cool grey-blue surround, charcoal window, thin light rules,
white type, one coral red). Writes the Plugin Skins folder (TUI.json, Q-Links.json, every PNG) and screen previews.

  MAIN   the comb ridges (follow Pitch), eight-bar rows of the combs, four Q-Link columns in titled boxes, the morph pad.
  COMBS  interval and level of the eight combs as draggable bars, with the two eight-bar rows.
  STEPS  their decays and the eight step notes, the same way.
  MORPH  the big pad with store and roll at its corners, the path, the drift and the locks.
  MORE   the sequence, the drift, the output switches.
  BENT   the circuit-bent board (tools/bent_board.py + tools/bent_spec.py).

Usage:  make_skin.py <build/params.json> <out skins dir> [--preview <dir>]
MIT, (c) 2026 GreasyCratez.
"""
import argparse
import json
import math
import os
import shutil
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.environ.get("MPC_SDK") or os.path.join(HERE, "..", "..", ".."), "tools"))
sys.path.insert(0, HERE)
from gen_ui import (Obj, obj, dump_json, entry, component_definition, action, button_data, knob_filmstrip_data,  # noqa: E402
                    knob_overlay_data, overlay_component)
import bent_board  # noqa: E402
import bent_spec  # noqa: E402
import gc_mark  # noqa: E402

W, H, S = 1280, 628, 3

SURROUND = (143, 156, 174)
GRID = (131, 144, 164)
WINDOW = (22, 26, 32)
PANEL = (31, 36, 44)
EDGE = (62, 70, 84)
INSET = (20, 24, 30)
WHITE = (236, 238, 242)
SOFT = (172, 179, 192)
DIM = (118, 126, 142)
TRACK = (76, 84, 100)
RED = (214, 58, 80)
RED_DK = (120, 40, 56)
BAR = (158, 162, 172)
BAR1 = (220, 223, 231)
SEL = (224, 227, 233)
INK = (22, 26, 32)

P, NAMES, KIND, CHOICES = {}, [], {}, {}
DEF, TXT = {}, {}


def load(path):
    with open(path, encoding="utf-8") as f:
        for i, p in enumerate(json.load(f)["params"]):
            n = p["name"]
            P[n] = i
            NAMES.append(n)
            KIND[n] = p["kind"]
            DEF[n], TXT[n] = float(p["default"]), p["display"]
            if p["kind"] == "choice":
                CHOICES[n] = p["choices"]


def handle(name):
    return "Parameter %d" % P[name]


def slug(name):
    return name.lower().replace(" ", "_").replace("/", "_")


def rect(*v):
    return " ".join(str(int(round(x))) for x in v)


FONTS = {"black": "TitilliumWeb-Black.ttf", "bold": "TitilliumWeb-Bold.ttf", "semi": "BarlowSemiCondensed-SemiBold.ttf",
         "med": "BarlowSemiCondensed-Medium.ttf"}


def font(size, weight="semi"):
    return ImageFont.truetype(os.path.join(HERE, "fonts", FONTS[weight]), int(round(size)))


# ---- drawing helpers (everything at S times, then scaled down) ----------------------------------------------------------
class Canvas:
    def __init__(self, w, h, fill=(0, 0, 0, 0)):
        self.w, self.h = w, h
        self.im = Image.new("RGBA", (w * S, h * S), fill)
        self.d = ImageDraw.Draw(self.im)

    def box(self, x, y, w, h, fill=None, edge=None, r=6, width=1.0):
        self.d.rounded_rectangle([x * S, y * S, (x + w) * S - 1, (y + h) * S - 1], r * S, fill=fill, outline=edge,
                                 width=max(1, int(round(width * S))))

    def rect(self, x0, y0, x1, y1, fill):
        self.d.rectangle([x0 * S, y0 * S, x1 * S - 1, max(y0 * S, y1 * S - 1)], fill=fill)

    def line(self, pts, fill, width=1.0, joint="curve"):
        self.d.line([(x * S, y * S) for x, y in pts], fill=fill, width=max(1, int(round(width * S))), joint=joint)

    def poly(self, pts, fill):
        self.d.polygon([(x * S, y * S) for x, y in pts], fill=fill)

    def dot(self, x, y, r, fill=None, edge=None, width=1.0):
        self.d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=fill, outline=edge, width=max(1, int(round(width * S))))

    def arc(self, x, y, r, a0, a1, fill, width):
        self.d.arc([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], a0, a1, fill=fill, width=int(round(width * S)))

    def text(self, x, y, s, size, col=WHITE, anchor="mm", weight="semi", track=0.0):
        f = font(size * S, weight)
        if not track:
            self.d.text((x * S, y * S), s, font=f, fill=col, anchor=anchor)
            return f.getlength(s) / S
        total = sum(f.getlength(c) for c in s) / S + track * (len(s) - 1)
        x -= {"m": total / 2, "l": 0, "r": total}[anchor[0]]
        for c in s:
            self.d.text((x * S, y * S), c, font=f, fill=col, anchor="l" + anchor[1])
            x += f.getlength(c) / S + track
        return total

    def out(self):
        return self.im.resize((self.w, self.h), Image.LANCZOS)


def filmstrip(w, h, n, draw):
    strip = Image.new("RGBA", (w, h * n))
    for k in range(n):
        c = Canvas(w, h)
        draw(c, k / (n - 1) if n > 1 else 0.0, k)
        strip.paste(c.out(), (0, k * h))
    return strip


ASSETS, DEFS = {}, {}


def asset(name, make):
    if name not in ASSETS:
        ASSETS[name] = make()
    return name


# ---- knobs: a thick open ring, the white arc up to the value, a short line inside ----------------------------------------
KS, KF = 64, 65


def knob_strip(n=KS):
    def draw(c, v, k):
        a = 135 + 270 * v
        u = n / 64
        m = n / 2
        c.arc(m, m, 29 * u, 135, 405, TRACK, 5 * u)
        if v > .004:
            c.arc(m, m, 29 * u, 135, a, WHITE, 5 * u)
        r = math.radians(a)
        end = (m + 20 * u * math.cos(r), m + 20 * u * math.sin(r))
        c.line([(m + 6 * u * math.cos(r), m + 6 * u * math.sin(r)), end], WHITE, 4 * u)
        c.dot(end[0], end[1], 2 * u, WHITE)
    return filmstrip(n, n, KF, draw)


# ---- bars --------------------------------------------------------------------------------------------------------------
def draw_bar(c, x, y, w, h, v, bipolar, first):
    """One comb's bar, like the panel's rows: a dark slot, a pale block, the first one brighter in a red frame."""
    col = BAR1 if first else BAR
    c.box(x, y, w, h, INSET, None, 0)
    if bipolar:
        d = (v - .5) * 2
        d = math.copysign(math.sqrt(abs(d)), d)
        mid = y + h / 2
        end = mid - d * (h / 2 - 4)
        c.rect(x + 2, min(mid, end), x + w - 2, max(mid, end), col)
        c.rect(x, mid - 1, x + w, mid + 1, BAR1 if first else BAR)
    else:
        top = y + h - 3 - (h - 6) * v
        c.rect(x + 2, min(top, y + h - 5), x + w - 2, y + h - 2, col)
    if first:
        c.box(x, y, w, h, None, RED, 0, 1.6)
    else:
        c.box(x, y, w, h, None, (40, 46, 56), 0, 1)


def bar_strip(w, h, frames, bipolar, first):
    return filmstrip(w, h, frames, lambda c, v, k: draw_bar(c, 0, 0, w, h, v, bipolar, first))


def bar_asset(w, h, frames, bipolar, first):
    name = "bar_%dx%d_%d%s%s.png" % (w, h, frames, "_bi" if bipolar else "", "_1" if first else "")
    return asset(name, lambda: bar_strip(w, h, frames, bipolar, first))


# ---- the ridges: eight comb responses receding, the first one red in front -----------------------------------------------
RW, RH, RN = 424, 214, 15          # the moving stack only; its scale is printed on the page
F_LO, F_HI = 45.0, 18000.0


def response(pitch_hz, x, span):
    f = F_LO * (F_HI / F_LO) ** (x / span)
    g = .86
    cycles = f / pitch_hz
    mag = (1 - g) / math.sqrt(1 - 2 * g * math.cos(2 * math.pi * cycles) + g * g)
    return .12 + .88 * mag ** 1.1


def ridge_curve(pitch_hz, span, height):
    """The top line of one ridge: the highest point of each half pixel; where the teeth are too close to see, a flat top."""
    pts = []
    step = .5
    x = 0.0
    while x <= span + 1e-6:
        f = F_LO * (F_HI / F_LO) ** (x / span)
        gap = span * math.log(1 + pitch_hz / f) / math.log(F_HI / F_LO)      # pixels between two teeth
        if gap < 2.2:
            y = .86
        else:
            y = max(response(pitch_hz, x + step * j / 8, span) for j in range(8))
        pts.append((x, y * height))
        x += step
    return pts


def ridge_frame(c, v, k):
    hz = 20 * 400 ** v
    span, height, dx, dy = 300, 90, 17, 17
    x0, y0 = 2, RH - 2
    for i in range(7, -1, -1):
        bx, by = x0 + i * dx, y0 - i * dy
        hzi = hz * (1 + .006 * i)
        curve = ridge_curve(hzi, span, height)
        top = [(bx + x, by - y) for x, y in curve]
        shape = top + [(bx + span, by), (bx, by)]
        layer = Image.new("RGBA", c.im.size, (0, 0, 0, 0))
        ld = ImageDraw.Draw(layer)
        if i:
            shade = 92 - i * 4
            ld.polygon([(x * S, y * S) for x, y in shape], fill=(shade, shade + 8, shade + 24, 150))
        else:
            ld.polygon([(x * S, y * S) for x, y in shape], fill=(196, 52, 72, 190))
        c.im.alpha_composite(layer)
        c.d = ImageDraw.Draw(c.im)
        line = (232, 72, 90) if i == 0 else (236 - i * 8, 238 - i * 8, 244 - i * 6)
        c.line(top + [(bx + span, by)], line, 2.0 if i == 0 else 1.2)
        c.line([(bx, by), (bx + span, by)], (232, 72, 90) if i == 0 else (96, 104, 120), 1.4 if i == 0 else .8)


# ---- the pad: fine dots, the drift path, the corner letters --------------------------------------------------------------
def path_at(k, t):
    """The plugin's own drift paths (src/Hivez.cpp pathAt), points in -1..1."""
    a = 2 * math.pi * t
    tri = 1 - 4 * abs(t - .5)
    lerp = lambda p, q, f: p + (q - p) * f  # noqa: E731
    if k == 0:
        x, y = math.cos(a), math.sin(a)
    elif k == 1:
        x, y = math.sin(a), math.sin(2 * a) * .8
    elif k == 2:
        x, y = math.cos(a) * math.cos(2 * a), math.sin(a) * math.cos(2 * a)
    elif k == 3:
        i = min(5, int(t * 6))
        f = t * 6 - i
        a0, a1 = math.pi / 3 * i, math.pi / 3 * (i + 1)
        x, y = lerp(math.cos(a0), math.cos(a1), f), lerp(math.sin(a0), math.sin(a1), f)
    elif k == 4:
        x = .85 * math.sin(a) + .12 * math.sin(14 * a) * max(0, math.cos(a))
        y = .85 * math.sin(2 * a) * .7 + .1 * math.sin(a)
    elif k == 5:
        r = .15 + .85 * (1 - abs(2 * t - 1))
        x, y = r * math.cos(4 * a), r * math.sin(4 * a)
    elif k == 6:
        x, y = math.sin(a), .6 * math.cos(2 * a) - .3
    elif k == 7:
        u = t * 4
        i = min(3, int(u))
        f = u - i
        cx, cy = (-1, 1, 1, -1, -1), (1, 1, -1, -1, 1)
        x, y = lerp(cx[i], cx[i + 1], f), lerp(cy[i], cy[i + 1], f)
    elif k == 8:
        u = t * 6
        x, y = tri, (1 - 4 * abs((u - math.floor(u)) - .5)) * .8
    elif k == 9:
        x, y = math.sin(3 * a), math.sin(2 * a + .9)
    elif k == 10:
        x, y = .6 * math.cos(2 * a) + .4 * math.cos(3 * a), .6 * math.sin(2 * a) - .4 * math.sin(3 * a)
    else:
        x, y = .6 * math.sin(a) + .4 * math.sin(5 * a + 1), .6 * math.sin(2 * a + 2) + .4 * math.sin(3 * a)
    return max(-1, min(1, x)), max(-1, min(1, y))


def path_points(k, n, m):
    pts = []
    for i in range(721):
        x, y = path_at(k, i / 720)
        pts.append((n / 2 + x * (n / 2 - m), n / 2 - y * (n / 2 - m)))
    return pts


def draw_pad(c, ox, oy, n):
    """What never moves on a pad: the box, the dots, the crossing loops, the corner letters."""
    c.box(ox, oy, n, n, INSET, EDGE, 4, 1.2)
    step = n / 16
    for i in range(1, 16):
        for j in range(1, 16):
            c.dot(ox + i * step, oy + j * step, 1.1, (58, 66, 80))
    m = n * .045
    for ph in (0.0, math.pi / 2):                              # the crossing loops printed on the pad
        loops = [(ox + n / 2 + (n / 2 - m) * math.sin(2 * a + ph), oy + n / 2 - (n / 2 - m) * math.sin(3 * a))
                 for a in (2 * math.pi * i / 480 for i in range(481))]
        c.line(loops, (84, 92, 108), 1.2)


def draw_letters(c, ox, oy, n):
    for t, x, y, a in (("A", 8, 6, "la"), ("B", n - 8, 6, "ra"), ("C", 8, n - 6, "ld"), ("D", n - 8, n - 6, "rd")):
        bx, by = x if a[0] == "l" else x - 24, y if a[1] == "a" else y - 30
        c.rect(ox + bx - 4, oy + by - 2, ox + bx + 28, oy + by + 32, INSET)          # the loops stop short of the letter
        c.text(ox + x, oy + y, t, 22, SOFT, a)


def pad_strip(n):
    def draw(c, v, k):
        draw_pad(c, 0, 0, n)
        c.line(path_points(k, n, n * .045), (190, 196, 210), 2.2)
        draw_letters(c, 0, 0, n)
    return filmstrip(n, n, 12, draw)


def path_strip(n):
    """The chosen path alone, small."""
    def draw(c, v, k):
        c.box(0, 0, n, n, INSET, EDGE, 4, 1.2)
        c.line(path_points(k, n, 9), (190, 196, 210), 2.2)
    return filmstrip(n, n, 12, draw)


PUCK = 56


def puck():
    c = Canvas(PUCK, PUCK)
    c.dot(28, 28, 22, (236, 238, 242, 60))
    c.dot(28, 28, 15, INSET, WHITE, 3.5)
    c.dot(28, 28, 6.5, WHITE)
    return c.out()


# ---- keys --------------------------------------------------------------------------------------------------------------
def icon_dice(c, x, y, r, col):
    pts = [(x, y - r), (x + r * .9, y - r * .5), (x + r * .9, y + r * .5), (x, y + r), (x - r * .9, y + r * .5), (x - r * .9, y - r * .5)]
    c.line(pts + pts[:2], col, 1.8)
    c.line([pts[5], (x, y), pts[1]], col, 1.8)
    c.line([(x, y), (x, y + r)], col, 1.8)
    for px, py in ((x, y - r * .5), (x - r * .45, y + r * .25), (x + r * .3, y + r * .45), (x + r * .6, y)):
        c.dot(px, py, 1.7, col)


def icon_disk(c, x, y, r, col):
    c.line([(x - r, y - r), (x + r * .55, y - r), (x + r, y - r * .55), (x + r, y + r), (x - r, y + r), (x - r, y - r), (x, y - r)], col, 1.8)
    c.box(x - r * .55, y - r, r, r * .65, None, col, 1, 1.6)
    c.box(x - r * .65, y + r * .1, r * 1.3, r * .9, None, col, 1, 1.6)


def icon_lock(c, x, y, col, shut):
    c.arc(x if shut else x + 4, y - 5, 7, 180, 360, col, 2.4)
    c.line([((x if shut else x + 4) - 7, y - 5), ((x if shut else x + 4) - 7, y - (1 if shut else 5))], col, 2.4)
    c.line([((x if shut else x + 4) + 7, y - 5), ((x if shut else x + 4) + 7, y - (1 if shut else -0))], col, 2.4)
    c.box(x - 11, y - 1, 22, 16, col if shut else None, col, 2, 2)


def key_image(w, h, text, on, icon=None, size=22):
    """A software button: dark with a thin rule at rest, pale with dark type when on."""
    c = Canvas(w, h)
    ink = INK if on else WHITE
    c.box(1, 1, w - 2, h - 2, SEL if on else (36, 42, 52), None if on else EDGE, 6, 1.2)
    f = font(size * S)
    tw = f.getlength(text) / S if text else 0
    if icon in ("dice", "disk"):
        x = (w - tw - 26) / 2
        (icon_dice if icon == "dice" else icon_disk)(c, x + 9, h / 2, 10, ink)
        c.text(x + 26, h / 2, text, size, ink, "lm")
    elif icon == "lock":
        x = (w - tw - 34) / 2
        icon_lock(c, x + 12, h / 2 - 1, ink, on)
        c.text(x + 34, h / 2, text, size, ink, "lm")
    else:
        c.text(w / 2, h / 2, text, size, ink)
    return c.out()


# ---- pages -------------------------------------------------------------------------------------------------------------
TOUCH = []


def value_label(bounds, height=31.0, just="horizontallyCentred verticallyCentred", col=WHITE, name="value"):
    style = obj(("version", 1), ("font", obj(("version", 1), ("name", "Titillium Web"), ("style", "SemiBold"), ("height", height))),
                ("colour", "ff%02x%02x%02x" % col), ("justification", just), ("case", "Original"))
    return entry(name, "Label", obj(("version", 1), ("textStyle", style), ("type", "Value"), ("handleName", "Data")), bounds, "No", "Show", "Always")


def focus(w, h):
    return entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "10ffffff"), ("outlineColour", "ffd63a50"),
                                       ("backgroundInset", 1.0), ("outlineThickness", 2.0)), rect(0, 0, w, h), "No", "Show", "WhenFocussed")


def acts():
    return [action("Mouse Down", "Q-Link", "Data", ""), action("Double Click", "Show Overlay", "Data", "knob overlay"),
            action("Enter Pressed", "Show Overlay", "Data", "knob overlay")]


class Page:
    def __init__(self, name, sub):
        self.name, self.kids, self.groups, self.boxes, self.fg_ops = name, [], [], [], []
        self.bg = Canvas(W, H, SURROUND + (255,))
        c = self.bg
        for x in range(0, W, 40):
            c.line([(x, 0), (x, H)], GRID, 1)
        for y in range(0, H, 40):
            c.line([(0, y), (W, y)], GRID, 1)
        c.box(8, 4, 1264, 620, WINDOW, (12, 15, 20), 8, 1.5)
        n = c.text(22, 27, "HIVEZ", 36, WHITE, "lm", "black")
        c.text(36 + n, 30, "EIGHT TUNED COMBS", 20, SOFT, "lm", "med", 1.0)
        self.mark = (228 + int(n), 10)
        fx = 560
        c.box(fx, 10, 702, 36, PANEL, EDGE, 6, 1.2)
        c.text(fx + 351, 28, sub, 20, WHITE)

    def panel(self, x, y, w, h, title=None, fill=PANEL):
        self.bg.box(x, y, w, h, fill, EDGE, 6, 1.2)
        if title:
            self.bg.text(x + 10, y + 14, title, 20, WHITE, "lm", "bold")

    def add(self, name, kind, data, bounds, accepts="No", invalid="Show", remap=None):
        self.kids.append(entry(name, kind, data, bounds, accepts, invalid, "Always", remap=remap or []))

    def fg(self, im, x, y):
        self.fg_ops.append(("im", im, (int(x), int(y))))

    def picture(self, name, image, frames, param, x, y, w, h):
        self.add(name, "Image", Obj([("version", 2), ("imageType", "FilmStrip"), ("colour", "0"), ("image", image),
                                     ("numFrames", frames), ("handleName", "Data")]), rect(x, y, w, h), remap=[("Data", handle(param))])
        k = int(round(DEF[param] * (frames - 1)))
        self.fg(ASSETS[image].crop((0, k * h, w, (k + 1) * h)), x, y)

    def live(self, name, param, x, y, w, h=26, just="horizontallyCentred verticallyCentred", col=WHITE):
        key = "readout %d %d %s %s" % (w, h, just.split()[0], "%02x%02x%02x" % col)
        if key not in DEFS:
            DEFS[key] = component_definition([], [value_label(rect(0, 0, w, h), 31.0, just, col)], "00000000")
        self.add(name, key, obj(("version", 1), ("handleName", "Data")), rect(x, y, w, h), remap=[("Data", handle(param))])
        self.fg_ops.append(("text", TXT[param], (x + (w / 2 if just.startswith("horiz") else 0), y + h / 2),
                            "mm" if just.startswith("horiz") else "lm", col))

    def control(self, param, key, w, h, x, y, image, frames, knob_at, value_at, drag=None):
        if key not in DEFS:
            kids = [focus(w, h), entry("knob", "Knob", knob_filmstrip_data(image, frames, drag), rect(*knob_at), "No", "Show", "Always")]
            if value_at:
                kids.append(value_label(rect(*value_at)))
            DEFS[key] = component_definition(acts(), kids, "00000000")
        self.add(param, key, obj(("version", 1), ("handleName", "Data")), rect(x, y, w, h), "Yes", "Hide", [("Data", handle(param))])
        TOUCH.append((self.name, param, x, y, w, h))
        k = int(round(DEF[param] * (frames - 1)))
        fh = ASSETS[image].height // frames
        self.fg(ASSETS[image].crop((0, k * fh, knob_at[2], (k + 1) * fh)), x + knob_at[0], y + knob_at[1])
        if value_at:
            self.fg_ops.append(("text", TXT[param], (x + value_at[0] + value_at[2] / 2, y + value_at[1] + value_at[3] / 2), "mm", WHITE))

    def knob(self, param, label, x, y, w=118, h=122, size=KS):
        x += 3
        image = asset("knob_%d.png" % size, lambda: knob_strip(size))
        self.control(param, "knob %d %d" % (w, h), w, h, x, y, image, KF, ((w - size) // 2, 27, size, size), (0, 27 + size - 1, w, 26))
        self.bg.text(x + w / 2, y + 12, label, 22, WHITE)

    def barcell(self, param, num, x, y, w, h, bipolar, frames, first):
        """A draggable bar with its number at the left and its value under it."""
        bw, bh = w - 40, h - 38
        image = bar_asset(bw, bh, frames, bipolar, first)
        self.control(param, "bar %d %d %s" % (w, h, image), w, h, x, y, image, frames, (32, 2, bw, bh), (32, bh + 3, bw, 26), "Vertical")
        self.bg.text(x + 17, y + 2 + bh / 2, num, 22, SOFT)

    def key(self, param, text, x, y, w, h, on_text=None, icon=None, momentary=False, size=22):
        base = "key_%s_%dx%d_%s" % (slug(param), w, h, slug(text))
        off = asset(base + "_off.png", lambda: key_image(w, h, text, False, icon, size))
        on = asset(base + "_on.png", lambda: key_image(w, h, on_text or text, True, icon, size))
        self.add(param, "Button", button_data(off if momentary else on, off, 1, 1), rect(x, y, w, h), "Yes", "Hide", [("Data", handle(param))])
        TOUCH.append((self.name, param, x, y, w, h))
        self.fg(ASSETS[on if (DEF[param] >= .5 and not momentary) else off], x, y)

    def radio(self, param, idx, text, x, y, w, h):
        n = len(CHOICES[param])
        base = "opt_%s_%d_%dx%d" % (slug(param), idx, w, h)
        off = asset(base + "_off.png", lambda: key_image(w, h, text, False))
        on = asset(base + "_on.png", lambda: key_image(w, h, text, True))
        self.add("%s %d" % (param, idx), "Button", button_data(on, off, idx, n), rect(x, y, w, h), "No", "Hide", [("Data", handle(param))])
        TOUCH.append((self.name, "%s %d" % (param, idx), x, y, w, h))
        self.fg(ASSETS[on if int(round(DEF[param] * (n - 1))) == idx else off], x, y)

    def pad(self, x, y, n, live=True):
        if live:
            image = asset("pad_%d.png" % n, lambda: pad_strip(n))
            self.picture("drift path picture", image, 12, "Path", x, y, n, n)
        else:                                       # a big moving picture costs too much memory: printed on the page
            draw_pad(self.bg, x, y, n)
            draw_letters(self.bg, x, y, n)
        asset("puck.png", puck)
        data = obj(("version", 1), ("xPositionHandle", handle("Morph X")), ("yPositionHandle", handle("Morph Y")), ("image", "puck.png"))
        self.add("morph pad", "XYPad", data, rect(x, y, n, n))
        TOUCH.append((self.name, "morph pad", x, y, n, n))
        self.fg(ASSETS["puck.png"], x + DEF["Morph X"] * n - PUCK / 2, y + (1 - DEF["Morph Y"]) * n - PUCK / 2)

    def group(self, params):
        """A Q-Link column; its rectangle is what its controls cover, the same 3 px wider on every side."""
        got = [t[2:] for t in TOUCH if t[0] == self.name and (t[1] in params or t[1].rsplit(" ", 1)[0] == "Path" and "Path" in params)]
        x0, y0 = min(g[0] for g in got) - 3, min(g[1] for g in got) - 3
        x1, y1 = max(g[0] + g[2] for g in got) + 3, max(g[1] + g[3] for g in got) + 3
        self.groups.append(params)
        self.boxes.append(rect(x0, y0, x1 - x0, y1 - y0))

    def render(self):
        bg = self.bg.out().convert("RGBA")
        gc_mark.stamp(bg, self.mark[0], self.mark[1], 110, WHITE + (255,))
        fg = bg.copy()
        d = ImageDraw.Draw(fg)
        for op in self.fg_ops:
            if op[0] == "im":
                fg.alpha_composite(op[1], op[2])
            else:
                d.text(op[2], op[1], font=font(22, "bold"), fill=op[4] + (255,), anchor=op[3])
        return bg, fg


# ---- MAIN --------------------------------------------------------------------------------------------------------------
ROWS = (82, 206, 364, 488)          # the four cells of a column; all columns share them


def column(pg, x, items):
    for (param, label), y in zip(items, ROWS):
        pg.knob(param, label, x, y)
    pg.group([p for p, _ in items])


def combs_row(pg, fmt, first_x, pitch, y, w, h, bipolar, frames):
    for k in range(8):
        image = bar_asset(w, h, frames, bipolar, k == 0)
        pg.picture("%s row %d" % (fmt % 0, k), image, frames, fmt % (k + 1), first_x + k * pitch, y, w, h)


def ridges(pg, x, y):
    asset("ridges.png", lambda: filmstrip(RW, RH, RN, ridge_frame))
    pg.picture("comb ridges", "ridges.png", RN, "Pitch", x + 8, y, RW, RH)
    for f, t in ((100, "100"), (1000, "1k"), (10000, "10k")):
        tx = x + 10 + 300 * math.log(f / F_LO) / math.log(F_HI / F_LO)
        pg.bg.line([(tx, y + RH), (tx, y + RH + 4)], DIM, 1)
        pg.bg.text(tx, y + RH + 14, t, 20, SOFT)


def page_main():
    pg = Page("MAIN", "Each column is one Q-Link bank   \u00b7   touch the pad to morph")
    pg.panel(16, 54, 124, 562, "PITCH")
    pg.knob("Pitch", "Freq", 16, ROWS[0], h=150, size=92)                  # the big one, as on the original
    pg.knob("Root", "Root", 16, 234)
    pg.knob("Glide", "Glide", 16, ROWS[2])
    pg.knob("Polarity", "Polarity", 16, ROWS[3])
    pg.group(["Pitch", "Root", "Glide", "Polarity"])

    pg.panel(146, 54, 446, 290)
    pg.bg.text(158, 72, "COMB 1", 20, SOFT, "lm", "bold")
    pg.live("comb 1 pitch", "Pitch", 232, 59, 122, col=SOFT)
    pg.live("comb 1 interval", "Interval 1", 356, 59, 92, col=SOFT)
    pg.live("comb 1 level", "Level 1", 450, 59, 56, col=SOFT)
    pg.live("comb 1 decay", "Decay 1", 510, 59, 74, col=SOFT)
    ridges(pg, 153, 100)

    pg.panel(146, 350, 446, 266)
    for j, (word, fmt, bip) in enumerate((("DETUNE", "Interval %d", True), ("GAIN", "Level %d", False), ("DECAY", "Decay %d", False))):
        y = 358 + j * 76
        pg.bg.text(156, y + 12, word, 20, WHITE, "lm", "bold")
        combs_row(pg, fmt, 232, 44, y, 40, 68, bip, 25)
    for k in range(8):
        pg.bg.text(252 + k * 44, 599, str(k + 1), 20, SOFT)

    pg.panel(598, 54, 124, 280, "GRIT")
    pg.panel(598, 336, 124, 280, "FLATTEN")
    column(pg, 598, [("Grit", "Grit"), ("Spray", "Spray"), ("Time", "Time"), ("Flatten", "Amount")])
    pg.panel(728, 54, 124, 280, "OUTPUT")
    pg.panel(728, 336, 124, 280, "COMBS")
    column(pg, 728, [("Level", "Gain"), ("Mix", "Dry/Wet"), ("Decay", "Decay"), ("Chord", "Chord")])
    pg.panel(858, 54, 124, 280, "PUCK")
    pg.panel(858, 336, 124, 280, "DRIFT")
    column(pg, 858, [("Morph X", "Morph X"), ("Morph Y", "Morph Y"), ("Drift", "Depth"), ("Rate", "Speed")])

    pg.panel(988, 54, 276, 562, "MORPH")
    pg.pad(1000, 86, 252)
    pg.bg.text(1116, 355, "PATH", 20, SOFT, "rm", "bold")
    pg.live("path name", "Path", 1126, 342, 126, just="left verticallyCentred")
    for j, (word, icon, fmt) in enumerate((("ROLL a corner", "dice", "Dice %s"), ("STORE to a corner", "disk", "Store %s"))):
        y = 394 + j * 98
        pg.bg.text(1126, y, word, 20, SOFT)
        for k, c in enumerate("ABCD"):
            pg.key(fmt % c, c, 1000 + k * 64, y + 15, 60, 58, icon=icon, momentary=True)
    pg.bg.text(1126, 589, "middle = your knobs", 20, SOFT, "mm", "med")
    return pg


# ---- COMBS and STEPS: bars in Q-Link columns, the eight-bar rows beside them ----------------------------------------------
def bar_page(name, sub, specs, rows):
    """specs: 4 x (title, param format, first number, bipolar, frames); rows: 2 x (title, param format, bipolar, frames)."""
    pg = Page(name, sub)
    for c, (title, fmt, first, bip, frames) in enumerate(specs):
        x = 16 + c * 156
        pg.panel(x, 54, 150, 562, title)
        params = []
        for r in range(4):
            n = first + r
            pg.barcell(fmt % n, str(n), x + 3, 82 + r * 133, 144, 130, bip, frames, n == 1)
            params.append(fmt % n)
        pg.group(params)
    for j, (title, fmt, bip, frames) in enumerate(rows):
        y = 54 + j * 282
        pg.panel(640, y, 624, 280, title)
        combs_row(pg, fmt, 652, 76, y + 34, 68, 208, bip, frames)
        for k in range(8):
            pg.bg.text(686 + k * 76, y + 261, str(k + 1), 22, SOFT)
    return pg


def page_combs():
    return bar_page("COMBS", "Detune and gain of the eight combs   \u00b7   drag a bar or turn its Q-Link",
                    (("DETUNE 1-4", "Interval %d", 1, True, 49), ("DETUNE 5-8", "Interval %d", 5, True, 49),
                     ("GAIN 1-4", "Level %d", 1, False, 31), ("GAIN 5-8", "Level %d", 5, False, 31)),
                    (("DETUNE", "Interval %d", True, 25), ("GAIN", "Level %d", False, 25)))


def page_steps():
    return bar_page("STEPS", "Decay of each comb   \u00b7   the root note of each step",
                    (("DECAY 1-4", "Decay %d", 1, False, 31), ("DECAY 5-8", "Decay %d", 5, False, 31),
                     ("STEPS 1-4", "Step %d", 1, True, 49), ("STEPS 5-8", "Step %d", 5, True, 49)),
                    (("DECAY", "Decay %d", False, 25), ("STEP NOTE", "Step %d", True, 25)))


# ---- MORPH -------------------------------------------------------------------------------------------------------------
def page_morph():
    pg = Page("MORPH", "Four sounds on one pad   \u00b7   roll or store them at the corners")
    pg.panel(16, 54, 124, 280, "PUCK")
    pg.panel(16, 336, 124, 280, "DRIFT")
    column(pg, 16, [("Morph X", "Morph X"), ("Morph Y", "Morph Y"), ("Drift", "Depth"), ("Rate", "Speed")])

    pg.panel(146, 54, 186, 562, "PATH")
    for k in range(12):
        pg.radio("Path", k, str(k + 1), 155 + (k % 3) * 57, 82 + (k // 3) * 56, 54, 50)
    asset("path_small.png", lambda: path_strip(112))
    pg.picture("chosen path", "path_small.png", 12, "Path", 183, 308, 112, 112)
    pg.live("path name", "Path", 155, 422, 168)
    pg.key("Sync", "Sync", 155, 452, 168, 70)
    pg.key("Reverse", "Reverse", 155, 532, 168, 70)
    pg.group(["Path", "Sync", "Reverse"])

    pg.panel(338, 54, 186, 562, "LOCKS")
    for k, (param, label) in enumerate((("Lock Interval", "Detune"), ("Lock Level", "Gain"), ("Lock Decay", "Decay"), ("Lock Colour", "Colour"))):
        pg.key(param, label, 347, 84 + k * 116, 168, 100, icon="lock")
    pg.bg.text(431, 576, "locked rows", 20, SOFT, "mm", "med")
    pg.bg.text(431, 599, "stay when rolled", 20, SOFT, "mm", "med")
    pg.group(["Lock Interval", "Lock Level", "Lock Decay", "Lock Colour"])

    pg.panel(530, 54, 734, 562, "MORPH")
    n, px, py = 496, 649, 92
    pg.pad(px, py, n, live=False)
    for c, x, y in (("A", 546, py), ("B", 1166, py), ("C", 546, py + n - 176), ("D", 1166, py + n - 176)):
        low = c in "CD"
        a, b = (("Store %s" % c, "disk"), ("Dice %s" % c, "dice")) if low else (("Dice %s" % c, "dice"), ("Store %s" % c, "disk"))
        for j, (param, icon) in enumerate((a, b)):
            pg.key(param, c, x, y + j * 92, 82, 84, icon=icon, momentary=True, size=26)
    for x in (587, 1207):
        pg.bg.text(x, 318, "roll", 20, SOFT)
        pg.bg.text(x, 344, "store", 20, SOFT)
    return pg


# ---- MORE --------------------------------------------------------------------------------------------------------------
def page_more():
    pg = Page("MORE", "Step sequence   \u00b7   drift   \u00b7   output")
    pg.panel(16, 54, 124, 562, "SEQUENCE")
    column(pg, 16, [("Steps", "Steps"), ("Step Rate", "Step Rate"), ("Octave", "Octave"), ("Width", "Width")])
    pg.panel(146, 54, 124, 562, "DRIFT")
    pg.knob("Path", "Path", 146, ROWS[0])
    pg.key("Sync", "Sync", 154, ROWS[1] + 20, 108, 80)
    pg.key("Reverse", "Reverse", 154, ROWS[2] + 20, 108, 80)
    pg.knob("Low Cut", "Low Cut", 146, ROWS[3])
    pg.group(["Path", "Sync", "Reverse", "Low Cut"])
    pg.panel(276, 54, 124, 562, "SWITCH")
    for k, (param, label) in enumerate((("Engage", "Engage"), ("Hold", "Hold"), ("Tails", "Tails"))):
        pg.key(param, label, 284, ROWS[k] + 20, 108, 80)
    pg.group(["Engage", "Hold", "Tails"])

    pg.panel(406, 54, 858, 290)
    pg.bg.text(420, 74, "COMB RIDGES", 20, WHITE, "lm", "bold")
    pg.live("pitch", "Pitch", 420, 92, 140, just="left verticallyCentred", col=SOFT)
    ridges(pg, 620, 100)
    pg.panel(406, 350, 858, 266, "STEP NOTE")
    combs_row(pg, "Step %d", 434, 105, 378, 68, 208, True, 25)
    for k in range(8):
        pg.bg.text(468 + k * 105, 602, str(k + 1), 22, SOFT)
    return pg


# ---- files -------------------------------------------------------------------------------------------------------------
def check_touch():
    for i, (pa, na, ax, ay, aw, ah) in enumerate(TOUCH):
        if not (aw >= 48 and ah >= 48 and ax >= 0 and ay >= 0 and ax + aw <= W and ay + ah <= H):
            sys.exit("make_skin: touch area small or outside: %s %s" % (pa, na))
        for pb, nb, bx, by, bw, bh in TOUCH[i + 1:]:
            if pa == pb and ax < bx + bw and bx < ax + aw and ay < by + bh and by < ay + ah:
                sys.exit("make_skin: touch areas overlap on %s: %s / %s" % (pa, na, nb))


def qmap(groups):
    m = {13 + c - 4 * r: P[p] for c, col in enumerate(groups) for r, p in enumerate(col)}
    return Obj([("Q-Link %d" % q, m.get(q, -1)) for q in range(1, 17)])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("params")
    ap.add_argument("out")
    ap.add_argument("--preview")
    a = ap.parse_args()
    load(a.params)
    pages = [page_main(), page_combs(), page_steps(), page_morph(), page_more()]
    check_touch()
    placed = {n for _, n, *_ in TOUCH} | {"Morph X", "Morph Y", "Path"}
    missing = [n for n in NAMES if n not in placed and n not in bent_spec.DEMO]
    if missing:
        sys.exit("make_skin: on no page: %s" % ", ".join(missing))

    if os.path.isdir(a.out):
        shutil.rmtree(a.out)
    os.makedirs(a.out)
    DEFS["knob overlay"] = overlay_component("KnobOverlay", knob_overlay_data(False), "ff161a20")
    tabs, links, shots = [], [], []
    for i, pg in enumerate(pages):
        bg, fg = pg.render()
        bg.convert("RGB").save(os.path.join(a.out, "bg_%d.png" % i), optimize=True)
        tabs.append(obj(("version", 1), ("tabName", pg.name), ("fnKeyIndex", i), ("fnKeySubIndex", 0),
                        ("componentDefinition", component_definition([], pg.kids, "ff8f9cae", bg_image="bg_%d.png" % i)),
                        ("qlinkBoundsData", pg.boxes)))
        links.append(qmap(pg.groups))
        shots.append((pg.name, fg, pg.boxes))

    bdefs, bchildren, brects = bent_board.tui_page(bent_spec.SPEC, handle)
    DEFS.update(bdefs)
    bg_bent = bent_board.render_page(bent_spec.SPEC)
    bg_bent.save(os.path.join(a.out, "bg_bent.png"), optimize=True)
    for n, im in bent_board.make_assets(bent_spec.SPEC).items():
        ASSETS[n] = im
    tabs.append(obj(("version", 1), ("tabName", "BENT"), ("fnKeyIndex", len(pages)), ("fnKeySubIndex", 0),
                    ("componentDefinition", component_definition([], bchildren, "ff161a20", bg_image="bg_bent.png")),
                    ("qlinkBoundsData", brects)))
    links.append(qmap(bent_spec.qlink_columns(bent_spec.SPEC)))
    for name, im in ASSETS.items():
        im.save(os.path.join(a.out, name), optimize=True)

    info = obj(("version", 1), ("type", "CompleteDescription"))
    strings = [obj(("key", handle(n)), ("value", list(c))) for n, c in CHOICES.items()]
    strings += [obj(("key", handle(n)), ("value", ["Off", "On"])) for n in NAMES if KIND[n] == "bool"]
    tui = obj(("version", 1), ("componentDefinitions", obj(("version", 2), ("importFiles", []),
              ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in DEFS.items()]))),
              ("replacementStrings", strings), ("info", info), ("tabs", tabs))
    entries = [obj(("Tab", i + 1), ("SubTab", 1), ("Bank Direction", "Column"), ("Q-Links", m)) for i, m in enumerate(links)]
    q = obj(("version", 4), ("info", info), ("Screen Mode Q-Links", obj(("version", 4), ("map", entries))), ("Program Mode Q-Links", links[0]))
    for name, data in (("TUI.json", obj(("pageData", tui))), ("Q-Links.json", q)):
        with open(os.path.join(a.out, name), "w", encoding="utf-8", newline="\n") as f:
            f.write(dump_json(data) + "\n")

    if a.preview:
        if os.path.isdir(a.preview):
            shutil.rmtree(a.preview)
        os.makedirs(a.preview)
        for name, im, boxes in shots:
            im.convert("RGB").save(os.path.join(a.preview, "Hivez - %s (clean).png" % name))
            framed = im.copy()
            d = ImageDraw.Draw(framed)
            for b in boxes:
                x, y, w, h = map(int, b.split())
                d.rounded_rectangle([x, y, x + w, y + h], radius=8, outline=(255, 162, 26, 255), width=3)
            framed.convert("RGB").save(os.path.join(a.preview, "Hivez - %s (Q-Links).png" % name))
        bent_board.page_with_widgets(bg_bent, bent_spec.SPEC, ASSETS, bent_spec.DEMO).convert("RGB").save(
            os.path.join(a.preview, "Hivez - BENT.png"))
    total = sum(os.path.getsize(os.path.join(a.out, n)) for n in os.listdir(a.out))
    mem = sum(Image.open(os.path.join(a.out, n)).size[0] * Image.open(os.path.join(a.out, n)).size[1] * 4 for n in os.listdir(a.out) if n.endswith(".png"))
    print("make_skin: %d files, %.1f KB on disk, %.1f MB of pictures unpacked" % (len(os.listdir(a.out)), total / 1024, mem / 1e6))


if __name__ == "__main__":
    main()
