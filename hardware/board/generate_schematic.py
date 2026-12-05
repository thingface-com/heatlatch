# Writes heatlatch.kicad_sch: the connectivity comes from circuit.py (SKiDL); this file only adds positions, wires,
# labels and finishing touches.
# Usage: python generate_schematic.py   (then: kicad-cli sch upgrade / erc)
import builtins
import datetime
import os
import runpy

from kicad_sch import Q, direction, dump, flat_symbol, pins, props, transform, uid

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = "heatlatch"
OUTPUT = os.path.join(HERE, PROJECT + ".kicad_sch")
# Seed of the fixed UUIDs. The board refers to the schematic symbols by these UUIDs, so the seed keeps the
# project's original name: changing it breaks the link between heatlatch.kicad_sch and heatlatch.kicad_pcb.
UUID_SEED = "termostato"
POWER_NETS = {"+5V": "+5V", "+3V3": "+3V3", "GND": "GND"}
CHAR_WIDTH = 1.1  # average character width in the 1.27 mm font

os.chdir(HERE)
runpy.run_path("circuit.py")  # builds the circuit (without writing the netlist)
circuit = builtins.default_circuit
parts = {p.ref: p for p in circuit.parts}

ROOT = uid(f"{UUID_SEED}:raiz")
_symbols = {}


def sym(lib, name):
    if (lib, name) not in _symbols:
        _symbols[(lib, name)] = flat_symbol(lib, name)
    return _symbols[(lib, name)]


def lib_of(ref):
    p = parts[ref]
    return str(p.lib.filename), p.name


# ---------------- layout ----------------
POS = {}           # ref -> (x, y, rot, fields)
WIRES = []         # ((x1, y1), (x2, y2))
HAND_WIRED = set()  # (ref, pin) connected by a hand-drawn wire: no automatic label/power symbol
STUB_LENGTH = {}   # (ref, pin) -> length of the wire up to the label/power symbol
BLOCKS = []        # (title, x1, y1, x2, y2)
TEXTS = []         # (text, x, y, size, bold)


GRID = 1.27


def g(v):
    """Snaps to KiCad's connection grid (50 mil)."""
    return round(round(v / GRID) * GRID, 3)


MIRRORED = set()  # refs drawn upside down (mirror x)


def pos(ref, x, y, rot=0, fields=None, mirror=False):
    POS[ref] = (g(x), g(y), rot, fields)
    if mirror:
        MIRRORED.add(ref)


def pin_angle(ref, angle):
    """Angle of the pin on the sheet (the vertical mirror swaps up and down)."""
    return ((360 - angle) % 360 if ref in MIRRORED else angle) + POS[ref][2]


def P(ref, n):
    x, y, rot, _ = POS[ref]
    px, py, _ = pins(sym(*lib_of(ref)))[str(n)]
    return transform(px, py, x, y, rot, ref in MIRRORED)


def wire(*pts, pins_=()):
    for a, b in zip(pts, pts[1:]):
        WIRES.append((a, b))
    HAND_WIRED.update(pins_)


def block(title, x1, y1, x2, y2):
    BLOCKS.append((title, x1, y1, x2, y2))


EXTRA_POWERS = []  # (net, (x, y), exit angle)
EXTRA_LABELS = []  # (name, (x, y), angle)


def side_power(ref, n, net, sideways=5.08):
    """Power on a side pin: a wire outwards that then goes up (+V) or down (GND), symbol in its natural position."""
    x, y = P(ref, n)
    _, _, angle = pins(sym(*lib_of(ref)))[str(n)]
    dx, _ = direction((pin_angle(ref, angle) + 180) % 360)
    a = (g(x + dx * sideways), y)
    up = net != "GND"
    b = (a[0], g(y - 2.54 if up else y + 2.54))
    wire((x, y), a, b, pins_={(ref, str(n))})
    EXTRA_POWERS.append((net, b, 90 if up else 270))


# --- power ---
block("POWER 5 V → 3.3 V", 15, 15, 205, 75)
pos("J1", 20, 42, 180)  # pin 2 (VIN) on top, pin 1 (GND) at the bottom
side_power("J1", 1, "GND")
# D6: reverse-polarity Schottky, between the terminal (VIN) and +5V
_vin = P("J1", 2)
pos("D6", _vin[0] + 10.16, _vin[1], 180, fields="top")  # anode on the left
wire(_vin, P("D6", 2), pins_={("J1", "2"), ("D6", "2")})
EXTRA_LABELS.append(("VIN", (g(_vin[0] + 2.54), _vin[1]), 0))
side_power("D6", 1, "+5V", sideways=2.54)
pos("C1", 52, 44, fields="right")
pos("#FLG1", 63, 37, 180)
pos("#FLG2", 63, 53)
pos("C2", 76, 44, fields="right")
pos("U1", 103, 44)
pos("C3", 128, 44, fields="right")
pos("C4", 147, 44, fields="right")
pos("R1", 166, 39, fields="right")
pos("D1", 166, 50, 90, fields="right")
wire(P("R1", 2), P("D1", 2), pins_={("R1", "2"), ("D1", "2")})

# --- ESP-12F ---
block("ESP-12F (ESP8266)", 15, 80, 205, 158)
pos("U2", 105, 130)
pos("C5", 35, 102, fields="right")
pos("C6", 48, 102, fields="right")
for i, ref in enumerate(("R2", "R3", "R4", "R5", "R6")):
    pos(ref, 145 + i * 12, 100, fields="right")
pos("C10", 145, 128, fields="right")  # EN: 10k + 1uF
pos("C9", 157, 128, fields="right")   # RST: 10k + 100nF
pos("JP1", 45, 140, fields="top")  # +3V3 -> 3V3_PULLUP (a wire over the signals on the board)
side_power("JP1", 1, "+3V3")

# --- programming ---
block("PROGRAMMING (3.3 V USB-serial)", 15, 163, 205, 206)
pos("J2", 60, 186, 180)
side_power("J2", 1, "GND")
pos("SW1", 120, 179, fields="top")
pos("SW2", 120, 195, fields="top")
side_power("SW1", 2, "GND")
side_power("SW2", 2, "GND")

# --- dry-contact inputs ---
block("INPUTS (dry contact)", 15, 211, 205, 281)
pos("J6", 180, 250)  # pins 1..4 from top to bottom: GND, INPUT1, INPUT2, GND


def input_row(n, terminal_pin, offset, y_row, r_pu, r_s, c):
    """Terminal -> down/up to the row -> pull-up (up) and 100 nF (down) at the terminal node -> 1k in series -> GPIO."""
    xp, yp = P("J6", terminal_pin)
    xv = g(xp - offset)
    xa = g(xv - 7.62)
    pos(r_pu, xa, y_row - 3.81, fields="right")
    pos(r_s, xa - 12.7, y_row, 270, fields="top")
    xc = g(xa + 3.81)
    pos(c, xc, y_row + 3.81, fields="left")
    wire((xp, yp), (xv, yp), (xv, y_row), P(r_s, 1), pins_={("J6", str(terminal_pin)), (r_s, "1")})
    wire(P(r_pu, 2), (xa, y_row), pins_={(r_pu, "2")})
    x_lbl = g(P(r_s, 2)[0] - 10.16)
    wire(P(r_s, 2), (x_lbl, y_row), pins_={(r_s, "2")})
    wire(P(c, 1), (xc, y_row), pins_={(c, "1")})
    EXTRA_LABELS.append((f"INPUT{n}", (x_lbl, y_row), 180))


input_row(1, 2, 10.16, g(236), "R14", "R15", "C7")
input_row(2, 3, 15.24, g(263), "R16", "R17", "C8")

# --- DS18B20 ---
block("DS18B20 SENSOR (3-way Molex KK)", 210, 15, 405, 75)
pos("J3", 300, 44, 180)
pos("R7", 275, 37, fields="right")
side_power("J3", 3, "+3V3")
side_power("J3", 1, "GND")
x_dq = g(P("R7", 2)[0] - 12.7)
wire(P("J3", 2), (P("R7", 2)[0], P("J3", 2)[1]), (x_dq, P("J3", 2)[1]), pins_={("J3", "2")})
wire(P("R7", 2), (P("R7", 2)[0], P("J3", 2)[1]), pins_={("R7", "2")})
EXTRA_LABELS.append(("DQ", (x_dq, P("J3", 2)[1]), 180))


# --- relays ---
def relay_block(n, ox, oy, k, q, d, led, rb, rpd, rled, j, jp=None):
    block(f"RELAY {n}", ox, oy, ox + 95, oy + 80)
    pos(k, ox + 60, oy + 35, fields="right5", mirror=True)  # upside down: +5V coil pin (pin 2) on top
    pos(d, ox + 45, oy + 35, 270, fields="left")
    pos(rled, ox + 22, oy + 31, fields="right")
    pos(led, ox + 22, oy + 40, 90, fields="right")
    pos(q, ox + 52.38, oy + 56)
    pos(rb, ox + 30, oy + 56, 90, fields="top")
    pos(rpd, ox + 42, oy + 63, fields="right")
    pos(j, ox + 87, oy + 63)
    y_coil = g(oy + 48)
    # coil node: LED.K, D.A, K.5 (coil) and Q.C
    wire(P(rled, 2), P(led, 2), pins_={(rled, "2"), (led, "2")})
    wire(P(led, 1), (P(led, 1)[0], y_coil), (P(k, 5)[0], y_coil), pins_={(led, "1")})
    wire(P(d, 2), (P(d, 2)[0], y_coil), pins_={(d, "2")})
    wire(P(k, 5), (P(k, 5)[0], y_coil), P(q, 3), pins_={(k, "5"), (q, "3")})
    # base
    yb = P(q, 1)[1]
    wire(P(rb, 2), P(q, 1), pins_={(rb, "2"), (q, "1")})
    wire(P(rpd, 1), (P(rpd, 1)[0], yb), pins_={(rpd, "1")})
    if jp:  # +5V -> +5V_K2 (a wire over the relay 1 driver on the board)
        pos(jp, ox + 35, oy + 12, fields="top")
        side_power(jp, 1, "+5V", sideways=2.54)


relay_block(1, 210, 80, "K1", "Q1", "D2", "D3", "R8", "R9", "R10", "J4")
relay_block(2, 310, 80, "K2", "Q2", "D4", "D5", "R11", "R12", "R13", "J5", jp="JP2")

# --- notes ---
block("NOTES", 210, 165, 405, 225)
TEXTS.append((
    "• GPIO5 (D1) = DS18B20 · GPIO13 (D7) = RELAY 1 · GPIO12 (D6) = RELAY 2: the pins used by the firmware in firmware/.\n"
    "• The relays switch on with the GPIO HIGH (NPN transistor): active-high relay outputs in the firmware.\n"
    "• J2: 3.3 V USB-serial adapter (adapter TX → RXD, adapter RX → TXD); the board stays powered from J1.\n"
    "• Flash mode: hold FLASH, press and release RESET, release FLASH.\n"
    "• J6: dry-contact switches between INPUTx and GND. Closed switch = GPIO LOW\n"
    "   (GPIO14 = D5 = INPUT1, GPIO16 = D0 = INPUT2, no interrupt); 10 kΩ pull-up and 1 kΩ + 100 nF filter.\n"
    "• J4/J5 (NO/COM/NC) switch 127/220 V mains: keep wide clearance on the board.\n"
    "• DS18B20: GND / DQ / VDD in the sensor's pin order; powered from 3.3 V.",
    213, 173, 1.5, False))

# ---------------- building the file ----------------
items = []
used = {}
power_count = [0]


def property_(name, value, x, y, hidden=False, justify=None, size=1.27, angle=0):
    ef = ["effects", ["font", ["size", size, size]]]
    if justify:
        ef.append(["justify", *justify])
    if hidden:
        ef.append(["hide", "yes"])
    return ["property", Q(name), Q(value), ["at", x, y, angle], ef]


def instance(lib, name, ref, value, fp, desc, X, Y, rot, fields):
    s = sym(lib, name)
    used[(lib, name)] = s
    mirrored = ref in MIRRORED
    pts = [transform(px, py, X, Y, rot, mirrored) for px, py, _ in pins(s).values()]
    xs, ys = [p[0] for p in pts], [p[1] for p in pts]
    pr = props(s)
    hidden_ref = ref.startswith("#")
    # KiCad applies the justification in the symbol's frame; with the symbol rotated it flips.
    # So the fields are always centred, with the offset computed from the text width.
    def half(txt):
        return len(txt) * CHAR_WIDTH / 2

    if fields in ("right", "right5"):
        x, yc = max(xs) + (5.08 if fields == "right5" else 2.54), (min(ys) + max(ys)) / 2
        pref, pval = (x + half(ref), yc - 1.27, None), (x + half(value), yc + 1.27, None)
    elif fields == "left":
        x, yc = min(xs) - 2.54, (min(ys) + max(ys)) / 2
        pref, pval = (x - half(ref), yc - 1.27, None), (x - half(value), yc + 1.27, None)
    elif fields == "top":
        xc = (min(xs) + max(xs)) / 2
        pref, pval = (xc, min(ys) - 4.45, None), (xc, min(ys) - 2.54, None)
    elif fields == "power":
        (px, py, pang), = pins(s).values()
        dx, dy = direction((pang + rot) % 360)  # the text goes beyond the drawing, towards the body
        if dx:
            pval = (X + dx * (3.3 + half(value)), Y, None)
        else:
            pval = (X, Y + dy * (3.81 if dy < 0 else 4.45), None)
        pref = (X, Y, None)
    else:
        def lp(k):
            x, y, _, j = pr[k]
            return (*transform(x, y, X, Y, rot, mirrored), j if rot == 0 and not mirrored else None)
        pref, pval = lp("Reference"), lp("Value")
    field_angle = rot if rot in (90, 270) else 0  # 180 would leave the text upside down
    node = ["symbol", ["lib_id", Q(f"{lib}:{name}")], ["at", X, Y, rot], *([["mirror", "x"]] if mirrored else []),
            ["unit", 1],
            ["exclude_from_sim", "no"], ["in_bom", "no" if hidden_ref else "yes"],
            ["on_board", "no" if hidden_ref else "yes"], ["dnp", "no"],
            ["uuid", Q(uid(f"{UUID_SEED}:simbolo:{ref}"))],
            # the field angle is relative to the symbol: rotating along keeps the text horizontal
            property_("Reference", ref, pref[0], pref[1], hidden_ref, pref[2], angle=field_angle),
            property_("Value", value, pval[0], pval[1], False, pval[2], angle=field_angle),
            property_("Footprint", fp or "", X, Y, True),
            property_("Datasheet", "~", X, Y, True),
            property_("Description", desc or "", X, Y, True)]
    for n in pins(s):
        node.append(["pin", Q(n), ["uuid", Q(uid())]])
    node.append(["instances", ["project", Q(PROJECT),
                               ["path", Q("/" + ROOT), ["reference", Q(ref)], ["unit", 1]]]])
    items.append(node)


def label(name, x, y, angle):
    just = "left" if angle in (0, 90) else "right"
    items.append(["label", Q(name), ["at", x, y, angle], ["fields_autoplaced", "yes"],
                  ["effects", ["font", ["size", 1.27, 1.27]], ["justify", just, "bottom"]],
                  ["uuid", Q(uid())]])


def power(net, x, y, exit_angle):
    power_count[0] += 1
    name = POWER_NETS[net]
    rot = (exit_angle - (270 if name == "GND" else 90)) % 360
    instance("power", name, f"#PWR{power_count[0]:02d}", name, "", "", x, y, rot, "power")


def wire_item(a, b):
    items.append(["wire", ["pts", ["xy", a[0], a[1]], ["xy", b[0], b[1]]],
                  ["stroke", ["width", 0], ["type", "default"]], ["uuid", Q(uid())]])


pin_points = []
for ref, (X, Y, rot, fields) in POS.items():
    p = parts[ref]
    lib, name = lib_of(ref)
    instance(lib, name, ref, str(p.value), p.footprint, p.description, X, Y, rot, fields)
    skidl_pins = {str(pin.num): pin for pin in p.pins}
    for n, (px, py, pang) in pins(sym(lib, name)).items():
        x, y = transform(px, py, X, Y, rot, ref in MIRRORED)
        pin_points.append((x, y))
        if (ref, n) in HAND_WIRED:
            continue
        net = skidl_pins[n].net
        if net is None or type(net).__name__ == "NCNet":
            items.append(["no_connect", ["at", x, y], ["uuid", Q(uid())]])
            continue
        exit_angle = (pin_angle(ref, pang) + 180) % 360
        dx, dy = direction(exit_angle)
        L = STUB_LENGTH.get((ref, n), 2.54)
        end = (round(x + dx * L, 3), round(y + dy * L, 3))
        WIRES.append(((x, y), end))
        if net.name in POWER_NETS:
            power(net.name, end[0], end[1], exit_angle)
        else:
            label(net.name, end[0], end[1], exit_angle)

for net, (x, y), exit_angle in EXTRA_POWERS:
    power(net, x, y, exit_angle)

for name, (x, y), angle in EXTRA_LABELS:
    label(name, x, y, angle)

for a, b in WIRES:
    wire_item(a, b)


# junctions: a point with 3+ connections (wire ends, pins, a wire passing through)
def inside(pt, a, b):
    (x, y), (x1, y1), (x2, y2) = pt, a, b
    if x1 == x2 == x:
        return min(y1, y2) < y < max(y1, y2)
    if y1 == y2 == y:
        return min(x1, x2) < x < max(x1, x2)
    return False


ends = {pt for w in WIRES for pt in w}
for pt in ends:
    degree = sum(pt in w for w in WIRES) + 2 * sum(inside(pt, *w) for w in WIRES) + (pt in pin_points)
    if degree >= 3:
        items.append(["junction", ["at", pt[0], pt[1]], ["diameter", 0], ["color", 0, 0, 0, 0],
                      ["uuid", Q(uid())]])

for title, x1, y1, x2, y2 in BLOCKS:
    items.append(["rectangle", ["start", x1, y1], ["end", x2, y2],
                  ["stroke", ["width", 0.254], ["type", "dash"]], ["fill", ["type", "none"]],
                  ["uuid", Q(uid())]])
    TEXTS.append((title, x1 + 2, y1 + 5, 2.0, True))

for text, x, y, size, bold in TEXTS:
    font = ["font", ["size", size, size]] + ([["bold", "yes"]] if bold else [])
    items.append(["text", Q(text.replace("\n", "\\n")), ["exclude_from_sim", "no"], ["at", x, y, 0],
                  ["effects", font, ["justify", "left", "top" if "\n" in text else "bottom"]],
                  ["uuid", Q(uid())]])

lib_symbols = ["lib_symbols"]
for (lib, name), s in sorted(used.items()):
    s = [*s]
    s[1] = Q(f"{lib}:{name}")
    lib_symbols.append(s)

doc = ["kicad_sch", ["version", "20250610"], ["generator", Q("eeschema")], ["generator_version", Q("10.0")],
       ["uuid", Q(ROOT)], ["paper", Q("A3")],
       ["title_block", ["title", Q("HeatLatch — ESP-12F + DS18B20 + 2 relays + 2 inputs")],
        ["date", Q(datetime.date.today().isoformat())], ["rev", Q("A")], ["company", Q("ThingFace")],
        ["comment", 1, Q("Generated by generate_schematic.py from circuit.py (SKiDL)")]],
       lib_symbols, *items,
       ["sheet_instances", ["path", Q("/"), ["page", Q("1")]]],
       ["embedded_fonts", "no"]]

with open(OUTPUT, "w", encoding="utf-8", newline="\n") as f:
    f.write(dump(doc) + "\n")
print("written:", OUTPUT, "|", len(POS), "components,", power_count[0], "power symbols")
missing = set(parts) - set(POS)
if missing:
    print("NO POSITION:", sorted(missing))
