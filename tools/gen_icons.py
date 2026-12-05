#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The icon set for the in-game controls (M29), as data.

Writes `assets/icons/controls.toml`, which the game loads at start and draws with the
interface's own draw lists. Nothing here is a bitmap: every icon is a handful of strokes,
arcs, curves and fills on a 24-unit design grid, and the renderer flattens the curves at
load, so the set is crisp at every interface scale.

Run from the repository root:

    tools/gen_icons.py                      # rewrite assets/icons/controls.toml
    tools/gen_icons.py --preview out/x.png  # also draw a contact sheet (needs Pillow)

The output is deterministic: the same script writes the same bytes, so a diff of the
icon file is a diff of a design decision.

The design language (the Status entry of docs/plan/M29-icons.md repeats it):

- a 24 x 24 grid with a 2-unit safe area: nothing is drawn outside 2..22, so every
  centreline keeps 1 unit (half the stroke) inside 3..21;
- one stroke weight (2 units) and a thinner detail weight (1.25) for inner lines; round
  caps and joins; one corner radius (2 units) wherever a corner is rounded;
- a consistent visual size: a square body spans 14-15 units, a round one up to 17, and
  the geometric centre of every icon sits on (12, 12) to within half a unit, except
  where an explicit optical `nudge` is declared (a play triangle sits a little right);
- an accent in the lit state is the control's own ink, plus the widget's lit dot; a path
  with `when = "lit"` or `when = "idle"` is drawn only in that state, so a toggle can
  change its picture (the tiled view's centre cell fills in).

Path strings use a tiny SVG-like language, whitespace separated:

    M x y            start a sub-path
    L x y            straight segment
    Q cx cy x y      quadratic curve
    C ax ay bx by x y  cubic curve
    A cx cy rx ry a0 a1  elliptical arc about (cx, cy) from angle a0 to a1 (degrees,
                     0 = +x, 90 = +y which is *down* on the screen; a1 > a0 is clockwise
                     as seen); joined to an open sub-path, or starting one
    D x y r          a filled dot
    Z                close the sub-path
"""
from __future__ import annotations

import argparse
import math
import os
import sys

GRID = 24
SAFE = 2
STROKE = 2.0
DETAIL = 1.25
RADIUS = 2


def num(v: float) -> str:
    """A number for the file: integers bare, otherwise at most two decimals."""
    r = round(v, 2)
    if abs(r - round(r)) < 1e-9:
        return str(int(round(r)))
    s = f"{r:.2f}".rstrip("0").rstrip(".")
    return s


def pt(x: float, y: float) -> str:
    return f"{num(x)} {num(y)}"


def line(x0, y0, x1, y1) -> str:
    return f"M {pt(x0, y0)} L {pt(x1, y1)}"


def poly(points, close=False) -> str:
    out = "M " + pt(*points[0])
    for p in points[1:]:
        out += " L " + pt(*p)
    return out + (" Z" if close else "")


def arc(cx, cy, r, a0, a1, ry=None) -> str:
    return f"A {pt(cx, cy)} {num(r)} {num(r if ry is None else ry)} {num(a0)} {num(a1)}"


def circle(cx, cy, r) -> str:
    return arc(cx, cy, r, 0, 360) + " Z"


def dot(x, y, r) -> str:
    return f"D {pt(x, y)} {num(r)}"


def rrect(x0, y0, x1, y1, r=RADIUS) -> str:
    """A rectangle with the design radius on every corner."""
    return " ".join(
        [
            f"M {pt(x0 + r, y0)} L {pt(x1 - r, y0)}",
            arc(x1 - r, y0 + r, r, 270, 360),
            f"L {pt(x1, y1 - r)}",
            arc(x1 - r, y1 - r, r, 0, 90),
            f"L {pt(x0 + r, y1)}",
            arc(x0 + r, y1 - r, r, 90, 180),
            f"L {pt(x0, y0 + r)}",
            arc(x0 + r, y0 + r, r, 180, 270),
            "Z",
        ]
    )


def rotate(points, cx, cy, degrees):
    a = math.radians(degrees)
    c, s = math.cos(a), math.sin(a)
    return [(cx + (x - cx) * c - (y - cy) * s, cy + (x - cx) * s + (y - cy) * c) for x, y in points]


def recentre(point_lists, cx=12.0, cy=12.0):
    """Shift several point lists together so their joint bounding box is centred on
    (cx, cy); a rotated figure's geometric centre is not its pivot."""
    xs = [x for pts in point_lists for x, _ in pts]
    ys = [y for pts in point_lists for _, y in pts]
    dx = cx - (min(xs) + max(xs)) / 2
    dy = cy - (min(ys) + max(ys)) / 2
    return [[(x + dx, y + dy) for x, y in pts] for pts in point_lists]


def arrowhead(tip, heading_deg, size=4.0, spread=45.0):
    """Two arms from `tip` back along `heading` (the direction the arrow travels)."""
    back = heading_deg + 180
    arms = []
    for sgn in (-1, 1):
        a = math.radians(back + sgn * spread)
        arms.append((tip[0] + size * math.cos(a), tip[1] + size * math.sin(a)))
    return poly([arms[0], tip, arms[1]])


def path(d, w="stroke", fill=False, when="always", alpha=1.0):
    p = {"d": d}
    if w != "stroke":
        p["w"] = w
    if fill:
        p["fill"] = True
    if when != "always":
        p["when"] = when
    if alpha != 1.0:
        p["a"] = alpha
    return p


def hexagon(cx, cy, r):
    return [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
            for a in (-90, -30, 30, 90, 150, 210)]


def icons():
    out = []

    def icon(name, title, paths, nudge=(0, 0)):
        out.append({"name": name, "title": title, "paths": paths, "nudge": nudge})

    # --- game actions ----------------------------------------------------------------
    icon("undo", "Undo", [
        path(poly([(9.5, 14.5), (4.5, 9.5), (9.5, 4.5)])),
        path(f"M {pt(4.5, 9.5)} L {pt(14.5, 9.5)} {arc(14.5, 14.5, 5, -90, 90)} L {pt(10.5, 19.5)}"),
    ])
    # Nearly a full turn, ending in a head, with the start marked at the centre.
    reset_end = 240.0
    tip = (12 + 8 * math.cos(math.radians(reset_end)), 12 + 8 * math.sin(math.radians(reset_end)))
    icon("reset", "Reset the game", [
        path(arc(12, 12, 8, -30, reset_end)),
        path(arrowhead(tip, reset_end + 90, 4.0)),
        path(dot(12, 12, 1.5)),
    ])

    # --- the view ------------------------------------------------------------------
    # Three arms from a hub, 120 degrees apart. The hub sits below the middle so the
    # figure (dots included) is centred: the top arm is 8.5 long, the lower two reach
    # 4.25 down, so the box runs hub-9.75 .. hub+5.5.
    hub = (12, 14.125)
    arms = [rotate([(12, 14.125 - 8.5)], *hub, a)[0] for a in (0, 120, 240)]
    icon("axes", "Cycle the screen axes", [
        *[path(line(*hub, *a)) for a in arms],
        *[path(dot(*a, 1.25)) for a in arms],
    ])
    short = [rotate([(12, 13 - 6)], 12, 13, a)[0] for a in (0, 120, 240)]
    corner = 4.5
    frame = []
    for x, sx in ((4, 1), (20, -1)):
        for y, sy in ((4, 1), (20, -1)):
            frame.append(path(poly([(x + sx * corner, y), (x, y), (x, y + sy * corner)])))
    icon("initial", "Back to the initial view", [
        *frame,
        *[path(line(12, 13, *a)) for a in short],
        *[path(dot(*a, 1.25)) for a in short],
    ])
    icon("view-flat", "View: flat board (2D)", [
        path(rrect(4.5, 4.5, 19.5, 19.5)),
        path(line(12, 4.5, 12, 19.5), w="detail"),
        path(line(4.5, 12, 19.5, 12), w="detail"),
    ])
    hx = hexagon(12, 12, 8.5)
    icon("view-solid", "View: solid board (3D)", [
        path(poly(hx, close=True)),
        path(line(12, 12, *hx[0]), w="detail"),
        path(line(12, 12, *hx[2]), w="detail"),
        path(line(12, 12, *hx[4]), w="detail"),
    ])
    icon("pieces-flat", "Pieces: flat icons", [
        path(arc(12, 9.5, 8, 0, 360, ry=3) + " Z"),
        path(line(4, 9.5, 4, 14.5)),
        path(line(20, 9.5, 20, 14.5)),
        path(arc(12, 14.5, 8, 0, 180, ry=3)),
    ])
    icon("pieces-solid", "Pieces: sculpted", [
        path(circle(12, 6.5, 2.75)),
        path(poly([(9, 11), (15, 11), (17.5, 18), (6.5, 18)], close=True)),
        path(line(5, 20.5, 19, 20.5)),
    ])
    icon("adjacent", "Tiled view: the neighbours through the seams", [
        path(poly([(4, 4), (20, 4), (20, 20), (4, 20)], close=True)),
        path(line(9.5, 4, 9.5, 20), w="detail"),
        path(line(14.5, 4, 14.5, 20), w="detail"),
        path(line(4, 9.5, 20, 9.5), w="detail"),
        path(line(4, 14.5, 20, 14.5), w="detail"),
        # Off: the board is the dot in the middle; on: the middle cell fills in, the
        # copies around it being what the switch adds.
        path(dot(12, 12, 1.25), when="idle"),
        path(poly([(9.5, 9.5), (14.5, 9.5), (14.5, 14.5), (9.5, 14.5)], close=True),
             fill=True, when="lit"),
    ])
    # The surface a glued board becomes, as a wireframe globe: the one curved surface
    # everyone draws the same way, and with the flat sheet and the cube beside it the
    # three view icons read as flat, solid and curved. (v3's torus was an ellipse in an
    # ellipse and read as an eye beside NOCLIP's eye; v4's two-arc hole read as a mouth
    # and sat too close to the flat puck in coverage; v6 drew the brief's "flat sheet
    # curling into a tube" seven ways - a scroll with and without grid lines, a sheet in
    # perspective with a rolled far edge, a page curl, a bent ribbon, a larger roll with
    # a dot for its axis - and the two best in the engine at 1x and 2x: at 2x the rolled
    # sheet reads, at 1x the roll collapses to a tag or a badge. See the M29 Status.)
    icon("shape", "Shape: play on the surface", [
        path(circle(12, 12, 8.5)),
        path(arc(12, 12, 8.5, 0, 360, ry=3.4) + " Z", w="detail"),
        path(arc(12, 12, 3.4, 0, 360, ry=8.5) + " Z", w="detail"),
    ])
    icon("camera", "Move camera: follow the piece", [
        path(rrect(3.5, 7.5, 14.5, 16.5)),
        path(poly([(14.5, 11), (20.5, 7.5), (20.5, 16.5), (14.5, 13)])),
    ])
    icon("invert", "Turn the shape inside out", [
        path(arc(12, 12, 6.5, -15, 105)),
        path(arc(12, 12, 6.5, 165, 285)),
        path(line(13, 11, 20, 4)),
        path(arrowhead((20, 4), -45, 4.5)),
        path(line(4, 20, 11, 13)),
        path(arrowhead((11, 13), -45, 4.5)),
    ])
    icon("ghost", "Ghost: see through the shape", [
        path(f"M {pt(5, 20)} L {pt(5, 11)} {arc(12, 11, 7, 180, 360)} L {pt(19, 20)} "
             f"L {pt(15.5, 17)} L {pt(12, 20)} L {pt(8.5, 17)} Z"),
        path(dot(9.5, 11, 1.25)),
        path(dot(14.5, 11, 1.25)),
    ])
    icon("noclip", "Keep the piece in view: turn the ring clear of the camera", [
        path(f"M {pt(3, 12)} Q {pt(12, 3.5)} {pt(21, 12)} Q {pt(12, 20.5)} {pt(3, 12)} Z"),
        path(circle(12, 12, 3.25), w="detail"),
        path(dot(12, 12, 1.25)),
    ])
    icon("upright", "Camera: upright", [
        path(line(5, 19.5, 19, 19.5)),
        path(line(12, 17.5, 12, 4.5)),
        path(arrowhead((12, 4.5), -90, 5.0)),
    ])
    base, shaft, head = recentre([
        rotate([(5.5, 18.5), (18.5, 18.5)], 12, 12, 30),
        rotate([(12, 16.5), (12, 5)], 12, 12, 30),
        rotate([(12 - 3.54, 8.54), (12, 5), (12 + 3.54, 8.54)], 12, 12, 30),
    ])
    icon("tilt", "Camera: rides the shape", [
        path(poly(base)),
        path(poly(shaft)),
        path(poly(head)),
    ])
    icon("menu", "Menu", [
        path(line(4.5, 7, 19.5, 7)),
        path(line(4.5, 12, 19.5, 12)),
        path(line(4.5, 17, 19.5, 17)),
    ])

    # --- review ---------------------------------------------------------------------
    icon("step-back", "Previous move", [path(poly([(17, 5), (7, 12), (17, 19)]))])
    icon("step-forward", "Next move", [path(poly([(7, 5), (17, 12), (7, 19)]))])
    icon("exit-review", "Leave review", [
        path(poly([(10.5, 4.5), (4.5, 4.5), (4.5, 19.5), (10.5, 19.5)])),
        path(line(9, 12, 20, 12)),
        path(arrowhead((20, 12), 0, 5.0)),
    ])

    # --- transport (trailer, watching, pause) ----------------------------------------
    # Outlined, like everything else in the set: solid blocks were the one place the
    # family broke, and two solid shapes on one centre read as the same shape.
    icon("stop", "Stop", [path(rrect(6, 6, 18, 18))])
    icon("restart", "Restart", [
        path(line(5.5, 5, 5.5, 19)),
        path(poly([(19.5, 5), (9.5, 12), (19.5, 19)], close=True)),
    ])
    icon("play", "Play", [path(poly([(6.5, 4.5), (20, 12), (6.5, 19.5)], close=True))],
         nudge=(1.25, 0))
    icon("pause", "Pause", [
        path(line(7.5, 5, 7.5, 19)),
        path(line(16.5, 5, 16.5, 19)),
    ])
    icon("render", "Render the trailer to video", [
        path(circle(12, 12, 7.5)),
        path(dot(12, 12, 3.5)),
    ])

    # --- the tutor's coach (M30 lessons) ---------------------------------------------
    # A bulb: the round glass, a collar under it, one short bar for the cap.
    icon("hint", "Hint", [
        path(f"{arc(12, 10, 6, 120, 420)} L {pt(14.5, 17.5)} L {pt(9.5, 17.5)} Z"),
        path(line(10, 20.5, 14, 20.5)),
    ])
    # Two chevrons running on: open strokes, so it cannot be mistaken for the filled-in
    # triangle of play or the review steps.
    icon("skip", "Skip the lesson", [
        path(poly([(4.5, 5.5), (11, 12), (4.5, 18.5)])),
        path(poly([(12.5, 5.5), (19, 12), (12.5, 18.5)])),
    ])
    # A plain arrow: go on to the next one.
    icon("next", "Next lesson", [
        path(line(4.5, 12, 19, 12)),
        path(arrowhead((19.5, 12), 0, 6.0)),
    ])

    # --- the result panel and the pause menu -------------------------------------------
    icon("review", "Review the game", [
        path(circle(10, 10, 6)),
        path(line(14.5, 14.5, 20, 20)),
    ])
    icon("close", "Close", [path(line(6, 6, 18, 18)), path(line(18, 6, 6, 18))])
    icon("resign", "Resign", [
        path(line(6, 20.5, 6, 3.5)),
        path(poly([(6, 4.5), (18.5, 4.5), (15.5, 9), (18.5, 13.5), (6, 13.5)])),
    ])
    icon("draw", "Offer a draw", [
        path(circle(12, 12, 8)),
        path(arc(12, 12, 8, 90, 270) + " Z", fill=True),
    ])
    return out


def toml_text(set_):
    lines = [
        "# SPDX-License-Identifier: GPL-3.0-or-later",
        "# The in-game control icons (M29). GENERATED by tools/gen_icons.py - edit the",
        "# script, not this file. Units are the 24-grid; see the script for the language.",
        "version = 1",
        f"grid = {GRID}",
        f"safe = {num(SAFE)}",
        f"stroke = {num(STROKE)}",
        f"detail = {num(DETAIL)}",
        f"radius = {num(RADIUS)}",
    ]
    for ic in set_:
        lines.append("")
        lines.append("[[icon]]")
        lines.append(f'name = "{ic["name"]}"')
        lines.append(f'title = "{ic["title"]}"')
        if ic["nudge"] != (0, 0):
            lines.append(f'nudge = [{num(ic["nudge"][0])}, {num(ic["nudge"][1])}]')
        lines.append("paths = [")
        for p in ic["paths"]:
            parts = [f'd = "{p["d"]}"']
            if "w" in p:
                parts.append(f'w = "{p["w"]}"')
            if p.get("fill"):
                parts.append("fill = true")
            if "when" in p:
                parts.append(f'when = "{p["when"]}"')
            if "a" in p:
                parts.append(f'a = {num(p["a"])}')
            lines.append("  { " + ", ".join(parts) + " },")
        lines.append("]")
    return "\n".join(lines) + "\n"


# ---------------------------------------------------------------- preview (optional)

def flatten(d):
    """The same flattening the engine does, for the preview: a list of sub-paths, each a
    list of points plus a closed flag, and dots as (x, y, r)."""
    toks = d.split()
    subs, dots = [], []
    cur = None
    i = 0

    def ensure():
        nonlocal cur
        if cur is None:
            cur = {"pts": [], "closed": False}
            subs.append(cur)

    while i < len(toks):
        op = toks[i]
        i += 1
        if op == "M":
            cur = {"pts": [(float(toks[i]), float(toks[i + 1]))], "closed": False}
            subs.append(cur)
            i += 2
        elif op == "L":
            ensure()
            cur["pts"].append((float(toks[i]), float(toks[i + 1])))
            i += 2
        elif op == "Q":
            ensure()
            (x0, y0) = cur["pts"][-1]
            cx, cy, x, y = map(float, toks[i:i + 4])
            i += 4
            for k in range(1, 17):
                t = k / 16
                cur["pts"].append(((1 - t) ** 2 * x0 + 2 * (1 - t) * t * cx + t * t * x,
                                   (1 - t) ** 2 * y0 + 2 * (1 - t) * t * cy + t * t * y))
        elif op == "C":
            ensure()
            (x0, y0) = cur["pts"][-1]
            ax, ay, bx, by, x, y = map(float, toks[i:i + 6])
            i += 6
            for k in range(1, 17):
                t = k / 16
                u = 1 - t
                cur["pts"].append((u ** 3 * x0 + 3 * u * u * t * ax + 3 * u * t * t * bx + t ** 3 * x,
                                   u ** 3 * y0 + 3 * u * u * t * ay + 3 * u * t * t * by + t ** 3 * y))
        elif op == "A":
            cx, cy, rx, ry, a0, a1 = map(float, toks[i:i + 6])
            i += 6
            n = max(4, int(math.ceil(abs(a1 - a0) / 10)))
            pts = []
            for k in range(n + 1):
                a = math.radians(a0 + (a1 - a0) * k / n)
                pts.append((cx + rx * math.cos(a), cy + ry * math.sin(a)))
            if cur is None:
                cur = {"pts": pts, "closed": False}
                subs.append(cur)
            else:
                cur["pts"].extend(pts)
        elif op == "D":
            dots.append((float(toks[i]), float(toks[i + 1]), float(toks[i + 2])))
            i += 3
        elif op == "Z":
            if cur is not None:
                cur["closed"] = True
            cur = None
        else:
            raise ValueError(f"unknown path command {op!r}")
    return subs, dots


def preview(set_, out, cell=96, lit=False):
    try:
        from PIL import Image, ImageDraw
    except ImportError:  # pragma: no cover - the preview is a convenience
        print("preview needs Pillow", file=sys.stderr)
        return
    cols = 7
    rows = (len(set_) + cols - 1) // cols
    img = Image.new("RGB", (cols * cell, rows * (cell + 18)), (10, 10, 14))
    draw = ImageDraw.Draw(img)
    unit = cell / GRID
    for n, ic in enumerate(set_):
        ox = (n % cols) * cell
        oy = (n // cols) * (cell + 18)
        safe = [ox + SAFE * unit, oy + SAFE * unit, ox + (GRID - SAFE) * unit, oy + (GRID - SAFE) * unit]
        draw.rectangle(safe, outline=(40, 40, 60))
        draw.line([ox + 12 * unit, oy, ox + 12 * unit, oy + cell], fill=(30, 30, 44))
        draw.line([ox, oy + 12 * unit, ox + cell, oy + 12 * unit], fill=(30, 30, 44))
        ink = (53, 224, 255) if lit else (221, 244, 255)
        for p in ic["paths"]:
            when = p.get("when", "always")
            if (when == "lit") != lit and when != "always":
                continue
            a = p.get("a", 1.0)
            col = tuple(int(c * a + 12 * (1 - a)) for c in ink)
            w = (DETAIL if p.get("w") == "detail" else STROKE) * unit
            subs, dots = flatten(p["d"])
            for s in subs:
                pts = [(ox + x * unit, oy + y * unit) for x, y in s["pts"]]
                if p.get("fill"):
                    draw.polygon(pts, fill=col)
                else:
                    if s["closed"]:
                        pts = pts + [pts[0]]
                    draw.line(pts, fill=col, width=int(round(w)), joint="curve")
                    for e in (pts[0], pts[-1]):
                        draw.ellipse([e[0] - w / 2, e[1] - w / 2, e[0] + w / 2, e[1] + w / 2], fill=col)
            for x, y, r in dots:
                draw.ellipse([ox + (x - r) * unit, oy + (y - r) * unit, ox + (x + r) * unit, oy + (y + r) * unit], fill=col)
        draw.text((ox + 4, oy + cell + 2), ic["name"], fill=(160, 160, 180))
    img.save(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--out", default="assets/icons/controls.toml")
    ap.add_argument("--preview", default=None, help="write a PNG contact sheet of the set")
    ap.add_argument("--lit", action="store_true", help="preview the lit state")
    ap.add_argument("--check", action="store_true", help="only verify the file is current")
    args = ap.parse_args()
    set_ = icons()
    text = toml_text(set_)
    if args.check:
        with open(args.out, encoding="utf-8") as f:
            if f.read() != text:
                print(f"{args.out} is out of date: run tools/gen_icons.py", file=sys.stderr)
                return 1
        return 0
    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"wrote {args.out}: {len(set_)} icons")
    if args.preview:
        preview(set_, args.preview, lit=args.lit)
        print(f"wrote {args.preview}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
