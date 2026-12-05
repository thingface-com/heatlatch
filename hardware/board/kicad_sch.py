# Reads the KiCad symbol libraries and writes .kicad_sch files (S-expressions), with no dependencies.
import copy
import math
import os
import uuid as _uuid

from kicad_env import symbol_dir


class Q(str):
    """A string that is written between quotes in the file (the content stays raw, with its original escapes)."""


def parse(text):
    i, n, stack = 0, len(text), [[]]
    while i < n:
        c = text[i]
        if c == "(":
            stack.append([]); i += 1
        elif c == ")":
            node = stack.pop(); stack[-1].append(node); i += 1
        elif c == '"':
            j = i + 1
            while text[j] != '"':
                j += 2 if text[j] == "\\" else 1
            stack[-1].append(Q(text[i + 1:j])); i = j + 1
        elif c.isspace():
            i += 1
        else:
            j = i
            while j < n and not text[j].isspace() and text[j] not in '()"':
                j += 1
            stack[-1].append(text[i:j]); i = j
    return stack[0][0]


def num(v):
    s = f"{v:.4f}".rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


def dump(node, indent=0):
    if not isinstance(node, list):
        if isinstance(node, Q):
            return f'"{node}"'
        if isinstance(node, float):
            return num(node)
        return str(node)
    if all(not isinstance(x, list) for x in node):
        return "(" + " ".join(dump(x) for x in node) + ")"
    pad = "\t" * (indent + 1)
    s = "("
    for x in node:
        if isinstance(x, list):
            s += "\n" + pad + dump(x, indent + 1)
        else:
            s += ("" if s == "(" else " ") + dump(x)
    return s + ")"


def find(node, tag):
    return [x for x in node if isinstance(x, list) and x and x[0] == tag]


_NS = _uuid.UUID("6f1d2c3e-7a4b-4c5d-9e8f-0a1b2c3d4e5f")


def uid(key=None):
    """Random UUID, or a fixed one when a key is given (the schematic/board link survives a regeneration)."""
    return str(_uuid.uuid5(_NS, key) if key else _uuid.uuid4())


# ---------- libraries ----------
_libs = {}


def _lib(name):
    if name not in _libs:
        with open(os.path.join(symbol_dir(), name + ".kicad_sym"), encoding="utf-8") as f:
            root = parse(f.read())
        _libs[name] = {x[1]: x for x in find(root, "symbol")}
    return _libs[name]


def flat_symbol(lib_name, name):
    """Library symbol with its 'extends' resolved (the way KiCad embeds it in the schematic)."""
    node = _lib(lib_name)[name]
    ext = find(node, "extends")
    if not ext:
        return copy.deepcopy(node)
    parent = flat_symbol(lib_name, ext[0][1])
    parent_name = str(parent[1])
    new = copy.deepcopy(parent)
    new[1] = Q(name)
    child_props = {str(p[1]): p for p in find(node, "property")}
    last_prop = 0
    for i, x in enumerate(new):
        if isinstance(x, list) and x[0] == "property":
            last_prop = i
            if str(x[1]) in child_props:
                new[i] = copy.deepcopy(child_props.pop(str(x[1])))
        elif isinstance(x, list) and x[0] == "symbol":
            x[1] = Q(name + str(x[1])[len(parent_name):])
    for j, p in enumerate(child_props.values()):
        new.insert(last_prop + 1 + j, copy.deepcopy(p))
    return new


def pins(sym):
    """number -> (x, y, angle) of the connection point, in symbol coordinates (y up)."""
    res = {}
    for u in find(sym, "symbol"):
        _, unit, style = str(u[1]).rsplit("_", 2)
        if int(style) > 1:
            continue
        for p in find(u, "pin"):
            at = find(p, "at")[0]
            res[str(find(p, "number")[0][1])] = (float(at[1]), float(at[2]), float(at[3]) if len(at) > 3 else 0.0)
    return res


def props(sym):
    """name -> (x, y, hidden, justify) of the symbol's properties."""
    res = {}
    for p in find(sym, "property"):
        at = find(p, "at")[0]
        ef = find(p, "effects")
        hidden, just = False, None
        if ef:
            hidden = any(h[1:] == ["yes"] or h[1:] == [] for h in find(ef[0], "hide")) or "hide" in ef[0]
            j = find(ef[0], "justify")
            just = j[0][1:] if j else None
        hidden = hidden or bool([h for h in find(p, "hide") if h[1:] in (["yes"], [])])
        res[str(p[1])] = (float(at[1]), float(at[2]), hidden, just)
    return res


def transform(px, py, X, Y, rot, mirror=False):
    """Symbol point -> sheet (y down), with the symbol at (X, Y) rotated 'rot' degrees (counter-clockwise).
    mirror: KiCad's (mirror x), upside down."""
    if mirror:
        py = -py
    r = math.radians(rot)
    rx = px * math.cos(r) - py * math.sin(r)
    ry = px * math.sin(r) + py * math.cos(r)
    return round(X + rx, 3), round(Y - ry, 3)


def direction(angle):
    """Unit vector on the sheet for a KiCad angle (0 = right, 90 = up)."""
    a = math.radians(angle)
    return round(math.cos(a)), round(-math.sin(a))
