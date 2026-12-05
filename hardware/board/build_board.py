# Builds heatlatch.kicad_pcb from the schematic netlist (heatlatch_schematic.net).
# Single-sided: copper only on the bottom (B.Cu). THT parts on top, SMD parts (the ESP-12F included) on the
# bottom, on the copper side.
# FreeRouting may use the top side at a very high cost: every stretch there becomes a wire jumper.
# Usage (KiCad's Python):  <KiCad>/bin/python build_board.py [--no-route] [--route-gnd]
# WARNING: this rewrites heatlatch.kicad_pcb from scratch. The autorouter is not deterministic, so the result
# will differ from the published board, and fabrication/ has to be regenerated and checked again.
import json
import math
import os
import re
import subprocess
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kicad_env  # noqa: E402
from kicad_sch import find, parse  # noqa: E402

NETLIST = os.path.join(HERE, "heatlatch_schematic.net")
PCB = os.path.join(HERE, "heatlatch.kicad_pcb")
FP_DIR = kicad_env.footprint_dir()
mm = pcbnew.FromMM

WIDTH, HEIGHT = 70, 88  # board, mm: it has to fit a 75 x 90 mm copper-clad blank

# ---------------- netlist ----------------
tree = parse(open(NETLIST, encoding="utf-8").read())
comps = {}
for c in find(find(tree, "components")[0], "comp"):
    ref = str(find(c, "ref")[0][1])
    fp = find(c, "footprint")
    if not fp:
        continue
    comps[ref] = dict(value=str(find(c, "value")[0][1]), fp=str(fp[0][1]),
                      uuid=str(find(c, "tstamps")[0][1]),
                      desc=str(find(c, "description")[0][1]) if find(c, "description") else "")
nets = {}
for n in find(find(tree, "nets")[0], "net"):
    nets[str(find(n, "name")[0][1])] = [(str(find(x, "ref")[0][1]), str(find(x, "pin")[0][1]))
                                        for x in find(n, "node")]

# ---------------- positions ----------------
# ref: (x, y, rotation, side); coordinates seen from the top, mm; side "F" = parts on top, "B" = on the bottom
X2 = 11
X1 = X2 + 19.05  # relay 1 on the right (GPIO13 leaves the ESP above GPIO12); 19.05 mm = JP2 pitch
Y_COM = 33
POS = {
    # mains (top strip): terminals with the wire entry facing out, relays with the contacts facing up
    "J4": (X1 + 5.08, 6, 180, "F"), "K1": (X1, Y_COM, 90, "F"),
    "J5": (X2 + 5.08, 6, 180, "F"), "K2": (X2, Y_COM, 90, "F"),
    # drivers (coil: +5V on pin 2, on the right; coil node on pin 5, on the left)
    "D2": (X1, 42, 180, "B"), "R10": (X1 + 4.59, 46, 180, "B"), "D3": (X1 - 2, 48, 0, "F"),
    "Q1": (X1 - 6, 51, 90, "B"), "R8": (X1 - 2, 55, 180, "B"), "R9": (X1 - 8, 55, 180, "B"),
    "D4": (X2, 42, 180, "B"), "R13": (X2 + 4, 46, 270, "B"), "D5": (X2 - 2, 48, 0, "F"),
    "Q2": (X2 - 6, 51, 90, "B"), "R11": (X2 - 2, 55, 180, "B"), "R12": (X2 - 8, 55, 180, "B"),
    # JP2: +5V from relay 1 to relay 2, over the relay 1 driver
    "JP2": (X1 + 9.15, 38, 180, "F"),
    # power (top right corner, next to the mains strip)
    "J1": (64, 17, 90, "F"), "D6": (59, 6.5, 0, "B"), "C1": (54, 13.2, 270, "B"),
    "U1": (59, 27, 270, "B"), "C2": (64, 25.8, 270, "B"), "C3": (55.5, 34, 270, "B"), "C4": (63, 34, 90, "B"),
    "D1": (66.5, 22.5, 270, "F"), "R1": (66, 30.5, 90, "B"),
    # ESP-12F on the bottom, antenna towards the bottom edge
    "U2": (50, 74, 0, "B"), "C5": (43.5, 58.5, 180, "B"), "C6": (48.5, 58.5, 0, "B"),
    # left side of the ESP: JP1 carries +3V3 over the signals to the EN/RST/input pull-ups
    "JP1": (34, 57.3, 270, "F"),
    "R2": (38, 72.8, 0, "B"), "R3": (38, 78.2, 0, "B"), "SW1": (35, 85.4, 180, "B"),
    # delay capacitors: C10 on EN (between R2 and R3), C9 on RST (below R3, near the SW1 GND)
    "C10": (38, 75.5, 180, "B"), "C9": (38, 80.9, 180, "B"),
    # right side of the ESP: R6 (GPIO15 -> GND) right next to the ESP, between the GND pad and GPIO15; GPIO2 and
    # GPIO0 go up outside it to R5/R4 and SW2 (above the ESP); DQ goes up outside all of them to J3 (sensor) and R7
    "R6": (60.6, 64.5, 90, "B"), "R5": (57, 54, 0, "B"), "R4": (57, 50.5, 0, "B"), "SW2": (57, 45.5, 180, "B"),
    "J3": (66, 43, 90, "F"), "R7": (61, 39.5, 270, "B"),
    # RXD and TXD leave straight to the right, to the serial header
    "J2": (66, 73, 0, "F"),
    # dry-contact inputs (bottom edge, on the left)
    "J6": (13, 82.5, 0, "F"),
    # the 3V3_PULLUP track runs between the R17 pads; pull-ups (R14 between R15 and R17) with pad 1 on top of it
    "R15": (17.5, 71.5, 90, "B"), "R14": (22, 72.96, 270, "B"), "C7": (9, 75, 180, "B"),
    "R17": (26.5, 71.5, 90, "B"), "R16": (30, 72.96, 270, "B"), "C8": (30, 78.6, 0, "B"),
}

# ---------------- rules ----------------
SIGNAL = 0.8  # mm, thinnest signal track on the board (home fabrication: nothing thinner than this)
GND_CLEARANCE = 1.0  # mm between the GND plane and any track or pad of another net
CLASSES = {  # name: (track width, clearance, net patterns)
    "Default": (SIGNAL, 0.4, []),
    "Power": (1.0, 0.4, ["+5V", "+3V3", "GND", "/VIN"]),
    "Mains": (3.0, 2.0, ["/K*_COM", "/K*_NO", "/K*_NC"]),
}
VIA = (1.6, 0.8)  # diameter and drill of a "via" = a wire jumper hole

if os.path.exists(PCB):
    os.remove(PCB)
board = pcbnew.NewBoard(PCB)
ds = board.GetDesignSettings()
ds.SetCopperLayerCount(2)
ns = ds.m_NetSettings
ns.ClearNetclassPatternAssignments()
for name, (width, clearance, patterns) in CLASSES.items():
    nc = ns.GetDefaultNetclass() if name == "Default" else pcbnew.NETCLASS(name)
    nc.SetTrackWidth(mm(width)); nc.SetClearance(mm(clearance))
    nc.SetViaDiameter(mm(VIA[0])); nc.SetViaDrill(mm(VIA[1]))
    if name != "Default":
        ns.SetNetclass(name, nc)
    for p in patterns:
        ns.SetNetclassPatternAssignment(p, name)
ds.m_TrackMinWidth = mm(0.4)
ds.m_MinClearance = mm(0.3)
ds.m_ViasMinSize = mm(1.4)
ds.m_MinThroughDrill = mm(0.6)
ds.m_CopperEdgeClearance = mm(0.5)

with open(os.path.join(HERE, "heatlatch.kicad_dru"), "w", encoding="utf-8") as f:
    f.write('''(version 1)
# 6 mm clearance between mains (relay contacts) and low voltage.
# Exception: whatever touches the relay body (coil to COM is the relay's own insulation).
(rule "mains_clearance"
  (constraint clearance (min 6mm))
  (condition "A.NetClass == 'Mains' && B.NetClass != 'Mains' && !A.intersectsCourtyard('K*') && !B.intersectsCourtyard('K*')"))
''')

# ---------------- nets and footprints ----------------
net_info = {}
for name in nets:
    ni = pcbnew.NETINFO_ITEM(board, name)
    board.Add(ni)
    net_info[name] = ni
pin_net = {(r, p): net_info[n] for n, nodes in nets.items() for r, p in nodes}

PROJECT_LIB = os.path.join(HERE, "heatlatch.pretty")


def wire_jumper(name):
    """Wire jumper footprint: two holes at the pitch in the name (Jumper_Wire_P15.24mm)."""
    pitch = float(name.split("_P")[1].rstrip("m"))
    f = pcbnew.FOOTPRINT(board)
    f.SetFPID(pcbnew.LIB_ID("heatlatch", name))
    f.SetLibDescription(f"Wire jumper (single-sided board), holes {pitch} mm apart")
    f.SetAttributes(pcbnew.FP_THROUGH_HOLE)
    for i, x in enumerate((0, pitch), start=1):
        pad = pcbnew.PAD(f)
        pad.SetNumber(str(i))
        pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        pad.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_CIRCLE)
        pad.SetSize(pcbnew.F_Cu, pcbnew.VECTOR2I(mm(2.8), mm(2.8)))
        pad.SetDrillSize(pcbnew.VECTOR2I(mm(0.8), mm(0.8)))
        pad.SetLayerSet(pad.PTHMask())
        pad.SetPosition(pcbnew.VECTOR2I(mm(x), 0))
        f.Add(pad)
    for layer, width, y in ((pcbnew.F_SilkS, 0.6, 0), (pcbnew.F_Fab, 0.1, 0)):
        s = pcbnew.PCB_SHAPE(f)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(pcbnew.VECTOR2I(mm(1.4), mm(y)))
        s.SetEnd(pcbnew.VECTOR2I(mm(pitch - 1.4), mm(y)))
        s.SetLayer(layer)
        s.SetWidth(mm(width))
        f.Add(s)
    cy = pcbnew.PCB_SHAPE(f)
    cy.SetShape(pcbnew.SHAPE_T_RECT)
    cy.SetStart(pcbnew.VECTOR2I(mm(-1.5), mm(-1.5)))
    cy.SetEnd(pcbnew.VECTOR2I(mm(pitch + 1.5), mm(1.5)))
    cy.SetLayer(pcbnew.F_CrtYd)
    cy.SetWidth(mm(0.05))
    f.Add(cy)
    f.SetReference("JP**")
    f.SetValue(name)
    io = pcbnew.PCB_IO_KICAD_SEXPR()
    if not os.path.isdir(PROJECT_LIB):
        io.CreateLibrary(PROJECT_LIB)
    io.FootprintSave(PROJECT_LIB, f)


for ref, c in comps.items():
    lib, name = c["fp"].split(":")
    if lib == "heatlatch":
        wire_jumper(name)
        fp = pcbnew.FootprintLoad(PROJECT_LIB, name)
    else:
        fp = pcbnew.FootprintLoad(os.path.join(FP_DIR, lib + ".pretty"), name)
    if ref.startswith("SW") or ref == "U1":  # repeated pads joined internally (button; tab = regulator pin 2)
        fp.SetDuplicatePadNumbersAreJumpers(True)
    fp.SetReference(ref)
    fp.SetValue(c["value"])
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    fp.SetPath(pcbnew.KIID_PATH("/" + c["uuid"]))
    fp.GetField(pcbnew.FIELD_T_DESCRIPTION).SetText(c["desc"])
    fp.GetField(pcbnew.FIELD_T_DATASHEET).SetText("~")
    board.Add(fp)
    x, y, rot, side = POS[ref]
    fp.SetPosition(pcbnew.VECTOR2I(mm(x), mm(y)))
    if side == "B":
        fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    fp.SetOrientationDegrees(rot)
    if ref.startswith("SW"):  # 6 x 4 mm tactile switch: 2.0 x 1.6 mm pads at ±4 mm (legs 6 to 10 mm tip to tip)
        for pad in fp.Pads():
            px = pad.GetFPRelativePosition().x
            pad.SetSize(pad.GetPrincipalLayer(), pcbnew.VECTOR2I(mm(2.0), mm(1.6)))
            pad.SetFPRelativePosition(pcbnew.VECTOR2I(mm(4.0) if px > 0 else -mm(4.0), 0))
    for pad in fp.Pads():
        ni = pin_net.get((ref, pad.GetNumber()))
        if ni:
            pad.SetNet(ni)


# ---------------- larger through-hole pads ----------------
# Home fabrication: the drill bit and the side etching eat the ring. Target: a 1 mm ring (diameter = drill + 2 mm).
# Where a neighbour is in the way the pad becomes oval, stretched in the direction that has room. A pad is never
# made smaller.
RING = 1.0             # mm of copper around the hole, target
RING_OVAL = 1.3        # in the free direction of oval pads
PAD_GAP = 0.5          # mm between neighbouring pads
PAD_GAP_MAINS = 2.1    # mm between mains pads of different nets


def is_mains_name(n):
    return n.startswith("/K") and n.endswith(("_COM", "_NO", "_NC"))


def is_mains(pd):
    return is_mains_name(pd.GetNetname())


# Molex KK: 0.64 mm square pin (~0.9 diagonal); a 1.0 mm hole leaves more ring than the library's 1.19 mm
DRILL = {"J3": 1.0}


def enlarge_pads():
    for ref, drill in DRILL.items():
        for pd in board.FindFootprintByReference(ref).Pads():
            pd.SetDrillSize(pcbnew.VECTOR2I(mm(drill), mm(drill)))
    pads = [pd for f in board.GetFootprints() for pd in f.Pads()]
    tht = [pd for pd in pads if pd.GetAttribute() == pcbnew.PAD_ATTRIB_PTH]
    for pd in tht:
        drill = pcbnew.ToMM(pd.GetDrillSize().x)
        target = drill + 2 * RING
        size = pd.GetSize(pcbnew.F_Cu)
        lx, ly = pcbnew.ToMM(size.x), pcbnew.ToMM(size.y)
        if min(lx, ly) >= target:
            continue
        c = pd.GetPosition()
        ang = math.radians(pd.GetOrientation().AsDegrees())
        lim_x = lim_y = drill + 2 * RING_OVAL
        for o in pads:
            if o is pd or o.GetNetname() == pd.GetNetname() and o.GetParentFootprint() is pd.GetParentFootprint():
                continue
            oc = o.GetPosition()
            dx, dy = pcbnew.ToMM(oc.x - c.x), pcbnew.ToMM(oc.y - c.y)
            dist = math.hypot(dx, dy)
            if dist > 8:
                continue
            gap = PAD_GAP_MAINS if (is_mains(pd) and is_mains(o) and pd.GetNetname() != o.GetNetname()) else PAD_GAP
            # direction of the neighbour in the pad's axes
            ux = dx * math.cos(ang) - dy * math.sin(ang)
            uy = dx * math.sin(ang) + dy * math.cos(ang)
            if o.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                maximum = dist - gap  # both grow: each one up to half of the gap
            else:
                other_size = o.GetSize(pcbnew.B_Cu)
                other_half = max(pcbnew.ToMM(other_size.x), pcbnew.ToMM(other_size.y)) / 2
                maximum = 2 * (dist - other_half - gap)
            if abs(ux) >= abs(uy) * 0.6:
                lim_x = min(lim_x, maximum)
            if abs(uy) >= abs(ux) * 0.6:
                lim_y = min(lim_y, maximum)
        nx, ny = max(lx, min(target, lim_x)), max(ly, min(target, lim_y))
        if abs(nx - ny) > 0.05:  # oval: the free side grows more, to make up for the tight side
            if nx < ny:
                ny = max(ny, min(drill + 2 * RING_OVAL, lim_y))
            else:
                nx = max(nx, min(drill + 2 * RING_OVAL, lim_x))
            pd.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_OVAL)
        elif pd.GetShape(pcbnew.F_Cu) not in (pcbnew.PAD_SHAPE_RECTANGLE, pcbnew.PAD_SHAPE_ROUNDRECT):
            pd.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_CIRCLE)
        pd.SetSize(pcbnew.F_Cu, pcbnew.VECTOR2I(mm(nx), mm(ny)))


enlarge_pads()


def pad_xy(ref, num):
    p = board.FindFootprintByReference(ref).FindPadByNumber(str(num)).GetPosition()
    return pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)


# ---------------- outline ----------------
def segment(a, b, layer, width):
    s = pcbnew.PCB_SHAPE(board)
    s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1])))
    s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
    s.SetLayer(layer)
    s.SetWidth(mm(width))
    board.Add(s)


corners = [(0, 0), (WIDTH, 0), (WIDTH, HEIGHT), (0, HEIGHT)]
for a, b in zip(corners, corners[1:] + corners[:1]):
    segment(a, b, pcbnew.Edge_Cuts, 0.1)


# ---------------- mains tracks (drawn here, locked) ----------------
def track(pts, net, width, layer=pcbnew.B_Cu, no_mask=False):
    for a, b in zip(pts, pts[1:]):
        if no_mask:  # mask opening on top of the track
            s = pcbnew.PCB_SHAPE(board)
            s.SetShape(pcbnew.SHAPE_T_SEGMENT)
            s.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1])))
            s.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
            s.SetLayer(pcbnew.B_Mask)
            s.SetWidth(mm(width))
            board.Add(s)
        t = pcbnew.PCB_TRACK(board)
        t.SetStart(pcbnew.VECTOR2I(mm(a[0]), mm(a[1])))
        t.SetEnd(pcbnew.VECTOR2I(mm(b[0]), mm(b[1])))
        t.SetWidth(mm(width))
        t.SetLayer(layer)
        t.SetNet(net_info[net])
        t.SetLocked(True)
        board.Add(t)


for n, k, j in ((1, "K1", "J4"), (2, "K2", "J5")):
    for k_pin, j_pin, suffix in ((1, 2, "COM"), (3, 1, "NO"), (4, 3, "NC")):
        a, b = pad_xy(k, k_pin), pad_xy(j, j_pin)
        if abs(a[0] - b[0]) < 0.01:
            pts = [a, b]
        else:  # a step half way
            ym = round((a[1] + b[1]) / 2, 2)
            pts = [a, (a[0], ym), (b[0], ym), b]
        track(pts, f"/K{n}_{suffix}", CLASSES["Mains"][0], no_mask=True)  # no mask: tin the track


# Hand-drawn +5V trunk: J1 -> D6 -> C1 and, along the left of the power block, to the relay 1 coil -> JP2.
# A branch goes down from D6, between C1 and J1, to the regulator's VI (and C2). Each stretch ends at the centre
# of a pad (that is how FreeRouting recognises the connection).
j1p, c1p, c2p, vi = pad_xy("J1", 2), pad_xy("C1", 1), pad_xy("C2", 1), pad_xy("U1", 3)
k1p, jp2p = pad_xy("K1", 2), pad_xy("JP2", 1)
WIDTH_5V = CLASSES["Power"][0]
# J1 (VIN) -> D6 (reverse-polarity Schottky) -> C1
d6a, d6k = pad_xy("D6", 2), pad_xy("D6", 1)
track([j1p, (d6a[0], j1p[1]), d6a], board.FindFootprintByReference("D6").FindPadByNumber("2").GetNetname(), WIDTH_5V)
y_trunk = d6k[1]
track([d6k, (c1p[0], y_trunk)], "+5V", WIDTH_5V)
track([(c1p[0], y_trunk), c1p], "+5V", WIDTH_5V)
y_vi = vi[1] - 3
track([d6k, (d6k[0], y_vi), (vi[0], y_vi), vi], "+5V", WIDTH_5V)
track([vi, (vi[0], c2p[1]), c2p], "+5V", WIDTH_5V)
X_TRUNK = max(X1, X2) + 21.5  # beyond the mains strip and the H5 hole
track([(c1p[0], y_trunk), (X_TRUNK, y_trunk), (X_TRUNK, k1p[1]), k1p], "+5V", WIDTH_5V)
track([k1p, (k1p[0], jp2p[1]), jp2p], "+5V", WIDTH_5V)
track([(k1p[0], jp2p[1]), (k1p[0], pad_xy("D2", 1)[1]), pad_xy("R10", 1)], "+5V", WIDTH_5V)
track([pad_xy("D2", 1), (k1p[0], pad_xy("D2", 1)[1])], "+5V", WIDTH_5V)


# 3V3_PULLUP: from JP1 to the input pull-ups, passing under R17 and R15 (between the pads)
jp1b, r16a, r16b, r14a = pad_xy("JP1", 2), pad_xy("R16", 1), pad_xy("R16", 2), pad_xy("R14", 1)
x_up = r16b[0] + 2.2  # goes up to the right of R16 pad 2 and enters pad 1 from above
track([jp1b, (x_up, jp1b[1]), (x_up, r16a[1]), r16a], "/3V3_PULLUP", SIGNAL)
track([r16a, r14a], "/3V3_PULLUP", SIGNAL)


# ---------------- keep-out areas ----------------
def rule_area(pts, name, no_tracks, no_copper=True):
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetZoneName(name)
    z.SetLayerSet(pcbnew.LSET.AllCuMask())
    z.SetDoNotAllowZoneFills(no_copper)
    z.SetDoNotAllowTracks(no_tracks)
    z.SetDoNotAllowVias(no_tracks)
    z.SetDoNotAllowPads(False)
    z.SetDoNotAllowFootprints(False)
    ol = z.Outline()
    ol.NewOutline()
    for x, y in pts:
        ol.Append(mm(x), mm(y))
    board.Add(z)
    return z


# mains strip: from the top down to the tip of the relay coils, wide enough for the 6 mm
X_MAINS = max(X1, X2) + 14  # right limit of the strip (6 mm beyond the NO pad of the right-hand relay)
mains_strip = [(0, 0), (X_MAINS, 0), (X_MAINS, Y_COM - 5), (0, Y_COM - 5)]
# routing only: besides the strip, the core of each relay (COM) is closed to other tracks
temporary = [rule_area(mains_strip, "mains (routing)", no_tracks=True, no_copper=False)]
# nothing runs under the ESP body (between the pad rows)
ux, uy = POS["U2"][0], POS["U2"][1]  # between the pad rows, relative to the ESP position
temporary.append(rule_area([(ux - 5.8, uy - 10.6), (ux + 5.8, uy - 10.6), (ux + 5.8, uy + 5), (ux - 5.8, uy + 5)],
                           "under the ESP (routing)", no_tracks=True, no_copper=False))
for x in (X1, X2):
    temporary.append(rule_area([(x - 3.5, Y_COM - 6), (x + 3.5, Y_COM - 6), (x + 3.5, Y_COM + 6),
                                (x - 3.5, Y_COM + 6)], "COM (routing)", no_tracks=True, no_copper=False))
# corridor for the C10 GND (drawn after routing, under R3 down to the C9 GND)
_c10g, _c9g, _r3a, _r3b = pad_xy("C10", 2), pad_xy("C9", 2), pad_xy("R3", 1), pad_xy("R3", 2)
_xm = (_r3a[0] + _r3b[0]) / 2
temporary.append(rule_area([(_xm - 0.45, _c10g[1] + 0.3), (_xm + 0.45, _c10g[1] + 0.3), (_xm + 0.45, _c9g[1] - 0.6),
                            (_xm - 0.45, _c9g[1] - 0.6)],
                           "C10 GND (routing)", no_tracks=True, no_copper=False))
# top side: jumpers do not run under the body of the tall THT parts
for ref in ("K1", "K2", "J1", "J4", "J5", "J6", "J3", "J2"):
    bb = board.FindFootprintByReference(ref).GetCourtyard(pcbnew.F_CrtYd).BBox()
    z = rule_area([(pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop())), (pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetTop())),
                   (pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom())), (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetBottom()))],
                  f"jumper: body of {ref}", no_tracks=True, no_copper=False)
    z.SetLayer(pcbnew.F_Cu)
    temporary.append(z)

# ---------------- M2.5 mounting holes ----------------
# Not plated and with a copper-free area around them (M2.5 head ≈ 4.5 mm): the screw touches neither GND nor a
# track. The top left corner belongs to the mains (J5), so the 4th hole goes on the left edge, below the relays.
SCREW_HEAD = 5.0  # dia. of the M2.5 head on top (button/pan head ~4.5–4.7 mm, with margin)
STANDOFF = 5.8    # dia. of the M2.5 hex standoff underneath (5 mm across flats)
HOLES = [(WIDTH - 3.5, 3.5), (3.5, 44), (3.5, HEIGHT - 3.5), (WIDTH - 3.5, HEIGHT - 3.5),
         (47, 24)]  # H5: to the right of the relays, 7 mm (screw head included) from the mains contacts
for i, (hx, hy) in enumerate(HOLES, start=1):
    hole = pcbnew.FootprintLoad(os.path.join(FP_DIR, "MountingHole.pretty"), "MountingHole_2.7mm_M2.5")
    hole.SetReference(f"H{i}")
    hole.SetValue("M2,5")
    hole.SetAttributes(hole.GetAttributes() | pcbnew.FP_BOARD_ONLY | pcbnew.FP_EXCLUDE_FROM_BOM | pcbnew.FP_EXCLUDE_FROM_POS_FILES)
    # outline of the screw head (top) and of the hex standoff (bottom); on the courtyard, DRC flags any intrusion
    for item in list(hole.GraphicalItems()):
        if item.GetLayer() in (pcbnew.F_CrtYd, pcbnew.B_CrtYd, pcbnew.F_SilkS, pcbnew.B_SilkS):
            hole.Remove(item)
    for layers, radius in (((pcbnew.F_SilkS, pcbnew.F_CrtYd), SCREW_HEAD / 2), ((pcbnew.B_SilkS, pcbnew.B_CrtYd), STANDOFF / 2)):
        for layer in layers:
            c = pcbnew.PCB_SHAPE(hole)
            c.SetShape(pcbnew.SHAPE_T_CIRCLE)
            c.SetCenter(pcbnew.VECTOR2I(0, 0))
            c.SetEnd(pcbnew.VECTOR2I(mm(radius), 0))
            c.SetLayer(layer)
            c.SetWidth(mm(0.15 if layer in (pcbnew.F_SilkS, pcbnew.B_SilkS) else 0.05))
            hole.Add(c)
    board.Add(hole)
    hole.SetPosition(pcbnew.VECTOR2I(mm(hx), mm(hy)))
    radius = 3.0
    rule_area([(hx + radius * math.cos(math.radians(a_)), hy + radius * math.sin(math.radians(a_))) for a_ in range(0, 360, 30)],
              f"hole H{i}: no copper", no_tracks=True, no_copper=True)

pcbnew.SaveBoard(PCB, board)

# ---------------- routing ----------------
if "--no-route" not in sys.argv:
    dsn, ses = PCB.replace(".kicad_pcb", ".dsn"), PCB.replace(".kicad_pcb", ".ses")
    rules = PCB.replace(".kicad_pcb", ".rules")
    for f in (dsn, ses):
        if os.path.exists(f):
            os.remove(f)
    assert pcbnew.ExportSpecctraDSN(board, dsn), "failed to export the DSN"
    # GND stays out of the routing (the plane connects it), unless --route-gnd is given
    txt = open(dsn, encoding="utf-8").read()
    # Repeated pads joined internally need no track between them: the regulator's small VO pin
    # (U1-2; the tab is U1-2@1) and the second copy of the button pins (SWx-n@1) leave the nets.
    txt = re.sub(r"\s(U1-2|SW\d-\d@\d)(?=[\s)])", "", txt)
    if "--route-gnd" not in sys.argv:
        txt = re.sub(r"\n\s*\(net GND\s*\(pins[^)]*\)\s*\)", "", txt)
        txt = re.sub(r"(\(class Power[^(]*?) GND\b", r"\1", txt)
    open(dsn, "w", encoding="utf-8").write(txt)
    with open(rules, "w", encoding="utf-8") as f:
        f.write('''(rules PCB heatlatch
  (autoroute_settings
    (fanout off) (autoroute on) (postroute on) (vias on)
    (via_costs 60) (plane_via_costs 5) (start_ripup_costs 100) (start_pass_no 1)
    (layer_rule F.Cu (active on) (preferred_direction horizontal)
      (preferred_direction_trace_costs 3.0) (against_preferred_direction_trace_costs 3.0))
    (layer_rule B.Cu (active on) (preferred_direction vertical)
      (preferred_direction_trace_costs 1.0) (against_preferred_direction_trace_costs 1.0))
  )
)
''')
    r = subprocess.run([kicad_env.freerouting(), "-de", dsn, "-dr", rules, "-do", ses,
                        "--router.autorouter.max_passes=200", "--router.automatic_neckdown=false",
                        "--router.fanout.enabled=false"],
                       capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=1800)
    log = r.stdout + r.stderr
    with open(PCB.replace(".kicad_pcb", "_freerouting.log"), "w", encoding="utf-8") as f:
        f.write(log)
    for line in log.splitlines():
        if any(k in line for k in ("completed", "WARN", "ERROR", "unrouted", "rules")):
            print("  FR:", line[24:220])
    assert os.path.exists(ses), "FreeRouting did not write the .ses file"
    assert pcbnew.ImportSpecctraSES(board, ses), "failed to import the SES"
    # the vias FreeRouting created are wire jumper holes: each one grows as far as the clearance allows
    others = [x for x in board.GetTracks()] + [pd for f in board.GetFootprints() for pd in f.Pads()]
    for v in board.GetTracks():
        if v.Type() != pcbnew.PCB_VIA_T:
            continue
        for d in (2.4, 2.2, 2.0, 1.8, 1.6):
            v.SetWidth(mm(d))
            shape = v.GetEffectiveShape(pcbnew.B_Cu)
            if not any(o is not v and o.GetNetCode() != v.GetNetCode() and o.IsOnLayer(pcbnew.B_Cu)
                       and o.GetEffectiveShape(pcbnew.B_Cu).Collide(shape, mm(0.4)) for o in others):
                break


# FreeRouting sometimes leaves on the top side (as a jumper) a stretch that fits on the copper side. Each F.Cu
# stretch is tested on B.Cu (0.4 mm clearance, 6 mm from mains, keep-out areas); if it fits it moves down, and the
# vias left without a stretch on top are removed.
def collides_on_bottom(items):
    """Does any of the items (B.Cu tracks) hit copper of another net or a keep-out area?"""
    ids = {id(x) for x in items}
    others = [x for x in board.GetTracks() if id(x) not in ids and x.IsOnLayer(pcbnew.B_Cu)] + \
             [pd for f_ in board.GetFootprints() for pd in f_.Pads() if pd.IsOnLayer(pcbnew.B_Cu)]
    areas = [z for z in board.Zones() if z.GetIsRuleArea() and z.GetDoNotAllowTracks() and z.IsOnLayer(pcbnew.B_Cu)]
    for it in items:
        shape = it.GetEffectiveShape(pcbnew.B_Cu)
        for o in others:
            if o.GetNetCode() == it.GetNetCode():
                continue
            clearance = 6.0 if is_mains_name(o.GetNetname()) else 0.4
            if o.GetEffectiveShape(pcbnew.B_Cu).Collide(shape, mm(clearance) - 1):
                return True
        seg = pcbnew.SEG(it.GetStart(), it.GetEnd())
        if any(z.Outline().Collide(seg, it.GetWidth() // 2) for z in areas):
            return True
    return False


def fits_on_bottom(tr):
    """Tries to move the stretch to B.Cu in the same place or shifted sideways (up to 0.6 mm), dragging along the
    ends of the bottom tracks that reach it."""
    cp = lambda v: pcbnew.VECTOR2I(v.x, v.y)  # GetStart/GetEnd return a live reference: copy it
    A, B = cp(tr.GetStart()), cp(tr.GetEnd())
    dx, dy = B.x - A.x, B.y - A.y
    L = (dx * dx + dy * dy) ** 0.5 or 1
    nx, ny = -dy / L, dx / L
    neighbours = [(x, x.GetStart() == P_, cp(P_)) for P_ in (A, B) for x in board.GetTracks()
                  if x is not tr and x.Type() == pcbnew.PCB_TRACE_T and x.GetLayer() == pcbnew.B_Cu
                  and x.GetNetCode() == tr.GetNetCode() and P_ in (x.GetStart(), x.GetEnd())]
    original = [(x, cp(x.GetStart()), cp(x.GetEnd())) for x, _, _ in neighbours]
    tr.SetLayer(pcbnew.B_Cu)
    for k in sorted(range(-12, 13), key=abs):
        d = mm(0.05 * k)
        mv = lambda P_: pcbnew.VECTOR2I(int(P_.x + nx * d), int(P_.y + ny * d))
        tr.SetStart(mv(A))
        tr.SetEnd(mv(B))
        for x, is_start, P_ in neighbours:
            (x.SetStart if is_start else x.SetEnd)(mv(P_))
        if not collides_on_bottom([tr] + [x for x, _, _ in neighbours]):
            return True
    tr.SetStart(A)
    tr.SetEnd(B)
    tr.SetLayer(pcbnew.F_Cu)
    for x, s, e in original:
        x.SetStart(s)
        x.SetEnd(e)
    return False


moved_down = [tr for tr in list(board.GetTracks())
              if tr.Type() == pcbnew.PCB_TRACE_T and tr.GetLayer() == pcbnew.F_Cu and fits_on_bottom(tr)]
for v in [x for x in board.GetTracks() if x.Type() == pcbnew.PCB_VIA_T]:
    if not any(tr.Type() == pcbnew.PCB_TRACE_T and tr.GetLayer() == pcbnew.F_Cu and v.GetPosition() in (tr.GetStart(), tr.GetEnd())
               for tr in board.GetTracks()):
        board.Remove(v)
if moved_down:
    print(f"  stretches moved from the top side down to the copper side: {len(moved_down)}")

for z in temporary:
    board.Remove(z)

# C10 GND (EN delay): a small island between EN, RST and 3V3_PULLUP. A track runs under R3, between its pads,
# down to the C9 GND.
c10g, c9g, r3a, r3b = pad_xy("C10", 2), pad_xy("C9", 2), pad_xy("R3", 1), pad_xy("R3", 2)
xm = round((r3a[0] + r3b[0]) / 2, 2)
track([c10g, (xm, c10g[1] + 0.7), (xm, c9g[1] - 0.9), c9g], "GND", SIGNAL)

# only now (the DSN exports every rule area as a keep-out, and the coil pads sit inside these)
rule_area(mains_strip, "mains: no low-voltage copper", no_tracks=False)
for x in (X1, X2):  # base of each relay: the COM pad sits in the middle of the coils, 6 mm around it without GND plane
    rule_area([(x - 10, Y_COM - 6), (x + 10, Y_COM - 6), (x + 10, Y_COM + 8), (x - 10, Y_COM + 8)],
              "mains: relay base", no_tracks=False)

# ---------------- GND plane (copper side) ----------------
gnd = pcbnew.ZONE(board)
gnd.SetLayer(pcbnew.B_Cu)
gnd.SetNet(net_info["GND"])
gnd.SetZoneName("GND")
gnd.SetLocalClearance(mm(GND_CLEARANCE))
gnd.SetMinThickness(mm(SIGNAL))  # not even the plane has a sliver thinner than a track
gnd.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)  # solid: on a single-sided board thermal spokes tend to get blocked
gnd.SetThermalReliefGap(mm(0.6))
gnd.SetThermalReliefSpokeWidth(mm(0.8))
gnd.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
ol = gnd.Outline()
ol.NewOutline()
for x, y in [(0.5, 0.5), (WIDTH - 0.5, 0.5), (WIDTH - 0.5, HEIGHT - 0.5), (0.5, HEIGHT - 0.5)]:
    ol.Append(mm(x), mm(y))
board.Add(gnd)
pcbnew.ZONE_FILLER(board).Fill(board.Zones())


# ---------------- GND islands: a wire jumper to another piece of the plane ----------------
# On a single-sided board, tracks that cross the board fence off pieces of the plane. Each island gets a wire
# jumper (a board-only part, outside the BOM) at the shortest point to another piece; each jumper joins two groups
# and the loop ends when everything is in the J1 group.
def pad_key(pad):
    pos = pad.GetPosition()
    return (pad.GetParentFootprint().GetReference(), pad.GetNumber(), pos.x, pos.y)


def gnd_groups():
    """Groups of GND pads connected to each other: by the surrounding piece of plane or by a jumper (repeated pads)."""
    regions = outlines(gnd.GetFilledPolysList(pcbnew.B_Cu))
    parent = {}

    def root(x):
        parent.setdefault(x, x)
        while parent[x] != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def union(a, b):
        parent[root(a)] = root(b)

    pads = [pd for f in board.GetFootprints() for pd in f.Pads() if pd.GetNetname() == "GND"]
    for pd in pads:
        k = ("pad", pad_key(pd))
        root(k)
        # the plane comes "fractured" (the thermal relief hole opens out of the outline): measure from the pad edge
        size = pd.GetSize(pcbnew.B_Cu)
        reach = max(pcbnew.ToMM(size.x), pcbnew.ToMM(size.y)) / 2 + 0.15
        for i, (sp, bb) in enumerate(regions):
            if sp.Collide(pd.GetPosition(), mm(reach)):
                union(k, ("reg", i))
    for f in board.GetFootprints():
        if f.GetDuplicatePadNumbersAreJumpers():
            by_number = {}
            for pd in f.Pads():
                if pd.GetNetname() == "GND":
                    by_number.setdefault(pd.GetNumber(), []).append(("pad", pad_key(pd)))
            for same in by_number.values():
                for x in same[1:]:
                    union(same[0], x)
    groups = {}
    for pd in pads:
        groups.setdefault(root(("pad", pad_key(pd))), set()).add(pad_key(pd))
    regions_of = {}
    for i in range(len(regions)):
        regions_of.setdefault(root(("reg", i)), []).append(regions[i])
    return [(g, regions_of.get(r, [])) for r, g in groups.items()]


def body_boxes(layer):
    res = []
    for f in board.GetFootprints():
        cy = f.GetCourtyard(layer)
        if cy.OutlineCount() == 0:
            continue
        # top side: only THT parts and mounting holes (screw head)
        if layer == pcbnew.F_CrtYd and not any(pd.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH) for pd in f.Pads()):
            continue
        bb = cy.BBox()
        shrink = 1.0 if f.GetReference() == "U2" else 0.0  # ESP: the body is ~1 mm smaller than the courtyard
        res.append((pcbnew.ToMM(bb.GetLeft()) + shrink, pcbnew.ToMM(bb.GetTop()) + shrink,
                    pcbnew.ToMM(bb.GetRight()) - shrink, pcbnew.ToMM(bb.GetBottom()) - shrink))
    return res


def inside(x, y, boxes, m=0.0):
    return any(x1 - m <= x <= x2 + m and y1 - m <= y <= y2 + m for x1, y1, x2, y2 in boxes)


def candidates(filled, outline, bb, step=0.5, radius=1.4):
    """Points where a whole jumper pad (2 mm) fits in the plane, away from the part bodies."""
    x1, y1, x2, y2 = bb
    pts = []
    x = x1
    while x <= x2:
        y = y1
        while y <= y2:
            ok = not inside(x, y, BOXES_F, radius) and not inside(x, y, BOXES_B, radius)
            if ok:
                for ang in range(0, 360, 30):
                    px = mm(x + radius * math.cos(math.radians(ang)))
                    py = mm(y + radius * math.sin(math.radians(ang)))
                    v = pcbnew.VECTOR2I(px, py)
                    if not (filled.Contains(v) and outline.Contains(v)):
                        ok = False
                        break
            if ok:
                pts.append((x, y))
            y += step
        x += step
    return pts


def outlines(filled):
    res = []
    for i in range(filled.OutlineCount()):
        sp = pcbnew.SHAPE_POLY_SET()
        sp.AddOutline(filled.COutline(i))
        bb = sp.BBox()
        res.append((sp, (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
                         pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))))
    return res


def segment_distance(p, a, b):
    """Distance (mm) from point p to segment a-b."""
    dx, dy = b[0] - a[0], b[1] - a[1]
    L2 = dx * dx + dy * dy
    k = 0 if L2 == 0 else max(0, min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / L2))
    return math.hypot(p[0] - a[0] - k * dx, p[1] - a[1] - k * dy)


def wires_on_top():
    """Segments (mm) of the wires that already run on top: signal jumpers (F.Cu stretches) and GND jumpers."""
    segs = [((pcbnew.ToMM(t_.GetStart().x), pcbnew.ToMM(t_.GetStart().y)), (pcbnew.ToMM(t_.GetEnd().x), pcbnew.ToMM(t_.GetEnd().y)))
            for t_ in board.GetTracks() if t_.Type() == pcbnew.PCB_TRACE_T and t_.GetLayer() == pcbnew.F_Cu]
    for f_ in board.GetFootprints():
        if f_.GetReference().startswith("JG"):
            ps = [(pcbnew.ToMM(pd.GetPosition().x), pcbnew.ToMM(pd.GetPosition().y)) for pd in f_.Pads()]
            segs.append((ps[0], ps[-1]))
    return segs


def gnd_jumper(n, a, b, pad_mm=2.6):
    L = math.hypot(b[0] - a[0], b[1] - a[1])
    f = pcbnew.FOOTPRINT(board)
    f.SetReference(f"JG{n}")
    f.SetValue("GND wire")
    f.SetAttributes(pcbnew.FP_THROUGH_HOLE)  # before the flags below (SetAttributes overwrites everything)
    f.SetBoardOnly(True)
    f.SetExcludedFromBOM(True)
    f.SetExcludedFromPosFiles(True)
    f.SetDuplicatePadNumbersAreJumpers(True)  # the wire connects the two holes
    for i, x in enumerate((0, L), start=1):
        pad = pcbnew.PAD(f)
        pad.SetNumber("1")
        pad.SetAttribute(pcbnew.PAD_ATTRIB_PTH)
        pad.SetShape(pcbnew.F_Cu, pcbnew.PAD_SHAPE_CIRCLE)
        pad.SetSize(pcbnew.F_Cu, pcbnew.VECTOR2I(mm(pad_mm), mm(pad_mm)))
        pad.SetDrillSize(pcbnew.VECTOR2I(mm(0.7), mm(0.7)))
        pad.SetLayerSet(pad.PTHMask())
        pad.SetPosition(pcbnew.VECTOR2I(mm(x), 0))
        f.Add(pad)
    s = pcbnew.PCB_SHAPE(f)
    s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(pcbnew.VECTOR2I(mm(1.4), 0))
    s.SetEnd(pcbnew.VECTOR2I(mm(L - 1.4), 0))
    s.SetLayer(pcbnew.F_SilkS)
    s.SetWidth(mm(0.6))
    f.Add(s)
    board.Add(f)
    f.SetPosition(pcbnew.VECTOR2I(mm(a[0]), mm(a[1])))
    f.SetOrientationDegrees(math.degrees(math.atan2(-(b[1] - a[1]), b[0] - a[0])))
    for pad in f.Pads():
        pad.SetNet(net_info["GND"])
    return L


gnd_jumpers = []
no_plane = []  # islands with no plane around them (nothing can be done)
failed = []    # islands with no path to another piece: back in the queue after each new jumper (the groups changed)
for _round in range(40):
    groups = gnd_groups()
    pending = [gr for gr in groups if not any(k[0] == "J1" for k in gr[0]) and frozenset(gr[0]) not in no_plane + failed]
    if not pending:
        break
    filled = gnd.GetFilledPolysList(pcbnew.B_Cu)
    BOXES_F, BOXES_B = body_boxes(pcbnew.F_CrtYd), body_boxes(pcbnew.B_CrtYd)
    TOP_WIRES = wires_on_top()
    island, island_regions = pending[0]
    # destination: any other piece of GND (each jumper joins two groups; in the end only one is left)
    main_regions = [r_ for gr in groups if gr[0] is not island for r_ in gr[1]]
    if not island_regions:
        print("  GND island with no plane around it:", sorted(k[:2] for k in island))
        no_plane.append(frozenset(island))
        continue
    island_pts = [pt for sp, bb in island_regions for pt in candidates(filled, sp, bb)]
    JG_PAD = 2.6
    if not island_pts:  # tight corner: smaller pad
        JG_PAD = 2.0
        island_pts = [pt for sp, bb in island_regions for pt in candidates(filled, sp, bb, radius=1.1)]
    if not island_pts:  # very tight: 1.8 mm pad (0.55 mm ring with a 0.7 mm hole)
        JG_PAD = 1.8
        island_pts = [pt for sp, bb in island_regions for pt in candidates(filled, sp, bb, step=0.25, radius=0.95)]
    xs = [p_[0] for p_ in island_pts] or [0]
    ys = [p_[1] for p_ in island_pts] or [0]
    window = (min(xs) - 30, min(ys) - 30, max(xs) + 30, max(ys) + 30)
    main_pts = []
    for sp, bb in main_regions:
        cb = (max(bb[0], window[0]), max(bb[1], window[1]), min(bb[2], window[2]), min(bb[3], window[3]))
        if cb[0] < cb[2] and cb[1] < cb[3]:
            main_pts += candidates(filled, sp, cb, step=1.0)

    def path_is_free(a_, b_):
        d = math.hypot(b_[0] - a_[0], b_[1] - a_[1])
        steps = max(2, int(d / 0.5))
        samples = [(a_[0] + (b_[0] - a_[0]) * k / steps, a_[1] + (b_[1] - a_[1]) * k / steps)
                   for k in range(steps + 1)]
        if any(inside(x_, y_, BOXES_F) for x_, y_ in samples):
            return False
        # it neither touches nor crosses another wire on top (2.6 mm pad + clearance)
        return not any(segment_distance(q, s0, s1) < 1.6 for q in samples for s0, s1 in TOP_WIRES)

    def fits_in_main(x, y, radius=1.4):
        """Same test as candidates(): the whole pad inside the main plane, away from the bodies."""
        if inside(x, y, BOXES_F, radius) or inside(x, y, BOXES_B, radius):
            return False
        for sp, bb in main_regions:
            if not (bb[0] <= x <= bb[2] and bb[1] <= y <= bb[3]):
                continue
            if all(filled.Contains(pcbnew.VECTOR2I(mm(x + radius * math.cos(math.radians(g))), mm(y + radius * math.sin(math.radians(g)))))
                   and sp.Contains(pcbnew.VECTOR2I(mm(x + radius * math.cos(math.radians(g))), mm(y + radius * math.sin(math.radians(g)))))
                   for g in range(0, 360, 30)):
                return True
        return False

    # 1st: a straight jumper (horizontal or vertical), the shortest; the wire stays aligned with the board
    best = None
    for a_ in island_pts:
        for ux, uy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            d = 4.0
            while d <= 25 and not (best and d >= best[0]):
                b_ = (a_[0] + ux * d, a_[1] + uy * d)
                if fits_in_main(*b_):
                    if path_is_free(a_, b_):
                        best = (d, a_, b_)
                    break
                d += 0.25
    # 2nd: if there is no straight one, the shortest at any angle
    if not best:
        for a_ in island_pts:
            for b_ in main_pts:
                d = math.hypot(b_[0] - a_[0], b_[1] - a_[1])
                if d < 4 or (best and d >= best[0]):
                    continue
                if path_is_free(a_, b_):
                    best = (d, a_, b_)
    if not best:
        failed.append(frozenset(island))
        continue
    n = len(gnd_jumpers) + 1
    L = gnd_jumper(n, best[1], best[2], JG_PAD)
    gnd_jumpers.append((f"JG{n}", round(L, 1), sorted(k[:2] for k in island)))
    failed = []
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
for island in failed:
    print("  no room for the jumper of island:", sorted(k[:2] for k in island))

for ref, L, island_pads in gnd_jumpers:
    print(f"  {ref}: {L} mm, connects island {island_pads}")

# ---------------- labels ----------------
# references on the silkscreen without colliding with each other or with pads, bodies, holes, jumper wires and the
# board edge (labels.py)
import labels  # noqa: E402

unplaced_labels = labels.arrange(board)
if unplaced_labels:
    print("  labels with no free spot:", unplaced_labels)
pcbnew.SaveBoard(PCB, board)

# ---------------- DRC severities in the project ----------------
pro = PCB.replace(".kicad_pcb", ".kicad_pro")
cfg = json.load(open(pro, encoding="utf-8"))
sev = cfg.setdefault("board", {}).setdefault("design_settings", {}).setdefault("rule_severities", {})
sev.update({"lib_footprint_mismatch": "ignore",   # pads enlarged on purpose (1 mm ring)
            "silk_over_copper": "ignore",         # no silkscreen in home fabrication
            "silk_overlap": "ignore",
            "silk_edge_clearance": "ignore",
            "text_height": "ignore",              # 0.6–0.7 mm labels with the value: only for the assembly sheets
            "text_thickness": "ignore"})
json.dump(cfg, open(pro, "w", encoding="utf-8"), indent=2, ensure_ascii=False)

# ---------------- summary ----------------
tracks = [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_TRACE_T]
vias = [t for t in board.GetTracks() if t.Type() == pcbnew.PCB_VIA_T]
on_top = [t for t in tracks if t.GetLayer() == pcbnew.F_Cu]
conn = board.GetConnectivity()
conn.RecalculateRatsnest()
print(f"tracks: {len(tracks)} | vias (jumper holes): {len(vias)} | stretches on the top side (jumpers): {len(on_top)}"
      f" | GND jumpers: {len(gnd_jumpers)}"
      f" | unconnected: {conn.GetUnconnectedCount(False)}")
