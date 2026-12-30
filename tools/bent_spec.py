"""bent_spec.py - Hivez's BENT page: what goes on its board (drawn by tools/bent_board.py, the family's shared board; this
file only says what is on this plugin's board).

The board is the comb bank's workings: eight delay chips, the grain chip and the clock. The bends:
  SWAP   the combs take each other's notes        DRAG   the clock drags in steps
  STUCK  comb 3 stays open                        CROSS  the pad's corners change places
  JAM    the grit repeats one grain               STARVE the supply sags
  BLEED  each comb leaks into the next            BEND   the toggle that switches all of it in
Charcoal solder mask, wax-cream print, a bee in the copper, REV GC-197.

Q-Links in COLUMNS; bent_board.py stays byte-identical to the family's master (layout registered at run time).
MIT, (c) 2026 GreasyCratez.
"""
import math

from PIL import Image, ImageDraw

import bent_board as bb

bb.MASKS["charcoal"] = dict(sub=(26, 26, 30), pour=(45, 44, 49), hi=(56, 54, 60), hi2=(116, 62, 74), hatch=(96, 46, 60),
                           panel=(20, 19, 23), line=(232, 224, 202), dim=(214, 206, 186), edge=(12, 12, 14), bevel=(88, 84, 94))

_mascot = bb.mascot_mask


def _mascot_mask(kind, x, y, s=1.0):
    if kind != "bee":
        return _mascot(kind, x, y, s)
    m = Image.new("L", (bb.W * bb.K, bb.H * bb.K), 0)
    d = ImageDraw.Draw(m)
    at = lambda px, py: (bb.P(x + px * s), bb.P(y + py * s))  # noqa: E731
    oval = lambda cx, cy, rx, ry, fill=255: d.ellipse([at(cx - rx, cy - ry), at(cx + rx, cy + ry)], fill=fill)  # noqa: E731
    w = lambda v: int(bb.P(v))  # noqa: E731
    for side in (-1, 1):                                                    # wings, then feelers
        d.ellipse([at(70 + side * 14 - (0 if side > 0 else 52), 28), at(70 + side * 14 + (52 if side > 0 else 0), 74)], outline=255, width=w(5))
        d.ellipse([at(70 + side * 16 - (0 if side > 0 else 40), 66), at(70 + side * 16 + (40 if side > 0 else 0), 96)], outline=255, width=w(4))
        d.line([at(70 + side * 7, 22), at(70 + side * 18, 4), at(70 + side * 30, 0)], fill=255, width=w(4))
    oval(70, 30, 17, 15)
    oval(70, 58, 21, 18)
    oval(70, 104, 27, 38)
    for py in (90, 108, 124):
        d.line([at(42, py), at(98, py)], fill=0, width=w(7))
    d.polygon([at(62, 139), at(70, 156), at(78, 139)], fill=255)
    for side in (-1, 1):
        oval(70 + side * 8, 26, 4, 4, 0)
    return m, [], []


bb.mascot_mask = _mascot_mask

# ---- the two-column layout -----------------------------------------------------------------------------------------
COL_X = (40, 962)                 # left / right column of panels
ROW_Y = (44, 186, 328, 470)       # the four panels of a column, top to bottom


def _slot_box(row, col):
    """row 0 = the left column (spec "top"), row 1 = the right column (spec "bottom"); col = place, top to bottom."""
    return COL_X[row], ROW_Y[col], bb.SLOT_W, bb.SLOT_H


def _qlink_rects():
    return ["%d %d %d %d" % (x - 6, ROW_Y[0] - 6, bb.SLOT_W + 12, ROW_Y[3] + bb.SLOT_H - ROW_Y[0] + 12) for x in COL_X]


_layout = bb.control_layout


def _control_layout(ctl, row, col):
    out = _layout(ctl, row, col)
    for wd in out:
        if wd["kind"] == "bseg":                                  # the shared board's 40 px segments: finger size
            wd.update(y=wd["y"] - 4, h=48)
    return out


bb.control_layout = _control_layout
bb.slot_box = _slot_box
bb.qlink_rects = _qlink_rects
bb.SLOT_X = list(COL_X)


def qlink_columns(spec):
    """The two Q-Link banks as columns, top to bottom (parameter names)."""
    return [[c["param"] for c in spec["top"]], [c["param"] for c in spec["bottom"]]]


LPAD = bb.SLOT_W + 14
RPAD = -14


def lpad(k):
    return (COL_X[0] + LPAD, ROW_Y[k] + bb.SLOT_H + 14)


def rpad(k):
    return (COL_X[1] + RPAD, ROW_Y[k] - 14)


# ---- the parts -----------------------------------------------------------------------------------------------------
def parts(d, lyr):
    _ = lyr
    d.rounded_rectangle([bb.P(486), bb.P(556), bb.P(954), bb.P(587)], radius=bb.P(10), fill=(20, 19, 23, 255))   # a plate under the white rev line
    ink = (232, 224, 202, 255)
    for i, x in enumerate((468, 556, 644, 732)):                                    # the delay lines
        bb.dip(d, x, 116, 8, 70, 40, ("DLY", "%d-%d" % (2 * i + 1, 2 * i + 2)), socket=False, print_size=13)
    for xy, t in (((600, 162), "EIGHT COMBS"), ((446, 74), "swapped!"), ((478, 512), "jams"), ((800, 512), "drags"), ((862, 290), "leaks")):
        bb.silk_text(d, xy, t, 17, fill=ink, bold=True, anchor="mm")
    for k in range(7):                                                              # a row of cells
        cx = 450 + 62 * k
        d.line([(bb.P(cx + 14 * math.cos(math.pi / 3 * j)), bb.P(206 + 14 * math.sin(math.pi / 3 * j))) for j in range(7)], fill=(150, 90, 102, 255), width=bb.PW(2))
    bb.dip(d, 478, 470, 8, 80, 34, ("GRIT",), socket=False, print_size=13)
    bb.dip(d, 800, 470, 8, 80, 34, ("CLOCK",), socket=False, print_size=13)
    bb.trimpot(d, 806, 260, 28, 65)
    bb.ceramic(d, 472, 300, 13, "1n")
    bb.glass_diode(d, 470, 380, (206, 110, 44), (30, 30, 30))
    bb.film_box(d, 788, 350, 50, 26, "BLEED")


SPEC = dict(
    mask="charcoal",
    title="HIVEZ",
    rev="REV GC-197",
    mascot=("bee", 570, 270, 1.0),
    seed=197,
    top=[
        dict(kind="knob", param="Swap", name="Swap", pad_dx=LPAD, to=(440, 470), path=[lpad(0), (384, lpad(0)[1]), (384, 450), (404, 470), (440, 470)]),
        dict(kind="knob", param="Drag", name="Drag", pad_dx=LPAD, to=(433, 116), path=[lpad(1), (366, lpad(1)[1]), (366, 132), (382, 116), (433, 116)]),
        dict(kind="knob", param="Stuck Comb", name="Stuck Comb", pad_dx=LPAD, to=(459, 300), path=[lpad(2), (366, lpad(2)[1]), (402, 300), (459, 300)]),
        dict(kind="knob", param="Crossed", name="Crossed", pad_dx=LPAD, to=(452, 380), path=[lpad(3), (366, lpad(3)[1]), (400, 380), (452, 380)]),
    ],
    bottom=[
        dict(kind="knob", param="Grit Jam", name="Grit Jam", pad_dx=RPAD, to=(806, 246), path=[rpad(0), (906, rpad(0)[1]), (906, 230), (890, 246), (806, 246)]),
        dict(kind="knob", param="Starve", name="Starve", pad_dx=RPAD, to=(838, 470), path=[rpad(1), (936, rpad(1)[1]), (936, 454), (920, 470), (838, 470)]),
        dict(kind="knob", param="Bleed", name="Bleed", pad_dx=RPAD, to=(813, 350), path=[rpad(2), (920, rpad(2)[1]), (890, 350), (813, 350)]),
        dict(kind="toggle", param="Bend", name="BEND"),
    ],
    traces=[
        [(504, 116), (522, 116)], [(592, 116), (610, 116)], [(680, 116), (698, 116)],
        [(518, 470), (760, 470)],
        [(486, 300), (540, 300), (560, 320)],
        [(792, 260), (760, 260), (730, 290)],
        [(762, 350), (720, 350)],
    ],
    vias=[(560, 320), (730, 290)],
    parts=parts,
    tape=[],
    wires=[((522, 468), (620, 540), (720, 420), (788, 366), (176, 44, 66))],
    leads=[],
    glue=[],
    kapton=[],
    sticker=(706, 50, 5),
    notes=[],
    arrows=[],
    skulls=[(650, 514, 11)],
    stars=[(560, 52), (930, 560)],
    tag=(744, 512),
    legend=(574, 566),
)

PRODUCT = "Hivez"
TABS = ["MAIN", "COMBS", "STEPS", "MORPH", "MORE", "BENT"]
ACTIVE = 5
DEMO = {"Swap": (0.35, "35 %"), "Drag": (0.5, "50 %"), "Stuck Comb": (0.15, "15 %"), "Crossed": (0.0, "0 %"),
        "Grit Jam": (0.6, "60 %"), "Starve": (0.45, "45 %"), "Bleed": (0.2, "20 %"), "Bend": (1, "")}
