# Pre-script of both envs: compiles the OneWire library with its timing-critical functions in IRAM.
#
# OneWire samples each bit of the DS18B20 within 15 us of pulling the line low, with the interrupts off. The library puts
# reset(), write_bit() and read_bit() in IRAM on the ESP32 only; on the ESP8266 they run from flash, and an instruction
# cache miss in the middle of a bit makes it late: the reading fails. Whether that happens depends on where the linker
# puts the code, so it comes and goes from one build to the next. The library's file is not touched: a copy with the
# macro set goes to the build folder.
import os

Import("env")  # noqa: F821 (SCons)

OLD = "#else\n#  define CRIT_TIMING"
NEW = "#else\n#  define CRIT_TIMING IRAM_ATTR"


def in_iram(env, node):
    with open(node.srcnode().get_abspath(), encoding="utf-8", newline="") as f:
        source = f.read().replace("\r\n", "\n")
    if source.count(OLD) != 1:
        raise SystemExit("onewire_iram: OneWire.cpp changed (no CRIT_TIMING to set): check the library's version")
    path = os.path.join(env.subst("$BUILD_DIR"), "OneWire_iram.cpp")
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(source.replace(OLD, NEW))
    folder = os.path.dirname(node.srcnode().get_abspath())
    return env.Object(node.get_path() + ".o", path, CPPPATH=[folder] + env.get("CPPPATH", []))


env.AddBuildMiddleware(in_iram, "*OneWire.cpp")  # noqa: F821
