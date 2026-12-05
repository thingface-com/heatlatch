# 3D-printed enclosure for the HeatLatch board (70 x 88 mm): base, lid and two button pins. Writes the STL files
# and a set of check views, and checks for collisions against envelopes of the components.
# Usage: python generate_enclosure.py [--control]   (needs manifold3d, trimesh, numpy, matplotlib)
#
# Board coordinates as in the hardware README: seen from the top, origin at the top left corner, Y down.
# In 3D: x = X, y = 88 - Y (the top edge of the board is at y = 88), z up, with z = 0 at the bottom of the base.
import os
import sys

import numpy as np
import trimesh
from manifold3d import CrossSection, FillRule, JoinType, Manifold

HERE = os.path.dirname(os.path.abspath(__file__))
# where the printable files go: ../deliverables/enclosure (the check views in its views/ folder)
OUT = os.path.normpath(os.path.join(HERE, "..", "deliverables", "enclosure"))
os.makedirs(os.path.join(OUT, "views"), exist_ok=True)

# --- Text printed on the enclosure ---
# To get other labels (another language, for example), edit this table and run the script again: it checks that
# every text still falls inside solid material.
LABELS = {
    "heat": "HEAT",     # relay 2 (J5)
    "cool": "COOL",     # relay 1 (J4)
    "power": "PWR",     # power LED
    "no": "NO",         # normally open contact
    "nc": "NC",         # normally closed contact
    "in1": "IN1",       # dry-contact input 1
    "in2": "IN2",       # dry-contact input 2
}

# --- Parameters (mm) ---
BOARD_W, BOARD_H, BOARD_T = 70.0, 88.0, 1.5   # measured thickness
# board -> inner wall. 4.5 mm only on the side without openings (the left); on the others the wall comes close:
# the terminals sit inside the board outline and the windows sit right in front of the wire entries.
GAP_LEFT, GAP_RIGHT, GAP_TOP, GAP_BOTTOM = 4.5, 1.0, 1.0, 1.0
WALL = 2.4
FLOOR = 2.0
# heights MEASURED on the assembled board: 16 mm above the top face, 7 mm below the bottom face
HEIGHT_ABOVE, HEIGHT_BELOW, HEIGHT_MARGIN = 16.0, 7.0, 0.5
STANDOFF = HEIGHT_BELOW + HEIGHT_MARGIN          # bottom of the board above the floor
INNER_TOP = FLOOR + STANDOFF + BOARD_T + HEIGHT_ABOVE + HEIGHT_MARGIN   # underside of the lid
LID = 2.0
LIP_HEIGHT, LIP_THICKNESS, LIP_GAP = 3.0, 1.2, 0.3   # lid lip that goes into the base
OUTER_RADIUS = 3.0
POST_R, POST_PILOT = 4.0, 2.5       # corner posts: self-tapping M3; r 4 fits the lid countersink (r 3.2)
LID_HOLE = 3.4
BOSS_R, BOSS_PILOT = 2.8, 2.1       # board support: self-tapping M2.5 (the DRC leaves 5.8 mm free)
BUTTON_HEIGHT = 4.26    # from the bottom face of the board to the tip of the button (measured)
PIN_R, GUIDE_RI, GUIDE_RO = 1.8, 2.0, 3.2
PIN_FLANGE_R, PIN_FLANGE_HEIGHT = 3.5, 1.2
PIN_TO_BUTTON_GAP = 0.8
EARS = True             # wall-mounting tabs, on the sides, at floor level
EAR_THICKNESS, EAR_WIDTH, EAR_LENGTH, EAR_HOLE = 3.0, 16.0, 11.0, 4.5
# Button names on the bottom, in another colour (AMS): a recess in the base + the text body in its own STL
TEXT_HEIGHT, TEXT_DEPTH = 4.0, 0.6   # cap height, depth of the recess
TEXT_OFFSET = 4.5 + 1.4 + TEXT_HEIGHT / 2   # hole centre -> text centre: countersink (r 4.5) + gap + half a letter

Z_BOARD = FLOOR + STANDOFF          # bottom face of the board
Z_BOARD_TOP = Z_BOARD + BOARD_T
# inside, in MODEL coordinates (y = 88 - board Y: the top edge of the board is at y = 88)
X0, X1 = -GAP_LEFT, BOARD_W + GAP_RIGHT
Y0, Y1 = -GAP_BOTTOM, BOARD_H + GAP_TOP
Y_OUTER_TOP, Y_OUTER_BOTTOM = -(GAP_TOP + WALL), BOARD_H + GAP_BOTTOM + WALL   # outer edge, in board Y

# Positions from heatlatch.kicad_pcb (board edge at 0,0): mounting hole = hole centre; button = middle of the two
# pads (SW1 /RST, SW2 /GPIO0); LED = middle of the two pads (D1 power, D3 relay 1 = cool, D5 relay 2 = heat).
HOLES = {"H1": (66.5, 3.5), "H2": (3.5, 44.0), "H3": (3.5, 84.5), "H4": (66.5, 84.5), "H5": (47.0, 24.0)}
BUTTONS = {"SW1 RESET": (35.0, 85.4), "SW2 FLASH": (57.0, 45.5)}
LEDS = {"D1 POWER": (66.5, 23.77), "D3 RELAY1": (29.32, 48.0), "D5 RELAY2": (10.27, 48.0)}


def yy(Y):
    return BOARD_H - Y


def box(x0, y0, z0, x1, y1, z1):
    return Manifold.cube([x1 - x0, y1 - y0, z1 - z0]).translate([x0, y0, z0])


def cylinder(x, y, z0, z1, r, r_top=None):
    return Manifold.cylinder(z1 - z0, r, r if r_top is None else r_top, 64).translate([x, y, z0])


def rounded_rectangle(x0, y0, x1, y1, r, z0, z1):
    base_ = CrossSection.square([x1 - x0 - 2 * r, y1 - y0 - 2 * r]).translate([x0 + r, y0 + r])
    return base_.offset(r, JoinType.Round, 2.0, 64).extrude(z1 - z0).translate([0, 0, z0])


def post_centres():
    """One post per corner, at POST_R + 0.5 from the board corner. On the diagonal; if the wall on one side still
    holds the post (the left side, 4.5 mm), it sits against the inside of that wall and only sticks out on the
    other side. Where the wall is close to the board the post sticks out of it: that is the bulge at the corners."""
    d = POST_R + 0.5
    s = d / np.sqrt(2)
    centres = []
    for sx, gx in ((-1, GAP_LEFT), (1, GAP_RIGHT)):
        for sy, gy in ((-1, GAP_BOTTOM), (1, GAP_TOP)):
            lim_x, lim_y = gx + WALL - POST_R, gy + WALL - POST_R   # largest offset without leaving the wall
            ox, oy = s, s
            if 0 < lim_x < s:
                ox, oy = lim_x, np.sqrt(d * d - lim_x ** 2)
            elif 0 < lim_y < s:
                ox, oy = np.sqrt(d * d - lim_y ** 2), lim_y
            cx = -ox if sx < 0 else BOARD_W + ox
            cy = -oy if sy < 0 else BOARD_H + oy
            centres.append((cx, cy))
    return centres


# Terminal windows: (wall, start and end along the edge, in board coordinates)
WINDOWS = {
    "J5 relay 2 (mains)": ("top", 3.4, 18.7),
    "J4 relay 1 (mains)": ("top", 22.45, 37.75),
    "J6 inputs": ("bottom", 10.5, 30.85),
    "J1 5 V": ("right", 9.4, 19.6),
}
WINDOW_Z0, WINDOW_Z1 = Z_BOARD_TOP + 0.5, Z_BOARD_TOP + 9.5
J3_NOTCH = (37.5, 43.5, INNER_TOP - 6.0)   # right wall, Y from/to, z of the bottom: DS18B20 cable


def window(wall, a, b, z0, z1):
    e = WALL + 2
    if wall == "top":
        return box(a, yy(0) + GAP_TOP - 1, z0, b, yy(0) + GAP_TOP + e, z1)
    if wall == "bottom":
        return box(a, yy(BOARD_H) - GAP_BOTTOM - e, z0, b, yy(BOARD_H) - GAP_BOTTOM + 1, z1)
    if wall == "right":
        return box(BOARD_W + GAP_RIGHT - 1, yy(b), z0, BOARD_W + GAP_RIGHT + e, yy(a), z1)
    raise ValueError(wall)


def text_2d(word, height):
    """Outline of the word in bold, centred on the origin; height = cap height."""
    from matplotlib.font_manager import FontProperties
    from matplotlib.textpath import TextPath
    font = FontProperties(family="DejaVu Sans", weight="bold")
    polys = [p for p in TextPath((0, 0), word, size=10, prop=font).to_polygons() if len(p) >= 3]
    cs = CrossSection([np.asarray(p, dtype=float) for p in polys], FillRule.EvenOdd)
    e = TextPath((0, 0), "E", size=10, prop=font).get_extents()
    k = height / e.height
    cs = cs.scale([k, k])
    x0, _, x1, _ = cs.bounds()
    # vertically, centre on the cap height above the baseline (the tail of a Q does not shift it)
    return cs.translate([-(x0 + x1) / 2, -(e.y0 + e.y1) / 2 * k])


def button_text():
    """RESET and FLASH on the bottom, next to the pin holes. Mirrored in x: the reader looks at the enclosure
    from below. Body from z = 0 to TEXT_DEPTH."""
    everything = Manifold()
    for name, (X, Y) in BUTTONS.items():
        cs = text_2d(name.split()[1], TEXT_HEIGHT).mirror([1, 0])
        everything += cs.extrude(TEXT_DEPTH).translate([X, yy(Y) + TEXT_OFFSET, 0])
    return everything


# Lid labels. Size (cap height): 2.6 for all of them (the stroke ends up ~0.5 mm wide, the least a 0.4 nozzle
# prints well). Alignment:
# - the edge texts sit TEXT_MARGIN from the outer edge of the lid: the relay block against the top; J1 and J3
#   right-aligned, in a U-shaped frame open towards the edge; GND/IN1/IN2/GND against the bottom;
# - each connector text is centred on the connector (in the middle of the pins, along the direction it runs);
# - the heat and cool labels are centred under the LED hole; the power label follows the right column (J1, power,
#   J3).
TEXT_MARGIN = 3.0
TEXT_GAP = 1.4                       # between lines and between the LED hole and its label
SMALL_HEIGHT = 2.6
FUNCTION_HEIGHT = 2.2   # heat/cool: inside a frame, between terminals and LEDs 19 mm apart; 2.6 touched the line
EDGE_TOP, EDGE_BOTTOM = Y_OUTER_TOP + TEXT_MARGIN, Y_OUTER_BOTTOM - TEXT_MARGIN     # in board Y
EDGE_RIGHT = X1 + WALL - TEXT_MARGIN
LED_HOLE_R = 1.75

# Relay terminal pins (X of pin 1, 2, 3 on the PCB; both are rotated 180 degrees: pin 1 is on the right)
# 1 = NO, 2 = COM, 3 = NC. Above NO and NC the letters, and below them the symbol of the contact at rest
# (the COM blade touching NC, NO open).
RELAY_PINS = {"J5": (16.08, 11.00, 5.92), "J4": (35.13, 30.05, 24.97)}
J1_PINS_Y = (17.00, 11.92)           # J1 runs along Y on the right edge (GND, +5 V)
J3_PINS_Y = (43.00, 40.46, 37.92)    # J3 (DS18B20), likewise
J6_PINS_X = (13.00, 18.08, 23.16, 28.24)
CONTACT_R, BLADE_R, BLADE_RISE = 0.7, 0.4, 1.2
# frame of each relay: a U that comes from the top edge of the lid and wraps letters, symbol and function
FRAME_STROKE, FRAME_GAP, FRAME_RADIUS = 0.36, 1.0, 1.5   # thin line (0.36: near the minimum of a 0.4 nozzle), gap, corner
FRAME_GAP_LED_V = 0.7    # above and below the heat and cool boxes
FRAME_GAP_LED = 1.2      # gap of the LED frames (hole + label)
FRAME_TO_EDGE = 0.5      # the legs stop this far from the outer edge

# the relay block, from top to bottom: NO/NC letters, contact symbol and the function (heat/cool)
Y_LETTERS = EDGE_TOP + SMALL_HEIGHT / 2
Y_SYMBOL = Y_LETTERS + SMALL_HEIGHT / 2 + TEXT_GAP + BLADE_RISE + CONTACT_R
Y_FUNCTION = Y_SYMBOL + CONTACT_R + TEXT_GAP + FUNCTION_HEIGHT / 2
LED_TO_LABEL = LED_HOLE_R + TEXT_GAP + FUNCTION_HEIGHT / 2      # from the LED centre to the label centre

# Heat and cool LEDs: the hole on top and the label below, centred on the LED, in a box; both the same size.
# The power LED (D1) sits in the right column and follows J1 and J3 (see right_column_labels).
LED_LABELS = [(LABELS["heat"], "D5 RELAY2"), (LABELS["cool"], "D3 RELAY1")]

# Extra free-standing lid labels: (text, board X, board Y, height, "c" = X is the centre / "r" = X is the right
# edge / "l" = the left edge)
LID_LABELS = [
]


J6_MARGIN, J6_GAP = 1.8, 1.2   # edge connectors with a U frame: margin to the edge and gap of the frame


# J6 (1 = GND, 2 = INPUT1, 3 = INPUT2, 4 = GND): the labels stand upright (rotated 90 degrees, read from bottom to
# top), each centred on its pin and all starting on the same line, J6_MARGIN from the bottom edge (closer than
# the other edge texts), in a frame with a J6_GAP gap.
# J1 and J3, on the right edge: the name of each pin, right-aligned J6_MARGIN from the edge, in a U frame open
# towards the edge (like J6). J1: 1 = GND, 2 = +5 V. J3 (DS18B20): 1 = GND, 2 = DQ, 3 = 3.3 V; its pitch
# (2.54 mm) is smaller than a letter, so the names spread to MIN_NAME_PITCH, centred on the middle pin.
MIN_NAME_PITCH = SMALL_HEIGHT + 1.0
RIGHT_CONNECTORS = {"J1": (("GND", "5V"), J1_PINS_Y), "J3": (("GND", "DQ", "3V3"), J3_PINS_Y)}


RIGHT_GAP = 1.0   # gap of the frames in the right column (with 1.2 the power label was 0.6 mm from the J1 frame)


def right_column_labels():
    """{name: CrossSection} of the right column: J1, the power LED (hole + label) and J3. The names are
    right-aligned, J6_MARGIN from the edge; each group goes in a U frame open towards the edge."""
    x_right = X1 + WALL - J6_MARGIN
    out = {}
    lx, ly = LEDS["D1 POWER"]
    out["POWER"] = (placed_text(LABELS["power"], x_right, ly + LED_HOLE_R + TEXT_GAP + SMALL_HEIGHT / 2, SMALL_HEIGHT, "r")
                    + CrossSection.circle(LED_HOLE_R, 48).translate([lx, yy(ly)]))
    for con, (names, ys) in RIGHT_CONNECTORS.items():
        middle, n = sum(ys) / len(ys), len(ys)
        pitch = max(abs(ys[0] - ys[1]), MIN_NAME_PITCH) * (1 if ys[1] > ys[0] else -1)   # name k goes to the side of pin k
        cs = CrossSection()
        for k, name in enumerate(names):
            y = middle + (k - (n - 1) / 2) * pitch
            cs += placed_text(name, x_right, y, SMALL_HEIGHT, "r")
        out[con] = cs
    return out


def j6_labels():
    """[(CrossSection in the model)] of the four J6 labels."""
    out = []
    for t, x in zip(("GND", LABELS["in1"], LABELS["in2"], "GND"), J6_PINS_X):
        cs = text_2d(t, SMALL_HEIGHT).rotate(90)
        x0, y0, x1, y1 = cs.bounds()
        out.append(cs.translate([x - (x0 + x1) / 2, yy(Y_OUTER_BOTTOM - J6_MARGIN) - y0]))
    return out


def ring(x0, x1, y0, y1, r=FRAME_RADIUS, w=FRAME_STROKE):
    """Outline of width w of a rounded rectangle; x0..x1 and y0..y1 = outer edge, in model coordinates."""
    def rect(d):
        rr = max(r - d, 0.05)
        q = CrossSection.square([x1 - x0 - 2 * d - 2 * rr, y1 - y0 - 2 * d - 2 * rr])
        return q.translate([x0 + d + rr, y0 + d + rr]).offset(rr, JoinType.Round, 2.0, 48)
    return rect(0) - rect(w)


def u_frame(content, open_side, gap=FRAME_GAP, x_left=None):
    """A U around content (CrossSection), open towards the top, bottom or right edge of the lid, with the legs
    stopping FRAME_TO_EDGE from the outer edge."""
    x0, y0, x1, y1 = content.bounds()
    f = gap + FRAME_STROKE
    y_top, y_bottom = yy(Y_OUTER_TOP + FRAME_TO_EDGE), yy(Y_OUTER_BOTTOM - FRAME_TO_EDGE)
    x_right = X1 + WALL - FRAME_TO_EDGE
    if open_side == "right":
        xl = x0 - f if x_left is None else x_left
        u = ring(xl, x_right + 5, y0 - f, y1 + f)
        cut = CrossSection.square([x_right - xl + 1, y1 - y0 + 2 * f + 2]).translate([xl - 1, y0 - f - 1])
    elif open_side == "top":
        u = ring(x0 - f, x1 + f, y0 - f, y_top + 5)
        cut = CrossSection.square([x1 - x0 + 2 * f + 2, y_top - (y0 - f) + 1]).translate([x0 - f - 1, y0 - f - 1])
    else:
        u = ring(x0 - f, x1 + f, y_bottom - 5, y1 + f)
        cut = CrossSection.square([x1 - x0 + 2 * f + 2, y1 + f + 1 - y_bottom]).translate([x0 - f - 1, y_bottom])
    return u ^ cut


def placed_text(word, X, Y, height, align):
    """The text in place, in model coordinates; X and Y are board coordinates."""
    cs = text_2d(word, height)
    if align == "r":
        X -= cs.bounds()[2]
    elif align == "l":
        X -= cs.bounds()[0]
    return cs.translate([X, yy(Y)])


def relay_contacts():
    cs = CrossSection()
    for x_no, x_c, x_nc in RELAY_PINS.values():
        block = CrossSection()
        for letters, x in ((LABELS["no"], x_no), ("", x_c), (LABELS["nc"], x_nc)):   # COM is the blade pivot, no letters
            if letters:
                block += text_2d(letters, SMALL_HEIGHT).translate([x, yy(Y_LETTERS)])
            block += CrossSection.circle(CONTACT_R, 32).translate([x, yy(Y_SYMBOL)])
        # blade: from COM until it touches the NC contact (slightly above it)
        block += CrossSection.batch_hull([
            CrossSection.circle(BLADE_R, 24).translate([x_c, yy(Y_SYMBOL)]),
            CrossSection.circle(BLADE_R, 24).translate([x_nc, yy(Y_SYMBOL - BLADE_RISE)])])
        function = LABELS["heat"] if x_c == RELAY_PINS["J5"][1] else LABELS["cool"]
        block += placed_text(function, x_c, Y_FUNCTION, FUNCTION_HEIGHT, "c")
        # the frame uses the width of the heat label, so both blocks come out the same
        wide = placed_text(LABELS["heat"], x_c, Y_FUNCTION, FUNCTION_HEIGHT, "c")
        cs += block + u_frame(block + wide, "top")
    return cs


def lid_text():
    """Connector labels on the top face of the lid (read from above, not mirrored)."""
    z = INNER_TOP + LID
    cs = relay_contacts()
    for word, X, Y, height, align in LID_LABELS:
        cs += placed_text(word, X, Y, height, align)
    # LEDs: a box the size of the largest content (hole + label)
    f = FRAME_GAP_LED + FRAME_STROKE
    width = max(max(text_2d(w, FUNCTION_HEIGHT).bounds()[2] - text_2d(w, FUNCTION_HEIGHT).bounds()[0], 2 * LED_HOLE_R)
                for w, _ in LED_LABELS) + 2 * f
    for word, led in LED_LABELS:
        lx, ly = LEDS[led]
        xc = lx
        half = width / 2
        t = placed_text(word, xc, ly + LED_TO_LABEL, FUNCTION_HEIGHT, "c")
        fv = FRAME_GAP_LED_V + FRAME_STROKE
        # the bottom comes from the baseline (not from the lowest point of the text: the tail of a Q pulled the box down)
        y_top, y_bottom = yy(ly - LED_HOLE_R) + fv, yy(ly + LED_TO_LABEL) - FUNCTION_HEIGHT / 2 - fv   # model: y grows upwards
        if 2 * half < (t.bounds()[2] - t.bounds()[0]) + 2 * f - 1e-6:
            raise SystemExit(f"label {word} does not fit in the {2 * half:.1f} mm box")
        cs += t + ring(xc - half, xc + half, y_bottom, y_top)
    j6 = CrossSection()
    for t in j6_labels():
        j6 += t
    cs += j6 + u_frame(j6, "bottom", J6_GAP)
    # right column: the three frames share the same left side (that of the widest content)
    right = right_column_labels()
    x_left = min(c.bounds()[0] for c in right.values()) - RIGHT_GAP - FRAME_STROKE
    for name, c in right.items():
        # the power group carries the LED hole inside: the hole is not text, so only the frame and the label go
        # into the body
        label = c if name != "POWER" else c - CrossSection.circle(LED_HOLE_R, 48).translate(
            [LEDS["D1 POWER"][0], yy(LEDS["D1 POWER"][1])])
        cs += label + u_frame(c, "right", RIGHT_GAP, x_left)
    return cs.extrude(TEXT_DEPTH).translate([0, 0, z - TEXT_DEPTH])


def check_text(name, txt, solid):
    """The text has to fall entirely inside the solid part (no hole, countersink or edge)."""
    outside = (txt - solid).volume()
    print(f"text {name}: volume {txt.volume():.1f} mm3, outside the solid part {outside:.3f} mm3 (must be 0)")
    return 1 if outside > 1e-3 or txt.volume() < 5 else 0


def base():
    ext = rounded_rectangle(X0 - WALL, Y0 - WALL, X1 + WALL, Y1 + WALL, OUTER_RADIUS, 0, INNER_TOP)
    body = ext - box(X0, Y0, FLOOR, X1, Y1, INNER_TOP + 1)
    for cx, cy in post_centres():
        body += cylinder(cx, cy, 0, INNER_TOP, POST_R)
    for X, Y in HOLES.values():
        body += cylinder(X, yy(Y), FLOOR - 0.1, Z_BOARD, BOSS_R)
    guide_top = Z_BOARD - BUTTON_HEIGHT - PIN_TO_BUTTON_GAP - PIN_FLANGE_HEIGHT
    for X, Y in BUTTONS.values():
        body += cylinder(X, yy(Y), 0, guide_top, GUIDE_RO)
    if EARS:
        ym = (Y0 + Y1) / 2
        for side in (-1, 1):
            xe = X0 - WALL if side < 0 else X1 + WALL
            xo = xe + side * EAR_LENGTH
            ear = rounded_rectangle(min(xe, xo) - 2, ym - EAR_WIDTH / 2, max(xe, xo) + (0 if side < 0 else 0),
                                    ym + EAR_WIDTH / 2, 2.0, 0, EAR_THICKNESS)
            body += ear
            body -= cylinder(xe + side * (EAR_LENGTH / 2 + 0.5), ym, -1, EAR_THICKNESS + 1, EAR_HOLE / 2)
    # holes
    for cx, cy in post_centres():
        body -= cylinder(cx, cy, INNER_TOP - 12, INNER_TOP + 1, POST_PILOT / 2)
    for X, Y in HOLES.values():
        body -= cylinder(X, yy(Y), FLOOR + 1.0, Z_BOARD + 1, BOSS_PILOT / 2)
    for X, Y in BUTTONS.values():
        body -= cylinder(X, yy(Y), -1, guide_top + 1, GUIDE_RI)
        body -= cylinder(X, yy(Y), -0.01, 1.3, 4.5, GUIDE_RI)    # countersink: a finger reaches the pin
    for wall, a, b in WINDOWS.values():
        body -= window(wall, a, b, WINDOW_Z0, WINDOW_Z1)
    a, b, z = J3_NOTCH
    body -= window("right", a, b, z, INNER_TOP + 1)
    return body


def lid():
    ext = rounded_rectangle(X0 - WALL, Y0 - WALL, X1 + WALL, Y1 + WALL, OUTER_RADIUS, INNER_TOP,
                            INNER_TOP + LID)
    for cx, cy in post_centres():   # the lid follows the bulge of the posts
        ext += cylinder(cx, cy, INNER_TOP, INNER_TOP + LID, POST_R)
    f = LIP_GAP
    lip = box(X0 + f, Y0 + f, INNER_TOP - LIP_HEIGHT, X1 - f, Y1 - f, INNER_TOP + 0.01)
    lip -= box(X0 + f + LIP_THICKNESS, Y0 + f + LIP_THICKNESS, INNER_TOP - LIP_HEIGHT - 1, X1 - f - LIP_THICKNESS,
               Y1 - f - LIP_THICKNESS, INNER_TOP + 1)
    for cx, cy in post_centres():
        lip -= cylinder(cx, cy, INNER_TOP - LIP_HEIGHT - 1, INNER_TOP + 1, POST_R + 0.5)
    a, b, _ = J3_NOTCH
    lip -= window("right", a - 1, b + 1, INNER_TOP - LIP_HEIGHT - 1, INNER_TOP + 1)
    body = ext + lip
    for cx, cy in post_centres():
        body -= cylinder(cx, cy, INNER_TOP - 1, INNER_TOP + LID + 1, LID_HOLE / 2)
        body -= cylinder(cx, cy, INNER_TOP + LID - 1.6, INNER_TOP + LID + 0.01, LID_HOLE / 2, 3.2)
    for X, Y in LEDS.values():
        body -= cylinder(X, yy(Y), INNER_TOP - 1, INNER_TOP + LID + 1, 1.75)
    return body


def button_pin(x, y):
    """Button pin in its working position (it rests with the flange on top of the guide)."""
    guide_top = Z_BOARD - BUTTON_HEIGHT - PIN_TO_BUTTON_GAP - PIN_FLANGE_HEIGHT
    stem = cylinder(x, y, 0.2, guide_top + 0.01, PIN_R)
    flange = cylinder(x, y, guide_top, guide_top + PIN_FLANGE_HEIGHT, PIN_FLANGE_R)
    return stem + flange


# --- Component envelopes (for the collision check) ---
# (x0, x1, y0, y1) of the footprint bbox on the board; height above (F) or below (B) the board.
COMPONENTS_TOP = {
    "K1": (22.12, 38.08, 14.47, 34.70, HEIGHT_ABOVE), "K2": (3.08, 19.02, 14.47, 34.70, HEIGHT_ABOVE),
    "J4": (21.95, 38.24, 0.66, 11.79, 10.5), "J5": (2.90, 19.20, 0.66, 11.79, 10.5),
    "J6": (9.98, 31.36, 76.81, 87.94, 10.5), "J1": (58.31, 69.44, 8.89, 20.11, 10.5),
    "J3+plug": (62.60, 69.45, 36.17, 44.84, 15.0), "J2+plug": (64.25, 67.85, 71.25, 79.92, 14.0),
    "D1": (64.31, 68.78, 21.38, 26.27, 9.0), "D3": (26.93, 31.82, 45.81, 50.28, 9.0),
    "D5": (7.88, 12.77, 45.81, 50.28, 9.0),
}
COMPONENTS_BOTTOM = {
    "C1": (50.48, 57.62, 8.53, 17.98, HEIGHT_BELOW), "U2 ESP-12F": (40.98, 59.12, 60.92, 86.28, 3.3),
    "U1": (55.35, 62.67, 22.62, 31.48, 1.9), "D6": (55.48, 62.58, 4.78, 8.32, 2.5),
    "SW1": (30.05, 40.05, 83.33, 87.58, BUTTON_HEIGHT), "SW2": (52.05, 62.05, 43.42, 47.67, BUTTON_HEIGHT),
    "C3": (54.48, 56.62, 31.67, 36.38, 1.9),
}
THT_LEGS_BELOW = 2.0   # tips of the legs soldered underneath


def envelopes():
    m = box(0, yy(BOARD_H), Z_BOARD, BOARD_W, yy(0), Z_BOARD_TOP)
    parts = {"board": m}
    for name, (x0, x1, y0, y1, h) in COMPONENTS_TOP.items():
        parts[name] = box(x0, yy(y1), Z_BOARD_TOP, x1, yy(y0), Z_BOARD_TOP + h)
    for name, (x0, x1, y0, y1, h) in COMPONENTS_BOTTOM.items():
        parts[name] = box(x0, yy(y1), Z_BOARD - h, x1, yy(y0), Z_BOARD)
    # THT legs underneath, over the whole area of the top components (except the mounting holes)
    legs = Manifold()
    for name, (x0, x1, y0, y1, h) in COMPONENTS_TOP.items():
        legs += box(x0, yy(y1), Z_BOARD - THT_LEGS_BELOW, x1, yy(y0), Z_BOARD)
    parts["THT legs"] = legs
    return parts


def check(enclosure_parts, envs):
    errors = 0
    for name_c, c in enclosure_parts.items():
        for name_e, e in envs.items():
            # the board rests on the supports (face to face): only penetration above 0.01 mm3 counts
            v = (c ^ e).volume()
            if v > 0.01:
                print(f"COLLISION: {name_c} x {name_e}: {v:.2f} mm3")
                errors += 1
    return errors


def save_stl(m, name):
    mesh = m.to_mesh()
    t = trimesh.Trimesh(vertices=np.asarray(mesh.vert_properties)[:, :3], faces=np.asarray(mesh.tri_verts))
    path = os.path.join(OUT, name)
    t.export(path)
    return t, path


def view(parts, file, title, elev=28, azim=-60, width=900, height=760):
    """Orthographic view with a z-buffer (matplotlib 3D sorts the faces badly)."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    a, e = np.radians(azim), np.radians(elev)
    # camera: rotate about z by the azimuth and tilt by the elevation
    rz = np.array([[np.cos(a), -np.sin(a), 0], [np.sin(a), np.cos(a), 0], [0, 0, 1]])
    rx = np.array([[1, 0, 0], [0, np.sin(e), np.cos(e)], [0, -np.cos(e), np.sin(e)]])
    rot = rx @ rz.T
    light = rot.T @ np.array([-0.3, 0.5, 0.8])
    light /= np.linalg.norm(light)
    tris, colours = [], []
    for m, colour in parts:
        mesh = m.to_mesh()
        v = np.asarray(mesh.vert_properties)[:, :3]
        t = v[np.asarray(mesh.tri_verts)]
        n = np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0])
        n /= np.linalg.norm(n, axis=1, keepdims=True) + 1e-12
        k = 0.3 + 0.7 * np.abs(n @ light)
        tris.append(t @ rot.T)
        colours.append(np.clip(np.outer(k, colour), 0, 1))
    t = np.vstack(tris)
    c = np.vstack(colours)
    mn, mx = t.reshape(-1, 3).min(0), t.reshape(-1, 3).max(0)
    scale = 0.92 * min(width / (mx[0] - mn[0]), height / (mx[1] - mn[1]))
    px = (t[:, :, 0] - (mn[0] + mx[0]) / 2) * scale + width / 2
    py = height / 2 - (t[:, :, 1] - (mn[1] + mx[1]) / 2) * scale
    pz = t[:, :, 2]
    img = np.ones((height, width, 3))
    zb = np.full((height, width), -np.inf)
    for i in range(len(t)):
        x, y, z = px[i], py[i], pz[i]
        x0, x1 = max(int(np.floor(x.min())), 0), min(int(np.ceil(x.max())), width - 1)
        y0, y1 = max(int(np.floor(y.min())), 0), min(int(np.ceil(y.max())), height - 1)
        if x0 > x1 or y0 > y1:
            continue
        d = (y[1] - y[2]) * (x[0] - x[2]) + (x[2] - x[1]) * (y[0] - y[2])
        if abs(d) < 1e-9:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        l0 = ((y[1] - y[2]) * (gx - x[2]) + (x[2] - x[1]) * (gy - y[2])) / d
        l1 = ((y[2] - y[0]) * (gx - x[2]) + (x[0] - x[2]) * (gy - y[2])) / d
        l2 = 1 - l0 - l1
        inside = (l0 >= -1e-6) & (l1 >= -1e-6) & (l2 >= -1e-6)
        zz = l0 * z[0] + l1 * z[1] + l2 * z[2]
        sub = zb[y0:y1 + 1, x0:x1 + 1]
        front = inside & (zz > sub)
        sub[front] = zz[front]
        img[y0:y1 + 1, x0:x1 + 1][front] = c[i]
    fig = plt.figure(figsize=(width / 100, height / 100 + 0.4), dpi=100)
    plt.imshow(img)
    plt.axis("off")
    plt.title(title)
    fig.savefig(os.path.join(OUT, "views", file), bbox_inches="tight")
    plt.close(fig)


def main():
    b, t = base(), lid()
    pins = [button_pin(X, yy(Y)) for X, Y in BUTTONS.values()]
    envs = envelopes()
    parts = {"base": b, "lid": t}
    for name, p in zip(BUTTONS, pins):
        parts["pin " + name] = p
    errors = check(parts, envs)
    errors += check({"lid": t}, {"base": b})
    for name, p in zip(BUTTONS, pins):
        errors += check({"pin " + name: p}, {"base": b})

    # STL files in printing position
    # text in another colour: a recess in the part + the text as its own body, in the same position
    txt, txt_lid = button_text(), lid_text()
    errors += check_text("on the bottom", txt, b) + check_text("on the lid", txt_lid, t)
    if "--control" in sys.argv:   # positive control: a text on top of the pin hole has to fail
        X, Y = BUTTONS["SW1 RESET"]
        bad = text_2d("RESET", TEXT_HEIGHT).extrude(TEXT_DEPTH).translate([X, yy(Y), 0])
        print("control (must be 1):", check_text("control", bad, b))
    b, t = b - txt, t - txt_lid
    save_stl(b, "enclosure_base.stl")
    save_stl(txt, "enclosure_base_text.stl")
    # top face on the bed: a 180 degree ROTATION about X (y and z change sign). Mirroring in z also puts the face
    # on the bed, but prints the mirror image: the text would come out backwards.
    flip = lambda m: m.rotate([180, 0, 0]).translate([0, 0, INNER_TOP + LID])
    save_stl(flip(t), "enclosure_lid.stl")
    save_stl(flip(txt_lid), "enclosure_lid_text.stl")
    guide_top = Z_BOARD - BUTTON_HEIGHT - PIN_TO_BUTTON_GAP - PIN_FLANGE_HEIGHT
    printed_pins = Manifold()
    for i, p in enumerate(pins):
        bb = p.bounding_box()
        cx, cy = (bb[0] + bb[3]) / 2, (bb[1] + bb[4]) / 2
        # upside down: the flange on the bed
        printed_pins += p.rotate([180, 0, 0]).translate([-cx + i * 10, cy, guide_top + PIN_FLANGE_HEIGHT])
    save_stl(printed_pins, "enclosure_button_pins.stl")

    bb = b.bounding_box()
    print(f"base: {bb[3]-bb[0]:.1f} x {bb[4]-bb[1]:.1f} x {bb[5]-bb[2]:.1f} mm; "
          f"closed enclosure: height {INNER_TOP + LID:.1f} mm")
    print(f"inside: {X1-X0:.1f} x {Y1-Y0:.1f} mm (gap: left {GAP_LEFT}, right {GAP_RIGHT}, "
          f"top {GAP_TOP}, bottom {GAP_BOTTOM} mm)")
    print("posts:", ", ".join(f"({x:.2f}, {y:.2f})" for x, y in post_centres()))
    print(f"pins: guide up to z={guide_top:.2f}, button tip at z={Z_BOARD - BUTTON_HEIGHT:.2f}")

    board = Manifold()
    for name, e in envs.items():
        board += e
    grey, green, orange, light = (0.55, 0.62, 0.70), (0.25, 0.65, 0.35), (0.95, 0.55, 0.15), (0.85, 0.85, 0.88)
    orange_pins = [(p, orange) for p in pins]
    view([(b, grey), (board, green)] + orange_pins, "view_base_with_board.png",
         "Base with the board (green: component envelopes)", elev=40, azim=-30)
    view([(b, grey)] + orange_pins, "view_base.png", "Base (orange: button pins)", elev=45, azim=-30)
    view([(b, grey)] + orange_pins, "view_base_back.png", "Base, from the other side", elev=35, azim=150)
    view([(b, grey), (t, light), (txt_lid, (0.15, 0.15, 0.15))], "view_closed.png", "Closed enclosure", elev=30,
         azim=-40)
    view([(t, light), (txt_lid, (0.15, 0.15, 0.15))], "view_lid.png", "Lid seen from above", elev=90, azim=0)
    view([(b, grey), (txt, (0.95, 0.95, 0.95))] + orange_pins, "view_bottom.png",
         "Bottom (button pins and the text in another colour)", elev=-50, azim=-30)
    view([(b, grey), (txt, (0.95, 0.95, 0.95))], "view_bottom_text.png", "Bottom seen from below (as it reads)",
         elev=-90, azim=180)
    print("collisions:", errors)
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
