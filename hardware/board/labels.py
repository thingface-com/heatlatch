# Places the labels (references on the silkscreen) without colliding with each other or with pads, part bodies,
# holes, jumper wires and the board edge. Tracks and the plane do not count: silkscreen may run over masked copper.
# On the bottom side (SMD, assembled from the copper side) the label also carries the value ("R4 10k", or on two
# lines), so the board can be assembled from the bottom view; if that fits nowhere, only the reference is kept.
# Usage: labels.arrange(board), called at the end of build_board.py.
import math
import random

import pcbnew

mm = pcbnew.FromMM
SIZE = 1.0             # mm, default text height
SIZE_MIN = 0.8         # if it fits nowhere, try a smaller text
VALUE_SIZE = 0.9       # label with the value (bottom side): slightly smaller, to fit near the part
VALUE_SIZE_MIN = 0.7
VALUE_SIZE_LAST = 0.6  # only where nothing bigger fitted
OWNER_MARGIN = 0.3     # mm: the label edge stays at least this much closer to its own part than to a neighbour
GAP = 0.25             # mm between the label and any obstacle
ROUNDS = 16            # ordering attempts (~5 s each)
PENALTY_AMBIGUOUS, PENALTY_NO_VALUE, PENALTY_UNPLACED = 8, 25, 40  # equivalent mm in the cost of a round
EDGE = 0.5             # mm to the board edge


def _silk_layer(fp):
    return pcbnew.B_SilkS if fp.IsFlipped() else pcbnew.F_SilkS


def _obstacles(board, layer):
    """Shapes the label of this layer (F/B.SilkS) must not touch."""
    cu, crt = (pcbnew.B_Cu, pcbnew.B_CrtYd) if layer == pcbnew.B_SilkS else (pcbnew.F_Cu, pcbnew.F_CrtYd)
    obs = []
    for f in board.GetFootprints():
        for pd in f.Pads():
            if pd.IsOnLayer(cu) or pd.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH):
                obs.append(pd.GetEffectiveShape(cu))
        cy = f.GetCourtyard(crt)
        if cy.OutlineCount():
            obs.append(pcbnew.SHAPE_POLY_SET(cy))  # a copy: SWIG returns a live reference to the footprint cache
        for g in f.GraphicalItems():  # jumper wires, screw outlines etc. on the same silkscreen
            if g.GetLayer() == layer and g.Type() == pcbnew.PCB_SHAPE_T:
                obs.append(g.GetEffectiveShape())
    return [(o, o.BBox()) for o in obs]  # the box filters quickly before the exact test


def _box(txt):
    return txt.GetBoundingBox()


def _is_free(txt, obs, taken, edge_bb):
    bb = _box(txt)
    if (bb.GetLeft() < edge_bb.GetLeft() + mm(EDGE) or bb.GetRight() > edge_bb.GetRight() - mm(EDGE)
            or bb.GetTop() < edge_bb.GetTop() + mm(EDGE) or bb.GetBottom() > edge_bb.GetBottom() - mm(EDGE)):
        return False
    m = mm(GAP)
    rect = pcbnew.SHAPE_RECT(pcbnew.VECTOR2I(bb.GetLeft(), bb.GetTop()), bb.GetWidth(), bb.GetHeight())
    for o, ob in obs:
        if (bb.GetRight() + m < ob.GetLeft() or bb.GetLeft() - m > ob.GetRight()
                or bb.GetBottom() + m < ob.GetTop() or bb.GetTop() - m > ob.GetBottom()):
            continue
        if o.Collide(rect, m):
            return False
        if isinstance(o, pcbnew.SHAPE_POLY_SET) and o.Contains(bb.GetCenter()):  # the whole text inside the body
            return False
    for o in taken:
        if not (bb.GetRight() + m < o.GetLeft() or bb.GetLeft() - m > o.GetRight()
                or bb.GetBottom() + m < o.GetTop() or bb.GetTop() - m > o.GetBottom()):
            return False
    return True


_CACHE = {}


def _candidates(fp, crt):
    """Candidate centres (mm) and angles, from the nearest to the farthest from the part (computed once)."""
    key = ("cand", fp.GetReference())
    if key not in _CACHE:
        _CACHE[key] = _compute_candidates(fp, crt)
    return _CACHE[key]


def _compute_candidates(fp, crt):
    cy = fp.GetCourtyard(crt)
    bb = cy.BBox() if cy.OutlineCount() else fp.GetBoundingBox(False)
    x1, y1, x2, y2 = (pcbnew.ToMM(bb.GetLeft()), pcbnew.ToMM(bb.GetTop()),
                      pcbnew.ToMM(bb.GetRight()), pcbnew.ToMM(bb.GetBottom()))
    cx, cy_ = (x1 + x2) / 2, (y1 + y2) / 2
    res = []
    for d in [0.1 * k for k in range(0, 40)]:  # distance from the courtyard edge
        for ang in (0, 90):
            # the approximate half width/height of the text are adjusted later from the real box
            for (px, py, side) in ((cx, y1 - d, "top"), (cx, y2 + d, "bottom"), (x1 - d, cy_, "left"), (x2 + d, cy_, "right")):
                for shift in (0, -0.5, 0.5, -1, 1, -1.5, 1.5, -2, 2, -3, 3):
                    if side in ("top", "bottom"):
                        res.append((d + abs(shift) * 0.5, px + shift, py, ang, side))
                    else:
                        res.append((d + abs(shift) * 0.5, px, py + shift, ang, side))
    res.sort(key=lambda r: r[0])
    return res


def _snap(txt, px, py, side):
    """Puts the text with its edge (not its centre) against the point, on the requested side."""
    txt.SetPosition(pcbnew.VECTOR2I(mm(px), mm(py)))
    bb = _box(txt)
    w, h = bb.GetWidth(), bb.GetHeight()
    p = txt.GetPosition()
    dx = dy = 0
    c = bb.GetCenter()
    if side == "top":
        dy = mm(py) - (c.y + h // 2)
    elif side == "bottom":
        dy = mm(py) - (c.y - h // 2)
    elif side == "left":
        dx = mm(px) - (c.x + w // 2)
    else:
        dx = mm(px) - (c.x - w // 2)
    dx += mm(px) - c.x if side in ("top", "bottom") else 0
    dy += mm(py) - c.y if side in ("left", "right") else 0
    txt.SetPosition(pcbnew.VECTOR2I(p.x + dx, p.y + dy))


def _value_text(f):
    """Label text with reference and value (a child of the footprint, on the bottom silkscreen). Reuses the one from
    a previous round, if there is one."""
    ref = f.GetReference()
    for g in f.GraphicalItems():
        if g.Type() == pcbnew.PCB_TEXT_T and g.GetLayer() == pcbnew.B_SilkS and g.GetText().split()[0] == ref:
            return g
    txt = pcbnew.PCB_TEXT(f)
    txt.SetLayer(pcbnew.B_SilkS)
    txt.SetMirrored(True)
    txt.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER)
    txt.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
    txt.SetText(ref)
    f.Add(txt)
    return txt


def _point_to_box(c, bb):
    """Distance (internal units) from point c to box bb (0 if it is inside)."""
    dx = max(bb.GetLeft() - c.x, 0, c.x - bb.GetRight())
    dy = max(bb.GetTop() - c.y, 0, c.y - bb.GetBottom())
    return math.hypot(dx, dy)


def _box_to_box(a, b):
    """Distance (internal units) between the edges of two boxes (0 if they touch or overlap)."""
    dx = max(b.GetLeft() - a.GetRight(), 0, a.GetLeft() - b.GetRight())
    dy = max(b.GetTop() - a.GetBottom(), 0, a.GetTop() - b.GetBottom())
    return math.hypot(dx, dy)


def _body_box(f, crt):
    key = ("body", f.GetReference())
    if key not in _CACHE:
        cy = f.GetCourtyard(crt)
        bb = cy.BBox() if cy.OutlineCount() else f.GetBoundingBox(False)
        _CACHE[key] = pcbnew.BOX2I(bb.GetPosition(), bb.GetSize())
    return _CACHE[key]


def _belongs_to_own(f, txt, neighbours, crt):
    """The label edge is closer to its own part than to any other on the same side, with a margin (no doubt about
    whose label it is)."""
    t_ = _box(txt)
    own = _box_to_box(t_, _body_box(f, crt))
    return all(own + mm(OWNER_MARGIN) <= _box_to_box(t_, _body_box(o, crt))
               for o in neighbours if o.GetReference() != f.GetReference())


def _hide_fab(f):
    """The Fab texts would only overlap the silkscreen labels: the fields (value etc.) are hidden and the Fab
    reference (the "${REFERENCE}" text, which KiCad does not let you hide) goes to the centre of the body, where it
    touches nothing. This applies to both sides (the assembly sheets use Fab for the outline and the pads)."""
    fab, crt = (pcbnew.B_Fab, pcbnew.B_CrtYd) if f.IsFlipped() else (pcbnew.F_Fab, pcbnew.F_CrtYd)
    for c in f.GetFields():
        if c.GetLayer() == fab:
            c.SetVisible(False)
    for g in f.GraphicalItems():
        if g.Type() == pcbnew.PCB_TEXT_T and g.GetLayer() == fab:
            g.SetPosition(_body_box(f, crt).GetCenter())


def _place(f, txt, options, crt, obs, taken, edge_bb, neighbours):
    """Tries each (text, size) at the candidate positions, from the nearest to the farthest. Returns the level at
    which it found a spot (1 to 3: near and unambiguous; 4: any free spot) or 0 if it found none."""
    for level, (limit, unambiguous) in enumerate(((1.2, True), (2.5, True), (4.0, True), (4.0, False)), start=1):
        for text, size in options:
            txt.SetText(text)
            txt.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size)))
            txt.SetTextThickness(mm(size * 0.15))
            for d, px, py, ang, side in _candidates(f, crt):
                if d > limit:
                    break
                txt.SetTextAngleDegrees(ang)
                _snap(txt, px, py, side)
                if _is_free(txt, obs, taken, edge_bb) and (not unambiguous or _belongs_to_own(f, txt, neighbours, crt)):
                    return level
    return 0


def _one_round(board, fps, obs, neighbours, edge_bb):
    """Places every label in the given order. Returns (cost, poor, unplaced): poor = refs whose label is ambiguous,
    has no value or has no spot; cost = sum of the distances (mm) from each label to its part, plus penalties."""
    taken = {pcbnew.F_SilkS: [], pcbnew.B_SilkS: []}
    poor, unplaced = [], []
    cost = 0.0

    def distance(f, txt, crt):
        return pcbnew.ToMM(int(_point_to_box(_box(txt).GetCenter(), _body_box(f, crt))))

    for f in fps:
        ref = f.Reference()
        layer = _silk_layer(f)
        crt = pcbnew.B_CrtYd if layer == pcbnew.B_SilkS else pcbnew.F_CrtYd
        if layer == pcbnew.B_SilkS:  # reference + value in a single text
            txt = _value_text(f)
            r, v = f.GetReference(), f.GetValue()
            options = [(text, size) for size in (VALUE_SIZE, VALUE_SIZE_MIN, VALUE_SIZE_LAST)
                       for text in (f"{r} {v}", f"{r}\n{v}")]
            level = _place(f, txt, options, crt, obs[layer], taken[layer], edge_bb, neighbours[layer])
            if level:
                ref.SetVisible(False)
                _hide_fab(f)
                taken[layer].append(_box(txt))
                cost += distance(f, txt, crt)
                if level == 4:
                    poor.append(r)
                    cost += PENALTY_AMBIGUOUS
                continue
            f.Remove(txt)  # it did not fit with the value: only the reference is kept
            ref.SetVisible(True)
            poor.append(r)
            unplaced.append(r + " (no value)")
            cost += PENALTY_NO_VALUE
        ref.SetLayer(layer)
        _hide_fab(f)
        level = _place(f, ref, [(f.GetReference(), SIZE), (f.GetReference(), SIZE_MIN)], crt, obs[layer],
                       taken[layer], edge_bb, neighbours[layer])
        if level:
            taken[layer].append(_box(ref))
            cost += distance(f, ref, crt)
            if level == 4:
                poor.append(f.GetReference())
                cost += PENALTY_AMBIGUOUS
        else:
            poor.append(f.GetReference())
            unplaced.append(f.GetReference())
            cost += PENALTY_UNPLACED
    return cost, poor, unplaced


def arrange(board):
    _CACHE.clear()
    edge_bb = board.GetBoardEdgesBoundingBox()
    fps = [f for f in board.GetFootprints() if f.GetLayer() == pcbnew.B_Cu or (f.Reference().IsVisible()
           and f.Reference().GetLayer() in (pcbnew.F_SilkS, pcbnew.B_SilkS))]
    # the tightest first: small parts (SMD) before the big ones
    fps.sort(key=lambda f: f.GetBoundingBox(False).GetArea())
    obs = {c: _obstacles(board, c) for c in (pcbnew.F_SilkS, pcbnew.B_SilkS)}
    neighbours = {c: [o for o in board.GetFootprints() if _silk_layer(o) == c] for c in (pcbnew.F_SilkS, pcbnew.B_SilkS)}
    # Rounds: whoever ended up poor (ambiguous, no value, no spot) moves to the front of the queue; after that,
    # shuffled orders of the poor ones and their neighbours (6 mm). The lowest-cost round is kept.
    rng = random.Random(1)
    best = None
    order = list(fps)
    for round_no in range(ROUNDS):
        cost, poor, unplaced = _one_round(board, order, obs, neighbours, edge_bb)
        if best is None or cost < best[0]:
            best = (cost, list(order), poor, unplaced)
        if not best[2] and round_no >= 2:
            break
        base = best[1]
        problem = set(best[2]) or set(poor)
        near = {o.GetReference() for o in base for p_ in base if p_.GetReference() in problem
                and _point_to_box(_body_box(o, pcbnew.B_CrtYd if o.IsFlipped() else pcbnew.F_CrtYd).GetCenter(),
                                  _body_box(p_, pcbnew.B_CrtYd if p_.IsFlipped() else pcbnew.F_CrtYd)) < mm(6)}
        front = [f for f in base if f.GetReference() in problem | near]
        if round_no == 0:
            front.sort(key=lambda f: f.GetReference() not in problem)
        else:
            rng.shuffle(front)
        order = front + [f for f in base if f.GetReference() not in problem | near]
    _one_round(board, best[1], obs, neighbours, edge_bb)
    return best[3] + [r + " (ambiguous)" for r in best[2] if not any(s.startswith(r) for s in best[3])]
