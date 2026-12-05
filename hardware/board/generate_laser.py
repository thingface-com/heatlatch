# Laser files for LightBurn, from heatlatch.kicad_pcb (runs on KiCad's Python).
# Each file has ONE filled black shape = where the laser burns (fill, even-odd rule), already mirrored (copper side
# seen from the front), 1:1 scale in mm, and the board outline in red (a separate layer, to align/frame).
#   laser_copper_*: burns the paint where the copper is removed (everything but tracks, pads and plane), with a dot
#                   at the centre of each hole to guide the drill bit.
#   laser_mask_*:   burns the solder mask where the copper stays exposed for soldering (pads and mains tracks),
#                   with a margin.
# It also writes 1000 DPI PNGs (black = burn) for LightBurn's image mode.
# Usage: python generate_laser.py [output_folder]   (generate_fabrication.py calls it)
import math
import os
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, "heatlatch.kicad_pcb")
MAX_ERROR = pcbnew.FromMM(0.005)   # maximum error when approximating arcs
DRILL_DOT = 0.5                    # mm, diameter of the copper-free dot at the centre of the holes
MASK_MARGIN = 0.1                  # mm, the mask opening goes this far beyond the copper (alignment tolerance)
DPI = 1000
mm = pcbnew.FromMM


def union(polys):
    total = pcbnew.SHAPE_POLY_SET()
    for p in polys:
        total.BooleanAdd(p)
    total.Simplify()
    return total


def copper(board, layer):
    polys = []
    for t in board.GetTracks():
        if t.IsOnLayer(layer):
            p = pcbnew.SHAPE_POLY_SET()
            t.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
            polys.append(p)
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            if pad.IsOnLayer(layer):
                p = pcbnew.SHAPE_POLY_SET()
                pad.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
                polys.append(p)
    for z in board.Zones():
        if z.IsOnLayer(layer) and not z.GetIsRuleArea():
            polys.append(pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(layer)))
    for d in board.GetDrawings():
        if d.IsOnLayer(layer):
            p = pcbnew.SHAPE_POLY_SET()
            d.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
            polys.append(p)
    return union(polys)


def mask_openings(board, layer):
    polys = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            if pad.IsOnLayer(layer):
                p = pcbnew.SHAPE_POLY_SET()
                pad.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
                polys.append(p)
        for d in fp.GraphicalItems():
            if d.IsOnLayer(layer):
                p = pcbnew.SHAPE_POLY_SET()
                d.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
                polys.append(p)
    for d in board.GetDrawings():
        if d.IsOnLayer(layer):
            p = pcbnew.SHAPE_POLY_SET()
            d.TransformShapeToPolygon(p, layer, 0, MAX_ERROR, pcbnew.ERROR_OUTSIDE)
            polys.append(p)
    total = union(polys)
    total.Inflate(mm(MASK_MARGIN), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, MAX_ERROR, True)
    return total


def drill_dots(board):
    polys = []
    for fp in board.GetFootprints():
        for pad in fp.Pads():
            if pad.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                p = pcbnew.SHAPE_POLY_SET()
                p.NewOutline()
                c, r = pad.GetPosition(), mm(DRILL_DOT / 2)
                for k in range(32):
                    a = 2 * math.pi * k / 32
                    p.Append(int(c.x + r * math.cos(a)), int(c.y + r * math.sin(a)))
                polys.append(p)
    return union(polys)


def chains(poly):
    """[(outline, [holes])] of each polygon, as point lists (nm)."""
    out = []
    for i in range(poly.OutlineCount()):
        pts = lambda c: [(c.CPoint(k).x, c.CPoint(k).y) for k in range(c.PointCount())]
        out.append((pts(poly.COutline(i)), [pts(poly.CHole(i, j)) for j in range(poly.HoleCount(i))]))
    return out


def write(base_name, burn, edge, box, folder):
    x0, y0, w, h = box
    mmf = lambda v: f"{pcbnew.ToMM(v):.4f}"
    xy = lambda p: f"{mmf(p[0] - x0)},{mmf(p[1] - y0)}"
    d = []
    for outline, holes in chains(burn):
        for c in [outline] + holes:
            d.append("M" + " L".join(xy(p) for p in c) + " Z")
    d_edge = []
    for outline, holes in chains(edge):
        for c in [outline] + holes:
            d_edge.append("M" + " L".join(xy(p) for p in c) + " Z")
    W, H = mmf(w), mmf(h)
    svg = (f'<?xml version="1.0" encoding="UTF-8"?>\n'
           f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}mm" height="{H}mm" viewBox="0 0 {W} {H}">\n'
           f'<path fill="#000000" stroke="none" fill-rule="evenodd" d="{" ".join(d)}"/>\n'
           f'<path fill="none" stroke="#FF0000" stroke-width="0.1" d="{" ".join(d_edge)}"/>\n'
           f'</svg>\n')
    open(os.path.join(folder, base_name + ".svg"), "w", encoding="utf-8").write(svg)

    # 1000 DPI PNG: largest polygons first, each one paints its outline black and its holes white
    from PIL import Image, ImageDraw
    px = lambda v: v / 25.4e6 * DPI
    img = Image.new("1", (round(px(w)), round(px(h))), 1)
    dr = ImageDraw.Draw(img)
    polygons = sorted(chains(burn), key=lambda oh: -abs(_area(oh[0])))
    for outline, holes in polygons:
        dr.polygon([(px(x - x0), px(y - y0)) for x, y in outline], fill=0)
        for hole in holes:
            dr.polygon([(px(x - x0), px(y - y0)) for x, y in hole], fill=1)
    img.save(os.path.join(folder, base_name + "_1000dpi.png"), dpi=(DPI, DPI))


def _area(c):
    return sum(c[i][0] * c[i - 1][1] - c[i - 1][0] * c[i][1] for i in range(len(c))) / 2


def generate(folder):
    board = pcbnew.LoadBoard(PCB)
    edge = pcbnew.SHAPE_POLY_SET()
    board.GetBoardPolygonOutlines(edge, False)
    bb = edge.BBox()
    centre = bb.GetCenter()
    box = (bb.GetX(), bb.GetY(), bb.GetWidth(), bb.GetHeight())

    # copper: burn = board - copper + drill dots
    burn = pcbnew.SHAPE_POLY_SET(edge)
    burn.BooleanSubtract(copper(board, pcbnew.B_Cu))
    burn.BooleanAdd(drill_dots(board))
    burn.Simplify()
    # mask: burn = openings (clipped to the board)
    mask = mask_openings(board, pcbnew.B_Mask)
    mask.BooleanIntersection(edge)

    for p in (burn, mask, edge):
        p.Mirror(centre, pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    write("laser_copper_mirrored", burn, edge, box, folder)
    write("laser_mask_mirrored", mask, edge, box, folder)
    print(f"laser: board {pcbnew.ToMM(box[2]):.2f} x {pcbnew.ToMM(box[3]):.2f} mm; "
          f"copper {burn.OutlineCount()} burn areas; mask {mask.OutlineCount()} openings")


if __name__ == "__main__":
    generate(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "..", "deliverables", "fabrication", "laser"))
