# HeatLatch hardware

The board for the firmware in [`../firmware/`](../firmware/README.md): an ESP-12F (ESP8266), a DS18B20 on a 3-way
Molex KK, two 5 V relays (SRD-05VDC-SL-C) and two inputs for dry-contact switches, powered from 5 V on a screw
terminal. It is designed to be made at home, **single-sided**: paint on the copper face, a laser opening the paint
where the copper has to go, etching, and solder mask.

## What is where

| Folder | Contents |
|---|---|
| [`deliverables/`](deliverables/) | **everything you need to make one**, ready to use: no tool from the other folders is needed |
| [`deliverables/schematic/`](deliverables/schematic/) | the schematic as a PDF: [`heatlatch.pdf`](deliverables/schematic/heatlatch.pdf) |
| [`deliverables/fabrication/`](deliverables/fabrication/) | the board: `laser/` (the files for the laser), `assembly/` (where each part goes), `gerbers/`, the drill file, the bill of materials and the 3D model |
| [`deliverables/enclosure/`](deliverables/enclosure/) | the 3D-printed enclosure: the STL files, the Bambu Studio project and, in `views/`, pictures of it |
| [`board/`](board/) | the sources of the board: the KiCad 10 project (`heatlatch.kicad_pro`; the board is 70 × 88 mm, sized to fit a 75 × 90 mm copper-clad blank) and the scripts that generate it |
| [`enclosure/`](enclosure/) | the sources of the enclosure: the scripts that generate the STL files and the Bambu Studio project |
| [`firmware_pinout.md`](firmware_pinout.md) | the pins as the firmware sees them |

> **Mains voltage.** J4 and J5 switch 127/220 V. Build, wire and service this board only if you know how to work
> safely with mains, and never open the enclosure with the mains connected.

## Pins

| Function | GPIO | NodeMCU pin | Notes |
|---|---|---|---|
| DS18B20 (DQ) | 5 | D1 | 4.7 kΩ pull-up on the board |
| Relay 1 | 13 | D7 | "cool" in the firmware; on with the GPIO **high** (NPN driver) |
| Relay 2 | 12 | D6 | "heat" in the firmware; likewise |
| FLASH button | 0 | D3 | boot-mode pin; the firmware also uses it as its user button |
| Input 1 | 14 | D5 | dry contact: closed switch = **low** level |
| Input 2 | 16 | D0 | likewise; GPIO16 has no interrupt and no internal pull-up: poll it (the pull-up is on the board) |

Free on the board: GPIO4 and the ADC (no pad: only by soldering a wire to the module). The full list for the
firmware, with the boot pins and ready-made constants, is in [`firmware_pinout.md`](firmware_pinout.md).

Power: J1 → D6 (SS34 Schottky, protects against reversed 5 V; it drops ~0.4 V, leaving ~4.6 V for the regulator
and the relay coils) → C1 → AMS1117-3.3 (U1). The regulator output has C3, a 22 µF **tantalum**: the AMS1117 needs
an output capacitor with some ESR (ceramic only may make it oscillate). There is no fuse on the board.

Power-on delay: RST with 10 kΩ + 100 nF (C9, ~1 ms, which also debounces the RESET button) and EN with
10 kΩ + 1 µF (C10, ~10 ms): the ESP only leaves reset after the 3.3 V rail has settled.

Inputs: at the terminal, a 10 kΩ pull-up to 3.3 V and 100 nF to GND (10 kΩ × 100 nF filters noise and bounce and
absorbs discharges on the wire); then 1 kΩ in series to the GPIO. The firmware can use a plain `INPUT`.

## Connectors

| Ref. | What it is | Pins |
|---|---|---|
| J1 | 5 V input (5.08 mm terminal) | 1 = GND, 2 = +5V (VIN, goes through D6); the power LED (D1) is right below it |
| J2 | programming (2.54 mm header) | 1 = GND, 2 = RXD, 3 = TXD |
| J3 | DS18B20 (2.54 mm Molex KK) | 1 = GND, 2 = DQ, 3 = 3.3 V |
| J4 / J5 | relay 1 / relay 2 contacts (5.08 mm terminal) | 1 = NO, 2 = COM, 3 = NC |
| J6 | dry-contact inputs (5.08 mm terminal) | 1 = GND, 2 = INPUT1, 3 = INPUT2, 4 = GND (switch 1 on 1-2, switch 2 on 3-4) |

- J2 is for a **3.3 V** USB-serial adapter: adapter TX → RXD, adapter RX → TXD. It has no +5V: while flashing, the
  board stays powered from J1.
- Flash mode: hold FLASH, press and release RESET, release FLASH.
- J4/J5 switch 127/220 V mains. On the board, mains stays in the top strip, with 6 mm of clearance to any
  low-voltage copper (a DRC rule in `board/heatlatch.kicad_dru`). The mains tracks are 3 mm wide and have **no mask**:
  tin them.
- Intended loads (220 V): **relay 1 = the cooling load** (a pump or a fan, for example),
  **relay 2 = a heater** of 500–1000 W (~4.5 A, within the relay's
  10 A). A motor is an inductive load: fit the suppressor (a 275 V MOV, or a 100 Ω + 100 nF X2 RC snubber) **at the
  motor**, across its wires, not on the board. Wire the loads to NO/COM (off without power).
  Drive a compressor, or anything with a high starting current, through a contactor.
- DS18B20 and input cables: up to 1.5 m (the 4.7 kΩ DQ pull-up and the input filter cope with that).
- J6 is for **dry** contacts only (switch, reed, a relay's volt-free contact): never apply an external voltage to
  the inputs.
- On the board, relay 1 (J4) is on the **right** and relay 2 (J5) on the left (GPIO13 leaves the ESP above GPIO12).

## Board (single-sided)

- **Copper on the bottom only.** THT parts (relays, terminals, header, Molex, 3 mm LEDs) go on top and are soldered
  underneath; the SMD parts (1206 resistors/capacitors, a 6.3 × 7.7 mm SMD electrolytic, a 3216 tantalum, SOT-23,
  SOD-123, SMA, the AMS1117, 2-leg 6 × 4 × 3 mm tactile switches) and the **ESP-12F** go underneath, soldered
  straight onto the copper side. The ESP antenna sits at the bottom edge, with no copper under it.
- **The RESET and FLASH buttons are on the bottom face** (SMD): they are pressed from under the board. They are
  2-leg 6 × 4 × 3 mm tactile switches (the C&K PTS636 footprint, same shape) with the pads widened to 2.0 × 1.6 mm
  at ±4 mm from the centre: they take legs from 6 to 10 mm tip to tip. The firmware also uses FLASH, so leave
  access to it in the enclosure.
- **Large through-hole pads**: a 1 mm copper ring around the hole wherever it fits (relays, terminals, jumpers); in
  the 2.54 mm rows (Molex, header, LEDs) the pad is oval, with a 1.3 mm ring in the free direction. The sensor
  Molex has a 1.0 mm hole (the pin is 0.64 mm) to leave more copper.
- Tracks: signal **0.8 mm** (nothing thinner on the board), power 1 mm, mains 3 mm; at least 0.4 mm between tracks
  and **1.0 mm between the GND plane and any track or pad** of another net. The plane has no stretch thinner than
  0.8 mm.
- A GND plane fills the rest of the face: less copper to etch, and the laser only opens the gaps.
- **Relay transistors (Q1, Q2):** the schematic calls for the MMBT2222A (SOT-23), but any NPN that handles the
  ~72 mA coil will do (with 1 kΩ from the GPIO, ~2.6 mA flows into the base; a gain of ~30 is enough). The
  **BC817** (SOT-23) is a drop-in replacement, same pins (1 = B, 2 = E, 3 = C). A **BC337** (800 mA) or a
  BC547/BC548 (100 mA, less margin) in TO-92 also works, laid on the pads with the legs bent: in the TO-92 C–B–E
  order (flat face towards you), the middle one (B) goes to pad 1, which leads to the 1 kΩ resistor (R8/R11); the
  right one (E) to pad 2, the GND pad; the left one (C) to pad 3, the lone one, which leads to the coil. Check the
  transistor's pinout in its datasheet first. PNP parts (BC557, BC558, BC327) will not work.
- **7 wire jumpers**, on the component side (the top assembly drawing shows where):

| Ref. | Length | Connects |
|---|---|---|
| JP1 | 15.24 mm | +3V3 → pull-ups on the left side of the ESP (EN, RST, inputs), over the signals |
| JP2 | 19.05 mm | +5V from relay 1 → relay 2, over the relay 1 driver |
| JG1 | 6.5 mm | GND at the top right corner of the ESP (C6, R6) → middle GND (power supply, above the ESP) |
| JG2 | 8.7 mm | middle GND → GND of J2 and J3 (the corridor along the right edge) |
| JG3 | 10.8 mm | middle GND → GND of the relay 1 transistor (Q1, R9) |
| JG4 | 8.0 mm | relay 1 GND → GND on the left side (relay 2 transistor, inputs, RESET) |
| JG5 | 15.2 mm | GND of everything else → J1 GND (top right corner) |

JP1/JP2 are in the schematic (value `wire`); JG1–JG5 exist on the board only (outside the BOM). The JG jumpers are
chosen by `build_board.py` (islands of the GND plane; always straight, horizontal or vertical, when there is
room), so their number and position may change when the board is rebuilt. Each jumper joins two pieces of the
plane; in the end there is a single one, that of J1.

- **5 M2.5 mounting holes** (2.7 mm, not plated, 3 mm without copper around them): the top right and the bottom
  corners (3.5 mm from the edges), and one on each side of the relays (H2 on the left edge, H5 between the relays
  and the power supply). The top left corner belongs to the mains (J5): a hole there would be less than 6 mm from
  the 127/220 V. Each hole has the outline of the screw head on top (Ø 5 mm) and of the hex standoff underneath
  (Ø 5.8 mm) on the silkscreen and on the courtyard: the DRC guarantees no component enters that space.

| Hole | x, y (mm, seen from the top, origin at the top left corner) |
|---|---|
| H1 | 66.5, 3.5 |
| H2 | 3.5, 44 |
| H3 | 3.5, 84.5 |
| H4 | 66.5, 84.5 |
| H5 | 47, 24 |

### Making it

| File in `deliverables/fabrication/` | What it is for |
|---|---|
| `laser/laser_copper_mirrored.svg` | **laser, 1st pass (paint)**: black = burn the paint (the copper there is etched away) |
| `laser/laser_mask_mirrored.svg` | **laser, 2nd pass (mask)**: black = burn the mask (pads and mains tracks, with 0.1 mm of margin around them) |
| `laser/laser_*_1000dpi.png` | the same two as 1000 DPI images (black = burn), for LightBurn's image mode |
| `laser/outline_mirrored.svg` | the board outline only |
| `heatlatch.drl`, `heatlatch-drl_map.pdf` | drill file (Excellon) and drill map |
| `assembly/assembly_top.pdf`, `assembly/assembly_bottom_mirrored.pdf` | where each component and each jumper goes; the bottom one carries the reference and value of each SMD part, with outlined pads |
| `assembly/assembly_bottom_print.png`, `assembly/assembly_top_print.png` | **assembly sheets to print** (black and white, 1000 DPI: print fitted to the page); the bottom one carries the reference and value of each SMD part, seen from below |
| `view_3d_top_bottom.png` | 3D view of both sides, side by side (to check on screen) |
| `bom.csv`, `gerbers/` | bill of materials and Gerbers (should you ever order the board) |
| `heatlatch_3d.step` | 3D model of the assembled board (opens in FreeCAD, Fusion, STEP viewers) |

- **LightBurn**: import the SVG (File → Import). Each file has a single filled black shape (even-odd rule) on the
  black layer: leave that layer in **Fill** mode. The board outline comes in red, on another layer: use it to
  frame the job and keep its output off. Both SVGs have the same size and origin (70 × 88 mm, mirrored = the copper
  side seen from the front): with the board against the same square and the same job origin in LightBurn, the mask
  lands on top of the copper. Check that the import is at 1:1 scale.
- Mask: apply and cure the mask over the whole face, then burn `laser_mask_mirrored` to expose the pads and the
  mains tracks (tin the mains tracks).
- Each pad has a copper-free dot at its centre: after etching, it guides the drill bit.
- Holes: 0.7 mm (8), 0.8 (4), 0.9 (6), 1.0 (10), 1.3 (18) and 2.7 mm (5, mounting). On the bench three bits are
  enough: 0.8 mm for everything up to 0.9; 1.0 mm; 1.3 mm. Drill with the stated bit (not a larger one): the ring
  was sized for it.

## Enclosure (3D printed)

In [`deliverables/enclosure/`](deliverables/enclosure/): `enclosure_base.stl`, `enclosure_lid.stl` and
`enclosure_button_pins.stl`, written by `enclosure/generate_enclosure.py` (Python with `manifold3d`, `trimesh`,
`numpy` and `matplotlib`; the parameters are at the top of the script). The `views/view_*.png` pictures come out
with them. The script also checks that
the enclosure does not hit the components: each tall component is a block with the footprint area and an
estimated height, and the THT legs go 2 mm below the board. If something collides it lists the collision and exits
with an error.

- **Size:** outside, 80.3 × 94.8 × 29.5 mm, plus the corner bulges and the two mounting ears; 104.3 × 102.9 mm
  overall. Inside, 75.5 × 90 mm.
- **Gap between the board and the wall:** **4.5 mm** on the left side only, the one without openings. On the other
  sides it is 1 mm, because the terminals sit inside the board outline and the windows sit right in front of the
  wire entries.
- **Board:** it lies flat, components up, on 5 supports 7.5 mm high at the H1–H5 holes. The heights were measured
  on the assembled board (1.5 mm thick): 7 mm below and 16 mm above, and the enclosure gives 0.5 mm more on each
  side. The board is held by **5 self-tapping M2.5 × 6–8 mm screws**: 2.1 mm pilot holes in the supports.
- **Lid:** it has a lip that goes into the base and is held by **4 countersunk M3 × 10–12 mm screws** in the
  corner posts (2.5 mm pilot hole, countersunk in the lid). The posts have a 4 mm radius and sit 4.5 mm from the
  board corner. Where the wall is 1 mm from the board they stick out of it, and both base and lid get a round
  bulge at each corner. From the top of the board to the lid there are 16.5 mm, against the 16 mm measured. Three
  3.5 mm holes in the lid show the LEDs: D1 (power), D3 (relay 1) and D5 (relay 2).
- **Wires:**
  - one window per terminal, right in front of the wire entry: J4 and J5 (mains) on the top wall, J1 (5 V) on the
    right and J6 (inputs) on the bottom;
  - the DS18B20 cable leaves J3 upwards and passes through a notch at the top of the right wall, which the lid
    closes;
  - to flash through J2, take the lid off.
- **RESET and FLASH buttons:** they are on the bottom face of the board and are pressed **through the bottom of
  the enclosure**. Each one has a printed pin (`enclosure_button_pins.stl`) that slides in a guide on the floor.
  The pin goes in from the inside, before the board, and its flange rests on the guide, 0.8 mm from the tip of the
  button (which is 4.26 mm from the board, measured). On the outside the hole is countersunk so a finger reaches
  the pin. With the enclosure fixed to a wall by its ears the bottom faces the wall; the thermostat is configured
  entirely from the browser.
- **Text in a second colour:**
  - on the bottom, **RESET** and **FLASH** next to each pin hole, mirrored in the model so they read when looking
    at the enclosure from below;
  - on the lid, the name of each connector next to the wall it leaves through: at the mains terminals, the
    normally-closed and normally-open letters above the pins, the drawing of the contact at rest (NC connected to
    common, NO open) and, below, the function (heat or cool), all inside a U-shaped frame that comes from the top
    edge of the lid. On the right, the J1 pins (5V on top, GND below, each level with its pin) and the J3 pins
    (3V3, DQ and GND, in pin order; the 2.54 mm pitch is smaller than a letter, so the names spread around DQ).
    At the bottom, GND, input 1, input 2 and GND upright (they read from bottom to top), each over its J6 pin;
  - the heat and cool LEDs each have an identical box, with the hole on top and the label below, centred on the
    LED. The power LED sits in the right column, between J1 and J3;
  - the frames have a 0.36 mm stroke, near the minimum of a 0.4 mm nozzle.

  Each text is a 0.6 mm recess in the face that goes on the bed, filled by a separate body
  (`enclosure_base_text.stl`, `enclosure_lid_text.stl`) that is printed with the second filament. Bold letters:
  4 mm on the bottom and 2.6 mm on the lid; the function labels, which sit inside a frame, are 2.2 mm. The script
  checks that each text falls entirely inside solid material, touching neither a hole nor an edge; with
  `--control` it puts a text on top of the RESET hole and shows the check failing.

  The labels are `HEAT`, `COOL`, `PWR`, `NO`, `NC`, `IN1` and `IN2`. To change them (another language, for
  example), edit the `LABELS` table at the top of `generate_enclosure.py` and run it again.
- **Bambu Studio project:** `deliverables/enclosure/heatlatch_enclosure.3mf` holds the three parts on a single plate. Settings:
  A2L with a 0.4 nozzle, 0.20mm Standard with 3 walls and 25 % infill, **Bambu PETG HF** on both filaments
  (filament 2 is the text) and a Textured PEI plate. Bambu Studio itself assembles the project, from the command
  line: `python enclosure/bambu_project.py`, after `generate_enclosure.py`. When you open it, map each filament to
  the AMS slot with the colour you want and slice. From the command line, Bambu Studio 2.09 could not slice a
  two-filament project, so the colour changes only show up when you slice in the application.
- **Printing:** in **PETG** or ASA, because it sits next to mains wiring and may be near heat or moisture; PLA softens near heat. No supports:
  - the base upright, as it comes in the STL; the windows become bridges of up to 20 mm;
  - the lid upside down, already flipped in the STL;
  - the pins with the flange on the bed.

  Use 3 walls, 0.2 mm layers and 25–30 % infill.
- **Mains (127/220 V):** the J4 and J5 windows leave the mains terminals ~4 mm from the outer face of the wall.
  Use sheathed cable all the way into the enclosure, with a cable tie or a cable gland.
- **Check before printing everything:** the height of the windows against the terminal entries (up to 9.5 mm
  above the board). Printing only the bottom (cut the base at the first 10 mm) checks the supports, the guides and
  the pins with little filament. After changing a parameter, run `python enclosure/generate_enclosure.py` (it has
  to end with `collisions: 0`) and then `python enclosure/bambu_project.py`.

## Sources and how to regenerate the deliverables

Everything below is in [`board/`](board/); run the commands from that folder.

| File in `board/` | What it is |
|---|---|
| `circuit.py` | **source of truth** for the connections (SKiDL): components, footprints, nets |
| `generate_schematic.py` | draws `heatlatch.kicad_sch` from `circuit.py`: positions, wires, labels, notes |
| `kicad_sch.py` | reads the KiCad libraries and writes the `.kicad_sch` format |
| `kicad_env.py` | finds the local KiCad install and the external tools (see the variables below) |
| `build_board.py` | builds the board from the schematic netlist: positions, rules, mains and +5V tracks, routing (FreeRouting; a stretch it leaves on the top side that fits on the copper side is moved down), GND plane and GND jumpers |
| `labels.py` | places the silkscreen labels without hitting labels, pads, bodies, holes, jumpers or the edge, always next to their own component; on the bottom side the label carries reference and value ("R4 10k") so the board can be assembled from the bottom view (called by `build_board.py`) |
| `generate_fabrication.py` | writes `deliverables/fabrication/` and the schematic PDF from the board |
| `generate_laser.py` | laser files for LightBurn (called by `generate_fabrication.py`; runs on KiCad's Python) |
| `heatlatch.pretty/` | project footprints (wire jumpers), written by `build_board.py` |
| `heatlatch.net`, `heatlatch_schematic.net` | the SKiDL netlist and the schematic netlist (the board uses the schematic one) |

```sh
python circuit.py                                    # netlist + SKiDL ERC
python generate_schematic.py                         # schematic
kicad-cli sch upgrade heatlatch.kicad_sch
kicad-cli sch erc heatlatch.kicad_sch                # 0 violations
kicad-cli sch export netlist -o heatlatch_schematic.net heatlatch.kicad_sch
<KiCad>/bin/python build_board.py                    # board (runs FreeRouting); see the warning below
kicad-cli pcb drc --schematic-parity heatlatch.kicad_pcb   # 0 violations, 0 unconnected, 0 parity issues
python generate_fabrication.py                       # laser files, drill, assembly, Gerbers, BOM, STEP
```

> `build_board.py` rewrites `heatlatch.kicad_pcb` from scratch and the autorouter is not deterministic: the result
> will not match the published board track for track. If you only want to make the board, use the files in
> `deliverables/fabrication/` as they are. `generate_laser.py`, on the other hand, reproduces the published laser files exactly
> from the published board.

Requirements: KiCad 10, SKiDL 2.3, FreeRouting 2.5 (it needs Java) and, for the images, ImageMagick.
`build_board.py` and `generate_laser.py` need `pcbnew`, so they run on the Python that ships with KiCad;
`generate_laser.py` also needs Pillow there. The tools are located by `kicad_env.py`, which accepts these
environment variables:

| Variable | Default |
|---|---|
| `KICAD_HOME` | the install that owns `kicad-cli` on `PATH`, then the standard install folders |
| `KICAD10_SYMBOL_DIR`, `KICAD10_FOOTPRINT_DIR` | `<KICAD_HOME>/share/kicad/symbols` and `.../footprints` |
| `KICAD_CLI` | `kicad-cli` on `PATH`, then `<KICAD_HOME>/bin/kicad-cli` |
| `KICAD_PYTHON` | `<KICAD_HOME>/bin/python` if it exists, otherwise the current interpreter |
| `FREEROUTING_CMD` | `freerouting` on `PATH` |
| `MAGICK` | `magick` on `PATH` |
| `BAMBU_STUDIO`, `BAMBU_PROFILES` | (enclosure only) the Bambu Studio executable and its `resources/profiles/BBL` folder |

A new component needs a position in both `generate_schematic.py` and `build_board.py`.
