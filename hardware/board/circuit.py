# HeatLatch board: ESP-12F + 2 relays + DS18B20 + 2 dry-contact inputs, powered from 5 V.
# The GPIOs match the firmware in ../firmware (DS18B20 on D1, relays on D7 and D6); the relays switch on with the
# GPIO HIGH.
# This file is the source of truth for the connections. Running it writes heatlatch.net (the SKiDL netlist);
# generate_schematic.py imports it to draw heatlatch.kicad_sch.
import os

from kicad_env import footprint_dir, symbol_dir

os.environ.setdefault("KICAD10_SYMBOL_DIR", symbol_dir())
os.environ.setdefault("KICAD10_FOOTPRINT_DIR", footprint_dir())

from skidl import *  # noqa: E402,F401,F403

set_default_tool(KICAD10)

# --- footprints ---
R_FP = "Resistor_SMD:R_1206_3216Metric"
C_FP = "Capacitor_SMD:C_1206_3216Metric"
LED_FP = "LED_THT:LED_D3.0mm"  # THT: an SMD LED would sit on the copper side, facing down
SOT23 = "Package_TO_SOT_SMD:SOT-23"
TERMINAL2 = "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-2-5.08_1x02_P5.08mm_Horizontal"
TERMINAL3 = "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-3-5.08_1x03_P5.08mm_Horizontal"
TERMINAL4 = "TerminalBlock_Phoenix:TerminalBlock_Phoenix_MKDS-1,5-4-5.08_1x04_P5.08mm_Horizontal"
# 2-leg 6 x 4 x 3 mm SMD tactile switch (the PTS636 has the same shape); it sits on the copper side.
# build_board.py widens the pads for hand soldering.
BUTTON = "Button_Switch_SMD:SW_Tactile_SPST_NO_Straight_CK_PTS636Sx25SMTRLFS"
# wire jumper (single-sided board): project footprints in heatlatch.pretty, at the exact length
JP1_FP = "heatlatch:Jumper_Wire_P15.24mm"
JP2_FP = "heatlatch:Jumper_Wire_P19.05mm"


def R(value, ref=None):
    return Part("Device", "R", value=value, footprint=R_FP, ref=ref)


def C(value, ref=None):
    return Part("Device", "C", value=value, footprint=C_FP, ref=ref)


def LED(color, ref=None):
    return Part("Device", "LED", value=color, footprint=LED_FP, ref=ref)


def connect(name, *pins):
    n = Net(name)
    n += pins
    return n


def pwr_flag(net):
    net += Part("power", "PWR_FLAG")[1]


# --- nets ---
v5 = Net("+5V")
v33 = Net("+3V3")
gnd = Net("GND")

# --- 5 V input ---
j_in = Part("Connector", "Screw_Terminal_01x02", value="5V IN", footprint=TERMINAL2, ref="J1")
gnd += j_in[1]  # GND on pin 1: on the board it sits on the inner side of the +5V track
# reverse-polarity protection: series Schottky (drops ~0.4 V; ~4.6 V left for the regulator and the coils)
vin = connect("VIN", j_in[2])
d_pol = Part("Diode", "SS34", footprint="Diode_SMD:D_SMA", ref="D6")
vin += d_pol["A"]
v5 += d_pol["K"]
c_bulk = Part("Device", "C_Polarized", value="100uF/16V",
              footprint="Capacitor_SMD:CP_Elec_6.3x7.7", ref="C1")  # SMD electrolytic (copper side)
v5 += c_bulk[1]
gnd += c_bulk[2]
pwr_flag(v5)
pwr_flag(gnd)

# --- 3.3 V regulator ---
u_reg = Part("Regulator_Linear", "AMS1117-3.3", ref="U1")
v5 += u_reg["VI"]
v33 += u_reg["VO"]
gnd += u_reg["GND"]
c_in = C("10uF", "C2")
# tantalum: the AMS1117 needs an output capacitor with some ESR (it may oscillate with a ceramic one)
c_out = Part("Device", "C_Polarized", value="22uF tantalum", footprint="Capacitor_Tantalum_SMD:CP_EIA-3216-18_Kemet-A", ref="C3")
c_out2 = C("100nF", "C4")
for c in (c_in,):
    v5 += c[1]; gnd += c[2]
for c in (c_out, c_out2):
    v33 += c[1]; gnd += c[2]

# power LED
r_pwr = R("1k", "R1")
d_pwr = LED("POWER", "D1")
v33 += r_pwr[1]
connect("LED_PWR_A", r_pwr[2], d_pwr["A"])
gnd += d_pwr["K"]

# --- ESP-12F ---
esp = Part("RF_Module", "ESP-12F", ref="U2")
v33 += esp["VCC"]
gnd += esp["GND"]
c_esp1 = C("10uF", "C5")
c_esp2 = C("100nF", "C6")
for c in (c_esp1, c_esp2):
    v33 += c[1]; gnd += c[2]

rst, en = Net("RST"), Net("EN")
gpio0, gpio2, gpio15 = Net("GPIO0"), Net("GPIO2"), Net("GPIO15")
rxd, txd = Net("RXD"), Net("TXD")
rst += esp["~{RST}"]
en += esp["EN"]
gpio0 += esp["GPIO0"]
gpio2 += esp["GPIO2"]
gpio15 += esp["GPIO15"]
rxd += esp["GPIO3/RXD"]
txd += esp["GPIO1/TXD"]

# Pull-ups on the left side of the ESP (EN, RST, inputs): +3V3 gets there through a wire jumper (JP1)
# that crosses over the signals leaving that side of the module.
v33_pu = Net("3V3_PULLUP")
jp1 = Part("Jumper", "Jumper_2_Bridged", value="wire", footprint=JP1_FP, ref="JP1")
v33 += jp1[1]
v33_pu += jp1[2]

# boot pull-ups / pull-down
for ref, net, supply in (("R2", en, v33_pu), ("R3", rst, v33_pu), ("R4", gpio0, v33), ("R5", gpio2, v33)):
    r = R("10k", ref)
    supply += r[1]
    net += r[2]
r_g15 = R("10k", "R6")
gpio15 += r_g15[1]
gnd += r_g15[2]

# unused pins (internal flash, ADC, free GPIOs)
for p in ("ADC", "GPIO4", "CS0", "MISO", "GPIO9", "GPIO10", "MOSI", "SCLK"):
    esp[p] += NC

# --- programming: serial header + buttons ---
# no +5V here: the board is powered from J1 while flashing too (a +5V track to this header would cut the GND
# plane on a single-sided board)
j_prog = Part("Connector", "Conn_01x03_Pin", value="PROG",
              footprint="Connector_PinHeader_2.54mm:PinHeader_1x03_P2.54mm_Vertical", ref="J2")
gnd += j_prog[1]
rxd += j_prog[2]   # goes to the adapter's TX
txd += j_prog[3]   # goes to the adapter's RX
sw_rst = Part("Switch", "SW_Push", value="RESET", footprint=BUTTON, ref="SW1")
sw_flash = Part("Switch", "SW_Push", value="FLASH", footprint=BUTTON, ref="SW2")
rst += sw_rst[1]; gnd += sw_rst[2]
# power-on delay: RST (10k + 100nF, ~1 ms, also debounces the button) and EN (10k + 1uF, ~10 ms)
# only rise after the 3.3 V rail has settled
c_rst = C("100nF", "C9")
rst += c_rst[1]; gnd += c_rst[2]
c_en = C("1uF", "C10")
en += c_en[1]; gnd += c_en[2]
gpio0 += sw_flash[1]; gnd += sw_flash[2]

# --- DS18B20 (3-way Molex KK: GND, DQ, VDD) on GPIO5 = D1 ---
dq = Net("DQ")
dq += esp["GPIO5"]
j_ds = Part("Connector", "Conn_01x03_Pin", value="DS18B20",
            footprint="Connector_Molex:Molex_KK-254_AE-6410-03A_1x03_P2.54mm_Vertical", ref="J3")
gnd += j_ds[1]
dq += j_ds[2]
v33 += j_ds[3]
r_dq = R("4k7", "R7")
v33 += r_dq[1]
dq += r_dq[2]


# --- dry-contact inputs (4-way terminal: GND, INPUT1, INPUT2, GND; each switch on its own pair, 1-2 and 3-4) ---
# Open switch = high level (10k pull-up on the terminal side); closed = low level.
# 100nF at the terminal (10k x 100nF filters noise and bounce, and absorbs discharges on the wire) and 1k in
# series to the GPIO.
j_inputs = Part("Connector", "Screw_Terminal_01x04", value="INPUTS", footprint=TERMINAL4, ref="J6")


def dry_input(n, gpio_pin, terminal_pin, gnd_pin, refs):
    global v33_pu, gnd
    r_pu_ref, r_s_ref, c_ref = refs
    terminal = connect(f"INPUT{n}_TERM", j_inputs[terminal_pin])
    gnd += j_inputs[gnd_pin]
    signal = Net(f"INPUT{n}")
    signal += esp[gpio_pin]
    r_pu = R("10k", r_pu_ref)
    v33_pu += r_pu[1]
    terminal += r_pu[2]
    r_s = R("1k", r_s_ref)
    terminal += r_s[1]
    signal += r_s[2]
    c = C("100nF", c_ref)
    terminal += c[1]
    gnd += c[2]


dry_input(1, "GPIO14", 2, 1, ("R14", "R15", "C7"))  # D5
dry_input(2, "GPIO16", 3, 4, ("R16", "R17", "C8"))  # D0 (no interrupt: poll it)


# --- relays ---
def relay(n, gpio_pin, refs, v_coil):
    """v_coil: the +5V that feeds the coil, the diode and the LED (relay 2 gets it through a jumper)."""
    global gnd
    k_ref, q_ref, d_ref, led_ref, rb_ref, rpd_ref, rled_ref, j_ref = refs
    ctrl = Net(f"RELAY{n}")
    ctrl += esp[gpio_pin]
    base = Net(f"Q{n}_B")
    coil = Net(f"K{n}_COIL")

    rb = R("1k", rb_ref)
    ctrl += rb[1]
    base += rb[2]
    rpd = R("10k", rpd_ref)
    base += rpd[1]
    gnd += rpd[2]

    q = Part("Transistor_BJT", "MMBT2222A", footprint=SOT23, ref=q_ref)
    base += q["B"]
    gnd += q["E"]
    coil += q["C"]

    k = Part("Relay", "SANYOU_SRD_Form_C", value="SRD-05VDC-SL-C", ref=k_ref)
    # the coil has no polarity: +5V goes to pin 2, the one on the side the +5V arrives from on the board
    v_coil += k[2]
    coil += k[5]

    d = Part("Diode", "1N4148W", footprint="Diode_SMD:D_SOD-123", ref=d_ref)
    v_coil += d["K"]
    coil += d["A"]

    rled = R("1k", rled_ref)
    led = LED(f"RELAY{n}", led_ref)
    v_coil += rled[1]
    connect(f"LED_K{n}_A", rled[2], led["A"])
    coil += led["K"]

    # COM in the middle (NO/COM/NC), as on relay modules: the mains tracks leave the relay in a straight line
    j = Part("Connector", "Screw_Terminal_01x03", value=f"RELAY{n} NO/COM/NC", footprint=TERMINAL3, ref=j_ref)
    connect(f"K{n}_NO", k[3], j[1])
    connect(f"K{n}_COM", k[1], j[2])
    connect(f"K{n}_NC", k[4], j[3])


relay(1, "GPIO13",  # D7
      ("K1", "Q1", "D2", "D3", "R8", "R9", "R10", "J4"), v5)
# Relay 2 gets its +5V through a wire jumper (JP2) that crosses over the relay 1 driver.
v5_k2 = Net("+5V_K2")
jp2 = Part("Jumper", "Jumper_2_Bridged", value="wire", footprint=JP2_FP, ref="JP2")
v5 += jp2[1]
v5_k2 += jp2[2]
relay(2, "GPIO12",  # D6
      ("K2", "Q2", "D4", "D5", "R11", "R12", "R13", "J5"), v5_k2)

if __name__ == "__main__":
    ERC()
    generate_netlist(file_="heatlatch.net")
