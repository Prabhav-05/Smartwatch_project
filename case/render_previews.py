#!/usr/bin/env python3
"""
render_previews.py — PNG previews of the case (run watch_case.py first)

Uses OpenSCAD to render the STLs in out/parts/ into out/renders/:
  assembled.png    see-through body with every component in place
  exploded.png     layers pulled apart
  top.png          the face of the watch
  back.png         underside with the back plate and screws
  section_usb.png  cut through the XIAO / USB-C (side view)
  section_btn.png  cut through the top button / MPU / motor (side view)
  section_btn2.png cut through the bottom button / XIAO / battery (side view)

OpenSCAD path: $OPENSCAD, PATH, or the standard macOS application location.
"""

import os
import subprocess
import shutil
from pathlib import Path

import watch_case as W

HERE = Path(__file__).resolve().parent
PARTS = HERE / "out" / "parts"
RENDERS = HERE / "out" / "renders"
OPENSCAD = os.environ.get("OPENSCAD") or shutil.which("openscad") or (
    "/Applications/OpenSCAD.app/Contents/MacOS/OpenSCAD"
    if Path("/Applications/OpenSCAD.app/Contents/MacOS/OpenSCAD").exists() else None
)

COLORS = {
    "body": [0.80, 0.80, 0.84], "back": [0.35, 0.35, 0.40], "cap": [1.0, 0.5, 0.0], "cap2": [1.0, 0.5, 0.0],
    "display": [0.1, 0.1, 0.1], "antenna": [0.9, 0.7, 0.1],
    "xiao": [0.2, 0.6, 0.2], "mpu": [0.6, 0.2, 0.6], "battery": [0.85, 0.5, 0.1],
    "perfboard": [0.3, 0.7, 0.4], "motor": [0.6, 0.6, 0.6], "button": [0.9, 0.2, 0.2],
    "button2": [0.9, 0.2, 0.2],
}
COMPONENTS = ["display", "antenna", "xiao", "mpu", "battery", "perfboard", "motor", "button", "button2"]
CASE = ["body", "back", "cap", "cap2"]

# Vertical offsets for the exploded view
EXPLODE = {"back": -14, "battery": 0, "perfboard": 0, "motor": 0, "xiao": 14, "mpu": 14,
           "antenna": 7, "button": 7, "button2": 7, "cap": 7, "cap2": 7, "display": 30, "body": 52}


def imp(name, alpha=1.0, dz=0.0, section=None):
    """Import one part. section="section_usb" etc. uses the pre-cut STL from watch_case.py."""
    c = COLORS[name] + [alpha]
    stl = PARTS / (f"{section}__{name}.stl" if section else f"{name}.stl")
    if not stl.exists():
        return ""
    return f'translate([0, 0, {dz}]) color({c}) import("{stl.as_posix()}", convexity=10);\n'


def render(name, scad, camera, size=(1100, 850), projection="p"):
    RENDERS.mkdir(parents=True, exist_ok=True)
    scad_path = RENDERS / f"{name}.scad"
    scad_path.write_text(scad)
    png = RENDERS / f"{name}.png"
    cmd = [OPENSCAD, "-o", str(png), f"--imgsize={size[0]},{size[1]}", f"--camera={camera}",
           f"--projection={projection}", "--colorscheme=Tomorrow", str(scad_path)]
    subprocess.run(cmd, check=True, capture_output=True)
    print("rendered", png.name)


def main():
    if not OPENSCAD:
        raise SystemExit("OpenSCAD not found. Install it on PATH or set OPENSCAD to its executable.")
    if not (HERE / "out" / "manifest.json").is_file():
        raise SystemExit("Generate a validated case revision with watch_case.py first.")
    # See-through assembly
    scad = imp("body", 0.25) + "".join(imp(c) for c in CASE[1:] + COMPONENTS)
    render("assembled", scad, "70,-90,75,0,0,12")

    # Exploded
    scad = "".join(imp(n, dz=EXPLODE.get(n, 0)) for n in CASE + COMPONENTS)
    render("exploded", scad, "150,-190,120,0,0,30", size=(1100, 1100))

    # Face and back
    render("top", imp("body") + imp("display"), "0,0,120,0,0,0", projection="o")
    render("back", imp("body") + imp("back"), "0,0,-120,0,0,0", projection="o")

    # Fit coupon, as it sits on the bed
    coupon = (HERE / "out" / "fit_coupon.stl").as_posix()
    render("fit_coupon", f'color({COLORS["body"]}) import("{coupon}", convexity=10);\n',
           "48,-130,110,48,0,3", size=(1400, 600))

    # Side cross-sections: parts are cut at y = plane (keeping y <= plane);
    # look from the +Y side straight at the cut faces.
    for name, y in W.SECTIONS.items():
        scad = "".join(imp(n, section=name) for n in CASE + COMPONENTS)
        render(name, scad, f"0,{y + 150},12,0,{y},12", projection="o")


if __name__ == "__main__":
    main()
