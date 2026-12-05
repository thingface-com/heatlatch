# Writes ../deliverables/fabrication/ from heatlatch.kicad_pcb: laser files (laser/), drill file, assembly drawings
# and sheets to print (assembly/), Gerbers (gerbers/), BOM, 3D model and the 3D view of both sides; and the schematic
# PDF in ../deliverables/schematic/.
# Usage: python generate_fabrication.py
#        python generate_fabrication.py --images-only BOARD.kicad_pcb FOLDER   (only the images, from another
#                                                                                board, without deleting anything)
import os
import re
import shutil
import subprocess
import sys
import tempfile

import kicad_env

HERE = os.path.dirname(os.path.abspath(__file__))
PCB = os.path.join(HERE, "heatlatch.kicad_pcb")
SCH = os.path.join(HERE, "heatlatch.kicad_sch")
DELIVERABLES = os.path.normpath(os.path.join(HERE, "..", "deliverables"))
FAB = os.path.join(DELIVERABLES, "fabrication")


def kicad_cli(*args):
    r = subprocess.run([kicad_env.kicad_cli(), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode != 0:
        raise SystemExit(f"kicad-cli failed: {' '.join(args)}\n{r.stdout}\n{r.stderr}")


def magick(*args):
    r = subprocess.run([kicad_env.magick(), *args], capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode != 0:
        raise SystemExit(f"magick failed: {' '.join(args)}\n{r.stdout}\n{r.stderr}")


def images(pcb, dest):
    """Assembly sheets for a black-and-white printer (white background, black lines, outlined pads, each side as a
    high-resolution image to print fitted to the page) and the 3D view of both sides, side by side."""
    tmp = tempfile.mkdtemp()
    os.makedirs(os.path.join(dest, "assembly"), exist_ok=True)
    sheets = (("assembly_bottom_print.png", "B.Fab,B.SilkS,Edge.Cuts", True,
               "BOTTOM (copper side, SMD) - seen from below"),
              ("assembly_top_print.png", "F.Fab,F.SilkS,Edge.Cuts", False,
               "TOP (through-hole parts and wire jumpers)"))
    for name, layers, mirror, title in sheets:
        svg_ = os.path.join(tmp, name + ".svg")
        kicad_cli("pcb", "export", "svg", "--mode-single", "--fit-page-to-board", "--exclude-drawing-sheet",
                  "--black-and-white", "--sp", *(["--mirror"] if mirror else []), "-l", layers, "-o", svg_, pcb)
        # the point size applies at 1000 DPI (8 pt ~ 110 px high)
        magick("-density", "1000", svg_, "-background", "white", "-flatten", "-bordercolor", "white", "-border", "60",
               "-gravity", "north", "-splice", "0x220", "-font", "Arial", "-pointsize", "8", "-annotate", "+0+50",
               title, "-colorspace", "Gray", "+repage", os.path.join(dest, "assembly", name))
    sides = []
    for side in ("top", "bottom"):
        png = os.path.join(tmp, side + ".png")
        kicad_cli("pcb", "render", "--side", side, "--quality", "high", "--width", "1800", "--height", "1600",
                  "--floor", "-o", png, pcb)
        sides.append(png)
    magick("(", sides[0], "-gravity", "north", "-splice", "0x90", "-pointsize", "56", "-annotate", "+0+15",
           "TOP (components)", ")", "(", sides[1], "-gravity", "north", "-splice", "0x90", "-pointsize", "56",
           "-annotate", "+0+15", "BOTTOM (copper)", ")", "+append", "+repage", os.path.join(dest, "view_3d_top_bottom.png"))
    shutil.rmtree(tmp, ignore_errors=True)


if len(sys.argv) == 4 and sys.argv[1] == "--images-only":
    images(os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3]))
    print("images written to", os.path.abspath(sys.argv[3]))
    raise SystemExit(0)

shutil.rmtree(FAB, ignore_errors=True)
for sub in ("gerbers", "laser", "assembly"):
    os.makedirs(os.path.join(FAB, sub))
f = lambda *names: os.path.join(FAB, *names)

svg = ["pcb", "export", "svg", "--mode-single", "--fit-page-to-board", "--exclude-drawing-sheet", "--scale", "1",
       "--black-and-white", "--mirror"]
# laser (LightBurn): copper and mask as one filled black shape = where it burns, mirrored (generate_laser.py, on
# KiCad's Python: it needs pcbnew to merge and subtract the polygons)
r = subprocess.run([kicad_env.kicad_python(), os.path.join(HERE, "generate_laser.py"), f("laser")], capture_output=True,
                   text=True, encoding="utf-8", errors="replace")
if r.returncode != 0:
    raise SystemExit(f"generate_laser.py failed:\n{r.stdout}\n{r.stderr}")
print(r.stdout.strip())
kicad_cli(*svg, "-l", "Edge.Cuts", "-o", f("laser", "outline_mirrored.svg"), PCB)
kicad_cli("pcb", "export", "drill", "--format", "excellon", "--excellon-units", "mm", "--generate-map", "--map-format",
          "pdf", "-o", FAB + os.sep, PCB)
kicad_cli("pcb", "export", "pdf", "--mode-single", "-l", "F.Fab,F.SilkS,Edge.Cuts", "-o", f("assembly", "assembly_top.pdf"), PCB)
# on the bottom, the silkscreen labels carry reference and value (labels.py); outlined pads, without the solid
# copper on top
kicad_cli("pcb", "export", "pdf", "--mode-single", "-l", "B.Fab,B.SilkS,Edge.Cuts", "--mirror", "--sp", "-o",
          f("assembly", "assembly_bottom_mirrored.pdf"), PCB)
kicad_cli("pcb", "export", "gerbers", "-o", os.path.join(FAB, "gerbers") + os.sep, PCB)
kicad_cli("sch", "export", "bom", "-o", f("bom.csv"), SCH)
kicad_cli("pcb", "export", "step", "--subst-models", "-f", "-o", f("heatlatch_3d.step"), PCB)
images(PCB, FAB)
os.makedirs(os.path.join(DELIVERABLES, "schematic"), exist_ok=True)
kicad_cli("sch", "export", "pdf", "-o", os.path.join(DELIVERABLES, "schematic", "heatlatch.pdf"), SCH)

# drill summary
drl = open(f("heatlatch.drl"), encoding="utf-8").read()
bits = dict(re.findall(r"^T(\d+)C([\d.]+)", drl, re.M))
count, current = {}, None
for line in drl.splitlines():
    m = re.match(r"^T(\d+)$", line)
    if m:
        current = m.group(1)
    elif current and line.startswith("X"):
        count[current] = count.get(current, 0) + 1
print("holes:", ", ".join(f"{bits[k]} mm x {count.get(k, 0)}" for k in sorted(bits, key=lambda k: float(bits[k]))))
print("files:", ", ".join(sorted(os.path.relpath(os.path.join(d, n), FAB).replace(os.sep, "/")
                                for d, _, names in os.walk(FAB) for n in names)))
