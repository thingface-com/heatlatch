# Pre-script of the heatlatch-cloud env (CLOUD.md), run by `pio run` before compiling:
#   1. the ThingFace library in .pio/cloud/lib/ThingFace: packed from the SDK by tools/pack_arduino.py
#      (custom_thingface_sdk = the SDK checkout; with custom_thingface_endpoint = HOST:PORT and
#      custom_thingface_roots = a PEM file, a test endpoint) or copied from an already packed folder
#      (custom_thingface_lib);
#   2. with custom_heatlatch_ui = firmware, the devui_bundle.h of the web/ page (tools/devui_pack.py
#      --arduino, from the same SDK) in .pio/cloud/.
# The paths belong to the machine: they live in platformio_local.ini (not in git; template in
# platformio_local.ini.example) or in the THINGFACE_SDK, THINGFACE_LIB, THINGFACE_ENDPOINT and
# THINGFACE_ROOTS environment variables. Everything written here goes under .pio, which git ignores.
import glob
import os
import shutil
import subprocess
import sys

Import("env")  # noqa: F821 (SCons)

PROJECT = env.subst("$PROJECT_DIR")  # noqa: F821
CLOUD = os.path.join(PROJECT, ".pio", "cloud")
LIB = os.path.join(CLOUD, "lib")


def option(name):
    return (env.GetProjectOption("custom_thingface_" + name, "")  # noqa: F821
            or os.environ.get("THINGFACE_" + name.upper(), "")).strip()


def stop(msg):
    sys.stderr.write("cloud_pio: " + msg + "\n")
    env.Exit(1)  # noqa: F821


def run(args):
    print("cloud_pio: " + " ".join(args))
    r = subprocess.run([sys.executable, "-B"] + args)
    if r.returncode != 0:
        stop(f"{os.path.basename(args[0])} exited with {r.returncode}")


sdk, lib, endpoint, roots = option("sdk"), option("lib"), option("endpoint"), option("roots")
ui = env.GetProjectOption("custom_heatlatch_ui", "cloud").strip()  # noqa: F821
version = env.GetProjectOption("custom_heatlatch_version", "0.0.0")  # noqa: F821
if (not lib or ui == "firmware") and (not sdk or not os.path.isfile(os.path.join(sdk, "tools", "devui_pack.py"))):
    stop("say where the ThingFace SDK is: custom_thingface_sdk in platformio_local.ini (or THINGFACE_SDK); "
         f"now: {sdk or '(empty)'}")
if bool(endpoint) != bool(roots):
    stop("custom_thingface_endpoint and custom_thingface_roots go together (a test endpoint and its roots)")

os.makedirs(LIB, exist_ok=True)
if lib:
    if endpoint:
        stop("custom_thingface_lib is an already packed library: the test endpoint goes into its packing")
    target = os.path.join(LIB, "ThingFace")
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(lib, target)
    print(f"cloud_pio: library copied from {lib}")
else:
    args = [os.path.join(sdk, "tools", "pack_arduino.py"), LIB]
    if endpoint:
        args += ["--endpoint", endpoint, "--roots", roots]
    run(args)

# Where the interface lives. custom_heatlatch_ui = cloud (the default): the web/ page goes to the
# product with `devui publish` (CLOUD.md) and the firmware carries no bundle; the board announces no
# interface and the tabs get the one published to the product. custom_heatlatch_ui = firmware embeds
# web/ in the firmware (devui_bundle.h).
if ui == "firmware":
    bundle = os.path.join(CLOUD, "devui_bundle.h")
    if os.path.exists(bundle):
        os.remove(bundle)
    run([os.path.join(sdk, "tools", "devui_pack.py"), os.path.join(PROJECT, "web"), "--product", "heatlatch",
         "--version", version, "--arduino", bundle])
    if not os.path.isfile(bundle):
        stop("devui_pack did not write devui_bundle.h")
    env.Append(CPPDEFINES=["HEATLATCH_UI_IN_FIRMWARE"])  # noqa: F821
    print("cloud_pio: interface EMBEDDED in the firmware (web/)")
elif ui == "cloud":
    print("cloud_pio: interface in the CLOUD (the firmware carries no bundle; publish web/ with devui publish)")
else:
    stop(f"custom_heatlatch_ui is 'cloud' or 'firmware'; now: {ui}")
env.Append(CPPPATH=[CLOUD])  # noqa: F821

# The contract of the state (contract/*.json): the firmware's header and the page's module are made from it. If one of the
# three changed without the others, the build stops here.
if sdk:
    run([os.path.join(sdk, "tools", "devui.py"), "contract", "gen",
         *sorted(glob.glob(os.path.join(PROJECT, "contract", "*.json"))),
         "--c", os.path.join(PROJECT, "src", "heatlatch_contract.h"),
         "--js", os.path.join(PROJECT, "web", "heatlatch_contract.js"), "--check"])

# The firmware version (the one the portal shows and the OTA release carries) and updates over the
# cloud. The product's firmware PUBLIC key (portal: Product > Firmware > Firmware key, 64 hex digits)
# comes from custom_thingface_fw_key in platformio_local.ini (or THINGFACE_FW_KEY); without it the
# firmware is built with no OTA and says so on the serial console. The project key (pk_..., public)
# binds the board to the product: custom_thingface_project_key (or THINGFACE_PROJECT_KEY); without
# it the board is a standalone device.
env.Append(CPPDEFINES=[("FW_VERSION", env.StringifyMacro(version))])  # noqa: F821
fw_key, project_key = option("fw_key"), option("project_key")
if fw_key:
    if len(fw_key) != 64 or any(c not in "0123456789abcdefABCDEF" for c in fw_key):
        stop("custom_thingface_fw_key must be the 64 hex digits of the firmware public key from the portal")
    env.Append(CPPDEFINES=[("FIRMWARE_KEY", env.StringifyMacro(fw_key))])  # noqa: F821
    print("cloud_pio: OTA on (firmware key " + fw_key[:8] + "...)")
else:
    print("cloud_pio: WARNING: no custom_thingface_fw_key, the firmware is built WITHOUT OTA")
if project_key:
    if not project_key.startswith("pk_"):
        stop("custom_thingface_project_key is the product's pk_...")
    env.Append(CPPDEFINES=[("THINGFACE_PROJECT_KEY", env.StringifyMacro(project_key))])  # noqa: F821
