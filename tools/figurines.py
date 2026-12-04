#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The figurine generator (M28): the shipped piece bodies as `PieceModel` TOML.

Writes one file per sculptural archetype into `assets/pieces/` - dome (pawn), wedge
(knight), spire (bishop), tower (rook), crown (queen), monolith (king), horn (unicorn and
the other pieces that only exist above two dimensions) and chevron (the backward pawn) -
in exactly the form `io::bodyFromToml` reads and the piece designer's BODY tab edits. The
game loads them at start-up (`io::loadFigurines`) and draws every piece of that archetype
from them; a missing file falls back to the old primitive body, so a variant is never
unplayable for want of a model.

Deterministic: the same script gives byte-identical files. Standard library only.

    tools/figurines.py                 # writes assets/pieces/*.toml
    tools/figurines.py --out DIR       # elsewhere (the tests do not need this)
    tools/figurines.py --check         # exit 1 if the shipped files are stale

Every piece is authored here in the game's own local units - the cell is 1, z up, the
shared foot radius `kPieceFootRadius` 0.34 and the archetype heights 0.62 (pawn) ..
1.18 (king) - and then written as integer permille of a box whose height is the piece's
height (`scale`), so the designer's 0..1000 box stays what it was and no float reaches the
asset. The lathe profile is walked anticlockwise in the (radius, height) plane from the
foot's centre: out along the foot, up the outside and back to the axis at the top; curves
are sampled as short straight runs - beads, coves, fillets and balls - finely enough that
the smooth-shaded sweep reads as turned wood and no run is longer than a crease.

Why these forms: a pawn is a ball on a collared stem; a knight a horse head in profile
(muzzle with its mouth and nostrils, two ears, a mane of strands down the crest, neck)
carved from a rounded slab; a bishop a mitre, lens-shaped with
its diagonal slit, which the format can state because an element may be rounded toward
its faces (`round`); a rook a battlemented cup; a queen a coronet of points and balls
round a domed crown; a king a cross on a knob. The chevron keeps the pawn's base, stem
and collar and hollows the head into an upturned bowl - that bowl is its mark: a pawn
that turns the other way.
"""
import argparse
import math
import os
import sys

FOOT = 0.34  # render::kPieceFootRadius: the contract every piece's footprint keeps
SEGMENTS = 48  # angular segments of every lathe; 7.5 degrees between facets


def ell(cx, cy, a, b, t0, t1, n):
    """n+1 points along an elliptical arc, angles in degrees, inclusive of both ends."""
    out = []
    for i in range(n + 1):
        t = math.radians(t0 + (t1 - t0) * i / n)
        out.append((cx + a * math.cos(t), cy + b * math.sin(t)))
    return out


class Profile:
    """An anticlockwise outline in the (radius, height) plane, built run by run."""

    def __init__(self):
        self.pts = [(0.0, 0.0)]

    def to(self, x, y):
        self.pts.append((x, y))
        return self

    def arc(self, cx, cy, a, b, t0, t1, n):
        for p in ell(cx, cy, a, b, t0, t1, n)[1:]:
            self.pts.append(p)
        return self

    def bead(self, x, y, r, n=6):
        """A half-round bead bulging outward, from (x, y - r) over to (x, y + r)."""
        return self.arc(x, y, r, r, -90, 90, n)

    def fillet(self, x, y, r, n=4):
        """A convex quarter-round at a plinth's top edge: from (x, y) to (x - r, y + r)."""
        return self.arc(x - r, y, r, r, 0, 90, n)

    def cove(self, x1, y1, n=5):
        """A concave sweep from the current point inward and up to (x1, y1)."""
        x0, y0 = self.pts[-1]
        return self.arc(x0, y1, x0 - x1, y1 - y0, -90, -180, n)

    def ball(self, cz, r, n=10):
        """A ball on the axis, centred at height cz, joined from the current point's
        height (the neck below it) and closed at the top of the axis."""
        t0 = math.degrees(math.asin(max(-1.0, min(1.0, (self.pts[-1][1] - cz) / r))))
        return self.arc(0.0, cz, r, r, t0, 90, n)


def base(p, h_plinth=0.035, fillet=0.045, shoulder=None, waist=(0.13, 0.22), n_cove=5):
    """The shared foot: a plinth of the contract radius, a rounded edge, a flat shoulder
    and a cove sweeping in to the waist. Every piece stands on this, which is what makes
    an army look like a set."""
    p.to(FOOT, 0.0).to(FOOT, h_plinth).fillet(FOOT, h_plinth, fillet)
    sx = shoulder if shoulder is not None else FOOT - fillet - 0.045
    p.to(sx, h_plinth + fillet)
    p.cove(waist[0], waist[1], n_cove)
    return p


def collar(p, r_out, y, thick, round_r, r_in):
    """A flat collar disc: out under it, up its wall, a rounded top edge, and in to r_in."""
    p.to(r_out, y).to(r_out, y + thick - round_r)
    p.arc(r_out - round_r, y + thick - round_r, round_r, round_r, 0, 90, 3)
    p.to(r_in, y + thick)
    return p


# ---------------------------------------------------------------------------
# the pieces, in local units
# ---------------------------------------------------------------------------


def pawn():
    h = 0.62
    p = Profile()
    base(p, waist=(0.125, 0.19))
    p.bead(0.125, 0.235, 0.04)
    p.to(0.105, 0.40)
    collar(p, 0.165, 0.40, 0.045, 0.02, 0.083)
    p.to(0.083, 0.465)
    p.ball(0.52, 0.10)
    return dict(name="dome", height=h, profile=p.pts, symmetry="full", elements=[])


def chevron():
    """The backward pawn: the pawn to the collar, then a bowl where the ball would be."""
    h = 0.62
    p = Profile()
    base(p, waist=(0.125, 0.19))
    p.bead(0.125, 0.235, 0.04)
    p.to(0.105, 0.40)
    collar(p, 0.165, 0.40, 0.045, 0.02, 0.083)
    p.to(0.083, 0.465)
    # The bowl's outside swells up, a rounded rim, then the inside falls to the floor.
    p.arc(0.083, 0.595, 0.09, 0.13, -90, 0, 5)  # out to (0.173, 0.595)
    p.to(0.173, 0.605)
    p.arc(0.158, 0.605, 0.015, 0.015, 0, 180, 4)  # the rim, over to (0.143, 0.605)
    p.arc(0.0, 0.605, 0.143, 0.10, 0, -90, 5)  # the inside down to (0, 0.505)
    return dict(name="chevron", height=h, profile=p.pts, symmetry="full", elements=[])


def centroid(pts):
    """The area centroid of an outline - the point `render::prism` scales a rounded
    element's cross-sections about, so a part placed on the lofted side must know it."""
    a2 = cx = cy = 0.0
    for (p, q) in zip(pts, pts[1:] + pts[:1]):
        c = p[0] * q[1] - q[0] * p[1]
        a2 += c
        cx += (p[0] + q[0]) * c
        cy += (p[1] + q[1]) * c
    return cx / (3.0 * a2), cy / (3.0 * a2)


def on_side(outline, q, lateral, thickness, rounding, sink=0.0):
    """Where the lofted side wall of a rounded element passes at depth `lateral`: the
    outline point `q` scaled about the centroid as `render::prism` scales the
    cross-section there, `1 - round * (1 - sqrt(1 - t^2))`, moved `sink` toward the
    centroid. A small part (an eye, a nostril) centred here sits in the surface, half
    in and half out, which is what the fused/visible tests require of it."""
    c = centroid(outline)
    t = min(1.0, abs(lateral) / (0.5 * thickness))
    s = 1.0 - rounding * (1.0 - math.sqrt(max(0.0, 1.0 - t * t)))
    s = max(0.0, s - sink)
    return c[0] + (q[0] - c[0]) * s, c[1] + (q[1] - c[1]) * s


def dot_ball(cx, cy, r, n=7):
    """A small ball's outline (a near-circle) with its box starting at y = 0, placed so
    its centre lands at (cx, cy) once the element is anchored at height cy - r."""
    pts = ell(0.0, 0.0, r, r, 0, 360 - 360 // (n + 1), n)
    return [(x + cx, y + r) for (x, y) in pts]


def knight():
    """A horse's head in profile, carved from a rounded slab (M28), with the parts M28b
    adds so it reads as a horse from every side: two ears (one element, mirrored), a mane
    of six tapering strands along the crest of the neck, a mouth cut into the muzzle, and
    a nostril on each side of the nose beside the two eyes."""
    h = 0.88
    p = Profile()
    base(p, waist=(0.14, 0.21))
    p.bead(0.14, 0.245, 0.035)
    p.to(0.155, 0.34).to(0.18, 0.39)
    collar(p, 0.21, 0.39, 0.045, 0.02, 0.0)
    # The head, anticlockwise from the neck's base: up the throat and jaw, the chin, the
    # mouth notch and the upper lip, the nose bridge and forehead, the rounded poll the
    # ears stand on, then down the crest of the neck, where the mane roots.
    head_x, head_z, head_thick, head_round = 0.0, 0.40, 0.26, 500
    crest = [(-0.040, 0.425), (-0.072, 0.385), (-0.098, 0.330), (-0.126, 0.270),
             (-0.150, 0.205), (-0.168, 0.135), (-0.180, 0.065)]
    head = [
        (-0.175, 0.000), (0.140, 0.000), (0.180, 0.080), (0.200, 0.160), (0.255, 0.215),
        (0.285, 0.250), (0.262, 0.262), (0.290, 0.278), (0.282, 0.330), (0.240, 0.355),
        (0.170, 0.390), (0.120, 0.425), (0.070, 0.445), (0.010, 0.445),
    ] + crest
    elements = [dict(outline=head, radius=head_x, height=head_z, lateral=0.0,
                     thickness=head_thick, tangent=False, round=head_round)]
    # The ears: a leaf in the profile plane, rooted 0.045 into the poll, mirrored to the
    # two sides of the head. Their tips are the piece's top (0.88).
    ear = [(-0.040, 0.000), (0.040, 0.000), (0.046, 0.040), (0.022, 0.095),
           (-0.004, 0.100), (-0.040, 0.062)]
    elements.append(dict(outline=ear, radius=0.045, height=0.78, lateral=0.06,
                         thickness=0.045, tangent=False, round=400))
    # The mane: one tapering strand per crest edge, rooted 0.03 into the neck and combed
    # down it. v1 stood the strands straight out of the crest and read as a dragon's
    # spines; v2 leaned them 37 degrees and still did; v3 (review round 1) lays each
    # strand along the neck - the tip 0.9 of a strand's length down the crest for 0.32
    # out of it, 70 degrees off the normal - so it overlaps the root of the next and the
    # ridge reads as one serrated edge of hair. Narrower than the head, so it stands as
    # a ridge along the mid-plane; each strand is its own element (mirror symmetry with
    # no lateral offset places exactly one copy), and neighbours alternate in thickness
    # so no two flat faces share a plane where one strand overlaps the next.
    for i, (a, b) in enumerate(zip(crest, crest[1:])):
        mx, my = 0.5 * (a[0] + b[0]), 0.5 * (a[1] + b[1])
        ex, ey = b[0] - a[0], b[1] - a[1]
        el = math.hypot(ex, ey)
        ex, ey = ex / el, ey / el
        nx, ny = ey, -ex  # outward: to the right of the anticlockwise travel
        w, sink, length = 0.026, 0.03, 0.09

        def at(along, out):
            return (mx + ex * along + nx * out, my + ey * along + ny * out)

        strand = [at(-w, -sink), at(w, -sink), at(w + 0.45 * length, 0.16 * length),
                  at(0.9 * length, 0.32 * length), at(-w + 0.35 * length, 0.24 * length)]
        elements.append(dict(outline=strand, radius=0.0, height=head_z, lateral=0.0,
                             thickness=0.10 if i % 2 == 0 else 0.086, tangent=False,
                             round=500))
    # The eyes and nostrils: small balls set in the lofted cheek, mirrored. `on_side`
    # puts each centre exactly where the head's side wall passes at that depth.
    for (q, lateral, r) in (((0.205, 0.372), 0.10, 0.014),   # the eye, under the brow
                            ((0.287, 0.302), 0.078, 0.011)):  # the nostril, above the lip
        x, z = on_side(head, q, lateral, head_thick, head_round / 1000.0)
        elements.append(dict(outline=dot_ball(0.0, 0.0, r), radius=head_x + x,
                             height=head_z + z - r, lateral=lateral, thickness=2 * r,
                             tangent=False, round=1000))
    return dict(name="wedge", height=h, profile=p.pts, symmetry="mirror",
                elements=elements)


def bishop():
    h = 0.96
    p = Profile()
    base(p, waist=(0.13, 0.22))
    p.bead(0.13, 0.255, 0.035)
    p.to(0.145, 0.36).to(0.14, 0.44).to(0.125, 0.52).to(0.115, 0.57)
    collar(p, 0.17, 0.57, 0.045, 0.02, 0.09)
    p.to(0.09, 0.64)
    p.arc(0.0, 0.64, 0.09, 0.08, 0, 90, 4)  # a dome inside the mitre
    # The mitre: an ogive in the radial plane with its diagonal slit, extruded round the
    # piece and rounded fully toward both faces, so it is a lens - pointed at the front
    # and back like the hat it is named after, round in plan - with the slit cut clean
    # through from the front. Its foot is sunk into the collar and the body.
    right = [(0.100, 0.000), (0.125, 0.035), (0.140, 0.080), (0.145, 0.130),
             (0.140, 0.180), (0.128, 0.225),
             # the slit: lower lip, in along its floor, back out along its ceiling
             (0.126, 0.232), (-0.030, 0.118), (-0.050, 0.150), (0.112, 0.272),
             (0.100, 0.300), (0.072, 0.340), (0.040, 0.375), (0.020, 0.400), (0.0, 0.410)]
    # The left side carries no slit: mirror only the ogive's own edge points.
    left = [(-x, y) for (x, y) in reversed(right)
            if x > 0.0 and (x, y) not in {(0.126, 0.232), (0.112, 0.272)}]
    mitre = right + left
    return dict(
        name="spire", height=h, profile=p.pts, symmetry="mirror", elements=[
            dict(outline=mitre, radius=0.0, height=0.55, lateral=0.0, thickness=0.26,
                 tangent=False, round=1000),
        ])


def rook():
    h = 0.86
    p = Profile()
    base(p, waist=(0.19, 0.20))
    p.to(0.185, 0.57)
    p.bead(0.185, 0.595, 0.025, 4)
    p.to(0.19, 0.64)
    p.arc(0.19, 0.70, 0.08, 0.06, -90, 0, 4)  # a cove flaring out to (0.27, 0.70)
    p.to(0.27, 0.775)
    p.arc(0.265, 0.775, 0.005, 0.005, 0, 90, 2)
    p.to(0.20, 0.78)  # across the rim
    p.to(0.20, 0.735).to(0.0, 0.735)  # down into the cup and across its floor
    merlon = [(-0.070, 0.0), (0.070, 0.0), (0.070, 0.085), (0.058, 0.10), (-0.058, 0.10),
              (-0.070, 0.085)]
    return dict(
        name="tower", height=h, profile=p.pts, symmetry="kfold", k=6, elements=[
            dict(outline=merlon, radius=0.235, height=0.76, lateral=0.0, thickness=0.062,
                 tangent=True, round=250),
        ])


def queen():
    h = 1.05
    p = Profile()
    base(p, waist=(0.165, 0.24))
    p.bead(0.165, 0.275, 0.035)
    p.to(0.16, 0.40).to(0.14, 0.52).to(0.125, 0.64)
    p.bead(0.125, 0.69, 0.045, 6)
    p.to(0.13, 0.75)
    p.arc(0.13, 0.80, 0.09, 0.05, -90, 0, 4)  # flare out to (0.22, 0.80)
    p.to(0.22, 0.835)
    p.arc(0.215, 0.835, 0.005, 0.005, 0, 90, 2)
    p.to(0.16, 0.84).to(0.16, 0.805)  # across the rim and down inside
    p.arc(0.0, 0.805, 0.16, 0.13, 0, 70, 6)  # the dome up to about (0.055, 0.927)
    p.to(0.045, 0.94)
    p.ball(0.995, 0.055, 9)
    point = [(-0.045, 0.0), (0.045, 0.0), (0.028, 0.095), (0.026, 0.105)]
    point += [(0.0 + 0.028 * math.cos(math.radians(a)), 0.125 + 0.028 * math.sin(math.radians(a)))
              for a in (-45, -15, 15, 45, 75, 105, 135, 165, 195, 225)]
    point += [(-0.026, 0.105), (-0.028, 0.095)]
    return dict(
        name="crown", height=h, profile=p.pts, symmetry="kfold", k=8, elements=[
            dict(outline=point, radius=0.19, height=0.80, lateral=0.0, thickness=0.05,
                 tangent=True, round=500),
        ])


def king():
    h = 1.18
    p = Profile()
    base(p, waist=(0.17, 0.25))
    p.bead(0.17, 0.285, 0.035)
    p.to(0.165, 0.42).to(0.145, 0.56).to(0.13, 0.70)
    p.bead(0.13, 0.75, 0.045, 6)
    p.to(0.135, 0.81)
    p.arc(0.135, 0.86, 0.075, 0.05, -90, 0, 4)  # flare out to (0.21, 0.86)
    p.to(0.21, 0.895)
    p.arc(0.205, 0.895, 0.005, 0.005, 0, 90, 2)
    p.to(0.15, 0.90).to(0.15, 0.865)
    p.arc(0.0, 0.865, 0.15, 0.11, 0, 72, 6)  # the dome up to about (0.046, 0.97)
    p.to(0.04, 0.985).to(0.04, 1.015)  # the knob the cross stands in
    p.arc(0.0, 1.015, 0.04, 0.025, 0, 90, 3)
    post = [(-0.028, 0.0), (0.028, 0.0), (0.028, 0.205), (-0.028, 0.205)]
    arm = [(-0.095, 0.0), (0.095, 0.0), (0.095, 0.056), (-0.095, 0.056)]
    return dict(
        name="monolith", height=h, profile=p.pts, symmetry="mirror", elements=[
            dict(outline=post, radius=0.0, height=0.975, lateral=0.0, thickness=0.056,
                 tangent=False, round=250),
            dict(outline=arm, radius=0.0, height=1.075, lateral=0.0, thickness=0.050,
                 tangent=False, round=250),
        ])


def horn():
    h = 1.00
    p = Profile()
    base(p, waist=(0.15, 0.23))
    p.bead(0.15, 0.265, 0.035)
    p.to(0.16, 0.40).to(0.17, 0.46)
    collar(p, 0.19, 0.46, 0.08, 0.025, 0.10)  # a tall shoulder the fins grow from
    p.to(0.10, 0.56)
    # The horn: a long taper with three rings, which is as near a spiral as a lathe gets.
    for (r1, y1) in ((0.08, 0.66), (0.058, 0.78), (0.034, 0.88)):
        p.to(r1 - 0.004, y1 - 0.012).bead(r1 - 0.004, y1, 0.012, 3)
    p.to(0.03, 0.905).to(0.0, 1.00)
    fin = [(0.0, 0.0), (0.15, 0.02), (0.21, 0.075), (0.16, 0.13), (0.05, 0.11), (0.0, 0.09)]
    return dict(
        name="horn", height=h, profile=p.pts, symmetry="kfold", k=3, elements=[
            dict(outline=fin, radius=0.09, height=0.465, lateral=0.0, thickness=0.03,
                 tangent=False, round=500),
        ])


PIECES = [pawn, knight, bishop, rook, queen, king, horn, chevron]

# ---------------------------------------------------------------------------
# checks, permille conversion and the TOML form
# ---------------------------------------------------------------------------


def cross(o, a, b):
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])


def segments_cross(a, b, c, d):
    def sgn(v):
        return (v > 0) - (v < 0)

    def on(a, b, p):
        return (min(a[0], b[0]) <= p[0] <= max(a[0], b[0])
                and min(a[1], b[1]) <= p[1] <= max(a[1], b[1]))

    d1, d2, d3, d4 = sgn(cross(a, b, c)), sgn(cross(a, b, d)), sgn(cross(c, d, a)), sgn(cross(c, d, b))
    if d1 != d2 and d3 != d4:
        return True
    return ((d1 == 0 and on(a, b, c)) or (d2 == 0 and on(a, b, d)) or
            (d3 == 0 and on(c, d, a)) or (d4 == 0 and on(c, d, b)))


def check_outline(pts, what, allow_negative_x):
    """The same rules `assets::validate` applies, so a bad outline fails here, not in
    the game."""
    n = len(pts)
    if n < 3:
        raise SystemExit("%s: fewer than three points" % what)
    for (x, y) in pts:
        lo = -1000 if allow_negative_x else 0
        if not (lo <= x <= 1000 and 0 <= y <= 1000):
            raise SystemExit("%s: (%d, %d) leaves the box" % (what, x, y))
    for i in range(n):
        a, b = pts[i], pts[(i + 1) % n]
        if a == b:
            raise SystemExit("%s: zero-length edge at %d" % (what, i))
        for j in range(i + 1, n):
            if (j + 1) % n == i or (i + 1) % n == j:
                continue
            if segments_cross(a, b, pts[j], pts[(j + 1) % n]):
                raise SystemExit("%s: crosses itself between %d and %d" % (what, i, j))
    if sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(pts, pts[1:] + pts[:1])) == 0:
        raise SystemExit("%s: encloses no area" % what)


def permille(piece):
    """Local units to the integer box: x and y as permille of the piece's height."""
    h = piece["height"]

    def pm(v):
        return int(round(v / h * 1000.0))

    def pts(seq):
        out = []
        for (x, y) in seq:
            q = (pm(x), pm(y))
            if not out or out[-1] != q:
                out.append(q)
        while len(out) > 1 and out[0] == out[-1]:
            out.pop()
        return out

    profile = pts(piece["profile"])
    for (x, y) in profile:
        if x > pm(FOOT):
            raise SystemExit("%s: the profile is wider than the foot at (%d, %d)"
                             % (piece["name"], x, y))
    check_outline(profile, piece["name"] + " profile", False)
    if max(y for (_, y) in profile) != 1000 and not piece["elements"]:
        raise SystemExit("%s: the profile does not reach the top of the box" % piece["name"])
    elements = []
    for i, e in enumerate(piece["elements"]):
        o = pts(e["outline"])
        check_outline(o, "%s element %d" % (piece["name"], i + 1), True)
        elements.append(dict(outline=o, radius=pm(e["radius"]), height=pm(e["height"]),
                             lateral=pm(e["lateral"]), thickness=pm(e["thickness"]),
                             tangent=e["tangent"], round=int(e["round"])))
    top = max([y for (_, y) in profile] +
              [e["height"] + y for e in elements for (_, y) in e["outline"]])
    if top != 1000:
        raise SystemExit("%s: the piece tops out at %d, not 1000" % (piece["name"], top))
    return dict(name=piece["name"], scale=int(round(h * 1000.0)), profile=profile,
                symmetry=piece["symmetry"], k=piece.get("k", 4), elements=elements)


def toml_points(pts):
    return "[" + ", ".join("[%d, %d]" % p for p in pts) + "]"


def emit(piece):
    lines = [
        "# SPDX-License-Identifier: GPL-3.0-or-later",
        "#",
        "# %s - a shipped piece body (M28). GENERATED by tools/figurines.py; edit the"
        % piece["name"],
        "# generator, not this file. Integer permille of a box `scale` thousandths of a cell",
        "# tall; read by io::bodyFromToml, drawn by render::assembleModel.",
        "",
        'name = "%s"' % piece["name"],
        "segments = %d" % SEGMENTS,
        'symmetry = "%s"' % piece["symmetry"],
        "k = %d" % piece["k"],
        "scale = %d" % piece["scale"],
        "smooth = true",
        "profile = %s" % toml_points(piece["profile"]),
    ]
    for e in piece["elements"]:
        lines += ["", "[[element]]", "outline = %s" % toml_points(e["outline"]),
                  "radius = %d" % e["radius"], "height = %d" % e["height"]]
        if e["lateral"]:
            lines.append("lateral = %d" % e["lateral"])
        lines.append("thickness = %d" % e["thickness"])
        if e["tangent"]:
            lines.append("tangent = true")
        if e["round"]:
            lines.append("round = %d" % e["round"])
    return "\n".join(lines) + "\n"


def main():
    ap = argparse.ArgumentParser()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument("--out", default=os.path.join(root, "assets", "pieces"))
    ap.add_argument("--check", action="store_true",
                    help="compare with the files on disk instead of writing them")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    stale = []
    for make in PIECES:
        piece = permille(make())
        text = emit(piece)
        path = os.path.join(args.out, piece["name"] + ".toml")
        if args.check:
            try:
                with open(path, encoding="utf-8") as f:
                    if f.read() != text:
                        stale.append(path)
            except OSError:
                stale.append(path)
            continue
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
        print("wrote", path)
    if stale:
        print("stale:", *stale, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
