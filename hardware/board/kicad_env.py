"""Locates the local KiCad install and the external tools the scripts call.

Everything can be overridden with environment variables:

  KICAD_HOME              KiCad install folder (the one that holds bin/ and share/kicad/)
  KICAD10_SYMBOL_DIR      symbol libraries (default: <KICAD_HOME>/share/kicad/symbols)
  KICAD10_FOOTPRINT_DIR   footprint libraries (default: <KICAD_HOME>/share/kicad/footprints)
  KICAD_CLI               kicad-cli executable (default: on PATH, then <KICAD_HOME>/bin)
  KICAD_PYTHON            the Python that ships with KiCad and can import pcbnew
  FREEROUTING_CMD         command that starts FreeRouting (default: "freerouting" on PATH)
  MAGICK                  ImageMagick executable (default: "magick" on PATH)
"""
import glob
import os
import shutil
import sys

_EXE = ".exe" if os.name == "nt" else ""


def kicad_home():
    home = os.environ.get("KICAD_HOME")
    if home:
        return home
    cli = shutil.which("kicad-cli")
    if cli:  # <home>/bin/kicad-cli
        return os.path.dirname(os.path.dirname(os.path.realpath(cli)))
    candidates = []
    if os.name == "nt":
        for root in (os.path.expandvars(r"%LOCALAPPDATA%\Programs\KiCad"), r"C:\Program Files\KiCad"):
            candidates += sorted(glob.glob(os.path.join(root, "*")), reverse=True)  # newest version first
    else:
        candidates += ["/usr", "/usr/local"]
    for c in candidates:
        if os.path.isdir(os.path.join(c, "share", "kicad")):
            return c
    raise SystemExit("KiCad not found: set KICAD_HOME to the KiCad install folder")


def symbol_dir():
    return os.environ.get("KICAD10_SYMBOL_DIR") or os.path.join(kicad_home(), "share", "kicad", "symbols")


def footprint_dir():
    return os.environ.get("KICAD10_FOOTPRINT_DIR") or os.path.join(kicad_home(), "share", "kicad", "footprints")


def kicad_cli():
    return (os.environ.get("KICAD_CLI") or shutil.which("kicad-cli")
            or os.path.join(kicad_home(), "bin", "kicad-cli" + _EXE))


def kicad_python():
    """The interpreter that can `import pcbnew`: KiCad's own on Windows, the system one elsewhere."""
    env = os.environ.get("KICAD_PYTHON")
    if env:
        return env
    bundled = os.path.join(kicad_home(), "bin", "python" + _EXE)
    return bundled if os.path.exists(bundled) else sys.executable


def freerouting():
    cmd = os.environ.get("FREEROUTING_CMD") or shutil.which("freerouting")
    if not cmd:
        raise SystemExit("FreeRouting not found: set FREEROUTING_CMD to the command that starts it")
    return cmd


def magick():
    cmd = os.environ.get("MAGICK") or shutil.which("magick")
    if not cmd:
        raise SystemExit("ImageMagick not found: put `magick` on PATH or set MAGICK")
    return cmd
