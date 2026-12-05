# Bambu Studio project with the enclosure parts on a single plate: heatlatch_enclosure.3mf.
# Usage: python generate_enclosure.py && python bambu_project.py   (needs Bambu Studio installed)
#
# Bambu Studio itself assembles the 3MF, from the command line (--load-assemble-list): each text goes in as a PART
# of its object (base or lid) on filament 2; everything else on filament 1.
# A2L printer with a 0.4 nozzle, 0.20mm Standard process, Bambu PETG HF on both filaments and a Textured PEI
# plate. The command line does not resolve the "inherits" of the filament profiles (without it, it falls back to
# generic PLA), so the profile is flattened into a temporary file.
#
# Bambu Studio is looked up in BAMBU_STUDIO (the executable), then on PATH, then in the default Windows folder.
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

import numpy as np
import trimesh

HERE = os.path.dirname(os.path.abspath(__file__))
# where the printable files go: ../deliverables/enclosure (the STL files are read from there too)
OUT = os.path.normpath(os.path.join(HERE, "..", "deliverables", "enclosure"))
BAMBU = (os.environ.get("BAMBU_STUDIO") or shutil.which("bambu-studio")
         or r"C:\Program Files\Bambu Studio\bambu-studio.exe")
PROFILES = os.environ.get("BAMBU_PROFILES") or os.path.join(os.path.dirname(BAMBU), "resources", "profiles", "BBL")
MACHINE, PROCESS, FILAMENT = "Bambu Lab A2L 0.4 nozzle", "0.20mm Standard @BBL A2L", "Bambu PETG HF @BBL A2L"
PLATE = "Textured PEI Plate"
COLOURS = ["#4D4D4D", "#FFFFFF"]   # only the on-screen colour; when printing, the chosen AMS slot decides
OUTPUT = "heatlatch_enclosure.3mf"

# (parts: (STL, filament)), corner on the plate (the A2L bed is 330 x 320)
GROUPS = [
    ([("enclosure_base.stl", 1), ("enclosure_base_text.stl", 2)], (20, 20)),
    ([("enclosure_lid.stl", 1), ("enclosure_lid_text.stl", 2)], (150, 20)),
    ([("enclosure_button_pins.stl", 1)], (20, 140)),
]


def profile(kind, name):
    d = json.load(open(os.path.join(PROFILES, kind, name + ".json"), encoding="utf-8"))
    if d.get("inherits"):
        base = profile(kind, d["inherits"])
        base.update(d)
        d = base
    return d


def main():
    if not os.path.exists(BAMBU):
        sys.exit("Bambu Studio not found: set BAMBU_STUDIO to the bambu-studio executable")
    tmp = tempfile.mkdtemp(prefix="enclosure_bambu_")
    fil = profile("filament", FILAMENT)
    fil.pop("inherits", None)
    fil["name"] = FILAMENT
    filament_path = os.path.join(tmp, "filament.json")
    json.dump(fil, open(filament_path, "w", encoding="utf-8"), indent=1)

    objects = []
    for idx, (parts, (x, y)) in enumerate(GROUPS, 1):
        lo = np.min([trimesh.load(os.path.join(OUT, stl)).bounds[0] for stl, _ in parts], axis=0)
        for stl, f in parts:   # the same offset for all the parts of an object: the text stays in its recess
            objects.append({"path": os.path.join(OUT, stl).replace("\\", "/"), "count": 1, "filaments": [f],
                            "assemble_index": [idx], "pos_x": [x - lo[0]], "pos_y": [y - lo[1]], "pos_z": [-lo[2]]})
    assemble_list = os.path.join(tmp, "assembly.json")
    json.dump({"plates": [{"plate_name": "enclosure", "need_arrange": False, "objects": objects}]},
              open(assemble_list, "w"))

    raw = "raw.3mf"
    cmd = [BAMBU, "--load-settings", f"{PROFILES}/machine/{MACHINE}.json;{PROFILES}/process/{PROCESS}.json",
           "--load-filaments", f"{filament_path};{filament_path}", "--load-assemble-list", assemble_list,
           "--outputdir", tmp, "--export-3mf", raw]
    r = subprocess.run(cmd, capture_output=True)
    res = json.load(open(os.path.join(tmp, "result.json")))
    if r.returncode != 0 or res.get("return_code") != 0:
        sys.exit(f"Bambu Studio failed (rc {r.returncode}): {res.get('error_string')}")

    # project tweaks: plate, colours and the map of the two filaments (the command line leaves only one)
    z = zipfile.ZipFile(os.path.join(tmp, raw))
    cfg = json.loads(z.read("Metadata/project_settings.config"))
    if cfg["filament_settings_id"] != [FILAMENT, FILAMENT] or cfg["filament_type"] != ["PETG", "PETG"]:
        sys.exit(f"wrong filaments in the project: {cfg['filament_settings_id']} {cfg['filament_type']}")
    cfg["curr_bed_type"] = PLATE
    cfg["filament_colour"] = COLOURS
    cfg["filament_map"] = ["1", "1"]
    # what the README asks for the enclosure: 3 walls and 25 % infill (Standard comes with 2 and 20 %)
    cfg["wall_loops"], cfg["sparse_infill_density"] = "3", "25%"
    diff = cfg.get("different_settings_to_system")
    if isinstance(diff, list) and diff:
        diff[0] = ";".join(x for x in (diff[0], "sparse_infill_density;wall_loops") if x)
    model = z.read("Metadata/model_settings.config").decode()
    extruders = model.count('<metadata key="extruder" value="2"/>')
    if extruders != 2:
        sys.exit(f"expected 2 parts on filament 2 (the two texts), found {extruders}")
    # readable names in the object list: "assemble_N" becomes the part name, and the part loses its path
    for idx, (parts, _) in enumerate(GROUPS, 1):
        model = model.replace(f'value="assemble_{idx}"', f'value="{parts[0][0][:-4]}"')
        for stl, _ in parts:
            full = os.path.join(OUT, stl).replace("\\", "/")[:-4] + "_1"
            model = model.replace(f'value="{full}"', f'value="{stl[:-4]}"')
    dest = os.path.join(OUT, OUTPUT)
    with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as o:
        for name in z.namelist():
            data = z.read(name)
            if name == "Metadata/project_settings.config":
                data = json.dumps(cfg, indent=4)
            elif name == "Metadata/model_settings.config":
                data = model
            o.writestr(name, data)
    print(f"{OUTPUT}: {MACHINE}, {PROCESS}, 2 x {FILAMENT}, {PLATE}; "
          f"{len(GROUPS)} objects, {extruders} parts on filament 2; {os.path.getsize(dest) / 1024:.0f} KB")


if __name__ == "__main__":
    main()
