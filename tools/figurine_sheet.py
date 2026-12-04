#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Contact sheets of the piece figurines, shot with the game's own capture tool (M28).

Loads the `figurines` test fixture (tests/data/variants/figurines.toml: the eight sculptural
archetypes two cells apart on two diagonals of a 16x16 board), places the capture camera on
each piece in turn with `--board-eye` / `--board-aim` (board cells, z up, a1 at the origin,
one cell per unit) and shoots it from the player's side (front), the side it faces (the knight's
face), the back, above and an oblique angle, then tiles the crops into one bright sheet per
colour and theme with ImageMagick.

    tools/figurine_sheet.py --gui build/dev/src/gui/endspielzero_gui --out out/m28/after
    tools/figurine_sheet.py ... --figurines 0 --out out/m28/before   # the old primitives
    tools/figurine_sheet.py ... --only white-console --pieces pawn,knight --views front
    tools/figurine_sheet.py ... --distance 6.25 --zoom 4 --out out/m28/small
                                 # the pieces about 64 px tall (the game's size, drawn at
                                 # the level of detail that size gets), crops blown up 4x

Run it through the gfx shell (the GUI needs Vulkan). What the sheet shows is exactly what
the game draws: the same meshes, materials, lights and post-processing as a game.
"""
import argparse
import math
import os
import subprocess
import sys

PIECES = ["pawn", "knight", "bishop", "rook", "queen", "king", "unicorn", "chevron"]
# (name, azimuth degrees, elevation degrees). Azimuth 0 is the player's side (-y), 90 the
# +x side the knight faces.
VIEWS = [
    ("front", 0.0, 14.0),
    ("side", 90.0, 14.0),
    ("back", 180.0, 14.0),
    ("top", 20.0, 72.0),
    ("oblique", 40.0, 38.0),
]
# The archetype heights (render::piece_mesh's contract): the aim is mid-piece and the
# distance grows with the height, so a pawn and a king both fill about half the frame -
# roughly six times their size in a 1600x900 game frame, well past the 4x the spec asks.
HEIGHT = {"pawn": 0.62, "knight": 0.88, "bishop": 0.96, "rook": 0.86, "queen": 1.05,
          "king": 1.18, "unicorn": 1.00, "chevron": 0.62}
SIZE = 800
CROP_W, CROP_H = 440, 540


def cell_of(piece, colour):
    i = PIECES.index(piece)
    f = 2 * i
    r = 2 * i if colour == "white" else (2 * i + 8) % 16
    return f, r


def camera_for(piece, colour, azimuth, elevation, distance_scale=1.0):
    f, r = cell_of(piece, colour)
    h = HEIGHT[piece]
    aim = (float(f), float(r), 0.05 + 0.45 * h)
    distance = (1.5 + 1.2 * h) * distance_scale
    az = math.radians(azimuth)
    el = math.radians(elevation)
    d = (math.sin(az) * math.cos(el), -math.cos(az) * math.cos(el), math.sin(el))
    eye = tuple(a + c * distance for a, c in zip(aim, d))
    return "%.4f,%.4f,%.4f" % eye, "%.4f,%.4f,%.4f" % aim


def shoot(gui, workdir, out_ppm, colour, piece, view, theme, figurines, extra,
          distance_scale=1.0):
    name, az, el = view
    eye, aim = camera_for(piece, colour, az, el, distance_scale)
    cmd = [gui, "figurines", "--variants-dir", "tests/data/variants", "--cinema",
           "--hud-framing", "0", "--lab", "0", "--theme", theme, "--figurines",
           "1" if figurines else "0", "--width", str(SIZE), "--height", str(SIZE),
           "--board-eye", eye, "--board-aim", aim, "--shot", out_ppm] + extra
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy")
    subprocess.run(cmd, cwd=workdir, check=True, stdout=subprocess.DEVNULL, env=env)


def label(path, text):
    subprocess.run(["magick", path, "-gravity", "north", "-font", "DejaVu-Sans", "-fill",
                    "white", "-undercolor", "#00000080", "-pointsize", "22", "-annotate",
                    "+0+6", text, path], check=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--gui", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--figurines", default="1", choices=["0", "1"],
                    help="1 the generated bodies (default), 0 the old primitives")
    ap.add_argument("--only", action="append", default=[],
                    help="sheet names: white-console black-console white-manifold "
                         "black-manifold")
    ap.add_argument("--pieces", default=",".join(PIECES))
    ap.add_argument("--views", default=",".join(v[0] for v in VIEWS))
    ap.add_argument("--extra", default="", help="extra GUI flags, space separated")
    ap.add_argument("--distance", type=float, default=1.0,
                    help="camera distance multiplier; 6.25 puts a piece at about 64 px")
    ap.add_argument("--zoom", type=int, default=1,
                    help="crop 1/zoom of the usual window and blow it up zoom times "
                         "(nearest neighbour), so the tiles stay the same size")
    args = ap.parse_args()
    workdir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    gui = os.path.abspath(args.gui)
    os.makedirs(args.out, exist_ok=True)
    sheets = [("white-console", "white", "console"), ("black-console", "black", "console"),
              ("white-manifold", "white", "manifold"),
              ("black-manifold", "black", "manifold")]
    if args.only:
        sheets = [s for s in sheets if s[0] in args.only]
    pieces = [p for p in PIECES if p in args.pieces.split(",")]
    views = [v for v in VIEWS if v[0] in args.views.split(",")]
    extra = args.extra.split()
    for sheet, colour, theme in sheets:
        tiles = []
        for piece in pieces:
            for view in views:
                base = os.path.join(args.out, "%s-%s-%s" % (sheet, piece, view[0]))
                shoot(gui, workdir, base + ".ppm", colour, piece, view, theme,
                      args.figurines == "1", extra, args.distance)
                zoom = max(1, args.zoom)
                cw, ch = CROP_W // zoom, CROP_H // zoom
                subprocess.run(["magick", base + ".ppm", "-crop",
                                "%dx%d+%d+%d" % (cw, ch, (SIZE - cw) // 2,
                                                 (SIZE - ch) // 2 - 30 // zoom),
                                "+repage", "-filter", "point", "-resize",
                                "%d%%" % (100 * zoom), base + ".png"], check=True)
                os.remove(base + ".ppm")
                label(base + ".png", "%s %s" % (piece, view[0]))
                tiles.append(base + ".png")
        out = os.path.join(args.out, "sheet-%s.png" % sheet)
        subprocess.run(["magick", "montage"] + tiles + ["-tile", "%dx" % len(views),
                        "-geometry", "+2+2", "-background", "#202020", out], check=True)
        for t in tiles:
            os.remove(t)
        print("wrote", out)


if __name__ == "__main__":
    sys.exit(main())
