#!/usr/bin/env python3
"""
watch_case.py — parametric 3D-printable case for the DIY smartwatch (CadQuery)

Run:   python watch_case.py
Writes to ./out/:
  body.step / body.stl            one-piece body + bezel (print bezel-down, no supports)
  back.step / back.stl            back plate (print flat)
  button_cap.step / .stl          push-button cap (print 2, flange-down)
  fit_coupon.stl                  small test pieces — print these FIRST
  assembly.step                   case + dummy blocks for every component (open in Onshape)
  parts/*.stl                     individual solids, used for the preview renders
and prints a collision / clearance report. Exit code 1 if anything collides.

Coordinates: X = 9 → 3 o'clock, Y = 6 → 12 o'clock, Z = wrist → screen.
Z = 0 is the bottom face of the body; the back plate sits below it.

Every number that matters is a named parameter below — change it, re-run.
"""

import sys
import math
import os
import json
import hashlib
import tempfile
import uuid
from pathlib import Path

import cadquery as cq

# =============================================================================
# Parameters (mm)
# =============================================================================

# ---- Print / fit ------------------------------------------------------------
CLR = 0.5            # clearance around every component (sideways), per side
Z_CLR = 0.3          # extra height allowed per layer
WALL = 2.0           # side walls
BEZEL = 1.2          # top wall over the display
BACK = 1.2           # back plate
GAP = 1.0            # wiring space between stacked layers
DISP_TOP_CLR = 0.3   # display glass → bezel underside

# ---- Components (X, Y, Z) as measured ----------------------------------------
# No RTC board: the phone keeps time (firmware clock.h), which frees a layer.
DISP = (34.0, 38.0, 4.0)     # 34 mm side along X (the 128-px direction, as on 1.32" 128x96
                             # panels); connector strip at the 6 o'clock end
XIAO = (25.0, 20.0, 4.0)     # USB-C on a 20 mm edge
MPU = (20.0, 15.0, 5.0)      # GY-521
BATT = (35.0, 20.0, 4.0)
MOTOR_D, MOTOR_T = 10.0, 3.0       # coin vibration motor
PERF = (16.0, 11.0, 4.0)           # motor-driver perfboard (2N2222 + 1N4007 + 1k), parts flat
ANT = (40.0, 1.0, 15.0)            # XIAO FPC antenna standing on edge, unfolded (L, thickness, H)

# ---- Display window -----------------------------------------------------------
# Usable (glass) area as measured: margins from the module's edges. The rest is
# PCB and connectors, mostly the 9 mm strip at the 6 o'clock end. The 26.86 x
# 20.14 mm pixel area sits inside the glass with a black border around it.
GLASS_TOP, GLASS_SIDE, GLASS_BOTTOM = 0.4, 0.15, 9.0
GLASS = (DISP[0] - 2 * GLASS_SIDE, DISP[1] - GLASS_TOP - GLASS_BOTTOM)   # 33.7 x 28.6
WIN_INSET = CLR              # the display can sit CLR off-centre in its pocket, so the
                             # window stays that far inside the glass: no PCB edge shows
WIN = (GLASS[0] - 2 * WIN_INSET, GLASS[1] - 2 * WIN_INSET)               # 32.7 x 27.6
WIN_OFF = (0.0, (GLASS_BOTTOM - GLASS_TOP) / 2)   # glass centre is 4.3 mm above the board's
WIN_CHAMFER = 0.8            # bevel on the outer edge of the window

# ---- Buttons: two 10 x 10 x 8 tactile switches, plungers out the 3 o'clock side
#      (top = next page / page action, bottom = previous page / home)
BTN_DEPTH, BTN_W, BTN_H = 8.0, 10.0, 10.0   # X (incl. plunger), Y, Z
STEM = 3.5                   # square plunger tip (it has a 2 mm hole in the middle, unused)
STEM_H = 3.0                 # how far the plunger stands off the switch body (measured)
BTN_HOLE_D = 5.0             # hole in the wall
CAP_D = 4.5                  # cap shaft (0.25 mm clearance per side)
CAP_FLANGE_D = 7.5           # flange inside the wall stops it falling out
CAP_FLANGE_T = 1.0
CAP_SOCKET = STEM + 2 * 0.2  # square socket in the back of the flange: centres the cap on
CAP_SOCKET_D = 0.6           # the plunger and stops it turning (prints fine flange-down)
CAP_PROTRUDE = 1.2           # how far the cap sticks out of the case
CAP_TO_SWITCH = 0.2          # gap between the socket floor and the plunger tip
BTN_LEG_ROOM = 0.6           # extra room behind each switch for its clipped legs + wires

# ---- USB-C (XIAO) -----------------------------------------------------------
USB_W, USB_H = 13.0, 8.0     # cutout, sized for a cable plug's moulding
USB_Z_ABOVE_BOARD = 2.6      # connector centre above the XIAO's underside

# ---- Strap lugs + back-plate screws -----------------------------------------
STRAP_W = 22.0               # strap width (measured: 22 mm straps)
LUG_GAP_EXTRA = 0.2          # play between strap and horns
HORN_T = 5.0                 # horn thickness (X) — leaves ≥1.3 mm around the M2 holes
HORN_L = 6.5                 # horn length beyond the case (Y)
HORN_TIP_H = 6.0             # horn height at the tip (slope rises 45° to the case)
BAR_HOLE_D = 1.1             # spring-bar hole
BAR_HOLE_DEPTH = 1.5
BAR_FROM_WALL = 4.2          # spring-bar axis distance from the case wall (Y)
BAR_Z = 3.0                  # spring-bar axis height
SCREW_FROM_WALL = 2.0        # screw axis distance from the case wall (Y)
SCREW_PILOT_D = 1.6          # M2 self-tapping into PLA/PETG
SCREW_PILOT_DEPTH = 7.0      # for M2 x 6 screws
SCREW_CLEAR_D = 2.4          # hole in the back plate

# ---- Shape ---------------------------------------------------------------------
CORNER_R = 4.0               # vertical corner radius
TOP_EDGE_CHAMFER = 1.0       # 45° chamfer on the face edge (the face prints on the bed,
                             # where a round-over would sag — a chamfer prints clean)

OUT_DIR = Path(__file__).resolve().parent / "out"

# =============================================================================
# Derived layout
# =============================================================================
DISP_POCKET_X = DISP[0] + 2 * CLR          # 35
DISP_POCKET_Y = DISP[1] + 2 * CLR          # 39
# Switch + cap flange (minus the plunger sunk in the socket), from the 3 o'clock wall
BTN_ZONE = BTN_DEPTH + CAP_FLANGE_T - CAP_SOCKET_D + CAP_TO_SWITCH + BTN_LEG_ROOM
STRIP_W = max(PERF[1], MOTOR_D)                       # motor + perfboard strip beside the battery
# In X the bottom layer holds: battery (turned 12-6) | strip | the two switches
CAV_X = max(DISP_POCKET_X, CLR + BATT[1] + 2 * CLR + STRIP_W + 2 * CLR + BTN_ZONE)  # 42.7
# In Y the middle layer holds: XIAO | gap | MPU | antenna on edge along the 12 o'clock wall
# The antenna stands full height (15 mm) along the 12 o'clock wall, so the
# display layer has to leave room for it too.
CAV_Y = max(DISP_POCKET_Y + ANT[1] + CLR,                                          # 40.5
            CLR + XIAO[1] + 2 * CLR + MPU[1] + CLR + ANT[1] + CLR)
# Ribs locate the display in the wider cavity
DISP_RIB_X = (CAV_X - DISP_POCKET_X) / 2
OUT_X = CAV_X + 2 * WALL
OUT_Y = CAV_Y + 2 * WALL

# Layers, bottom (wrist) to top (screen)
LB_Z0 = 0.0                                          # bottom: battery, motor, perfboard
LB_H = max(BATT[2], MOTOR_T, PERF[2]) + Z_CLR
LM_Z0 = LB_Z0 + LB_H + GAP                           # middle: XIAO + MPU
LM_H = max(XIAO[2], MPU[2]) + Z_CLR
DISP_Z0 = LM_Z0 + LM_H + GAP                         # display
BEZEL_Z0 = DISP_Z0 + DISP[2] + DISP_TOP_CLR          # underside of the bezel
BODY_H = BEZEL_Z0 + BEZEL

X_MIN, X_MAX = -CAV_X / 2 + CLR, CAV_X / 2 - CLR      # usable cavity
Y_MIN, Y_MAX = -CAV_Y / 2 + CLR, CAV_Y / 2 - CLR
Y_TOP = Y_MAX - ANT[1] - CLR                          # parts stop here; the antenna is beyond
DISP_CY = Y_MIN + DISP[1] / 2                         # display sits against the 6 o'clock side

# Buttons: 3 o'clock wall, one in each corner, spanning both layers (10 mm tall)
BTN_YS = (Y_TOP - BTN_W / 2, Y_MIN + BTN_W / 2)       # top (below the antenna), bottom
BTN_Z = (LB_Z0 + LM_Z0 + LM_H) / 2
ANT_Z0 = (BEZEL_Z0 - ANT[2]) / 2                      # centred between back plate and bezel
assert ANT_Z0 >= Z_CLR, "antenna too tall for the case"
assert ANT[0] <= X_MAX - X_MIN, "antenna too long for the 12 o'clock wall"
BTN_X1 = CAV_X / 2 - CAP_FLANGE_T + CAP_SOCKET_D - CAP_TO_SWITCH   # plunger tip, in the socket
BTN_X0 = BTN_X1 - BTN_DEPTH

# Bottom layer: battery along the 9 o'clock wall, then the motor + perfboard strip
STRIP_X0 = X_MIN + BATT[1] + 2 * CLR
assert Y_MIN + BATT[0] <= Y_TOP, "battery runs into the antenna"
assert STRIP_X0 + STRIP_W + 2 * CLR <= BTN_X0 + 1e-9, "strip runs into the switches"

HORN_X = STRAP_W / 2 + LUG_GAP_EXTRA / 2             # inner face of the +X horns

# Planes (y) for the preview cross-sections
SECTIONS = {"section_usb": Y_MIN + XIAO[1] / 2, "section_btn": BTN_YS[0], "section_btn2": BTN_YS[1]}


# =============================================================================
# Helpers
# =============================================================================
def box_at(size, x0, y0, z0):
    """Box with its minimum corner at (x0, y0, z0)."""
    sx, sy, sz = size
    return cq.Workplane("XY").box(sx, sy, sz, centered=False).translate((x0, y0, z0))


def cyl(d, h, pnt, direction):
    return cq.Workplane("XY").add(
        cq.Solid.makeCylinder(d / 2, h, cq.Vector(*pnt), cq.Vector(*direction)))


def horn_positions():
    """(x_min of horn, y sign) for the four horns."""
    for sy in (+1, -1):
        for x0 in (HORN_X, -HORN_X - HORN_T):
            yield x0, sy


# =============================================================================
# Components (dummies for the fit check)
# =============================================================================
def components():
    c = {}
    c["display"] = box_at(DISP, -DISP[0] / 2, Y_MIN, DISP_Z0)
    # Middle layer
    c["xiao"] = box_at(XIAO, X_MIN, Y_MIN, LM_Z0)                  # USB-C against the 9 o'clock wall
    c["mpu"] = box_at(MPU, X_MIN, Y_TOP - MPU[1], LM_Z0)
    # Bottom layer (motor on the back plate, so the buzz reaches the wrist).
    # Battery turned to run 12-6 along the 9 o'clock wall; the strip beside it
    # holds the motor (12 o'clock end) and the perfboard (also turned).
    c["battery"] = box_at((BATT[1], BATT[0], BATT[2]), X_MIN, Y_MIN, LB_Z0)
    c["motor"] = cyl(MOTOR_D, MOTOR_T, (STRIP_X0 + STRIP_W / 2, Y_TOP - MOTOR_D / 2, LB_Z0), (0, 0, 1))
    c["perfboard"] = box_at((PERF[1], PERF[0], PERF[2]), STRIP_X0,
                            Y_TOP - MOTOR_D - 2 * CLR - PERF[0], LB_Z0)
    # Spanning both layers
    c["antenna"] = box_at(ANT, X_MIN, Y_MAX - ANT[1], ANT_Z0)       # on edge, 12 o'clock wall, full height
    for name, y in zip(("button", "button2"), BTN_YS):
        switch = box_at((BTN_DEPTH - STEM_H, BTN_W, BTN_H), BTN_X0, y - BTN_W / 2, BTN_Z - BTN_H / 2)
        stem = box_at((STEM_H, STEM, STEM), BTN_X1 - STEM_H, y - STEM / 2, BTN_Z - STEM / 2)
        c[name] = switch.union(stem)
    return c


# =============================================================================
# Case parts
# =============================================================================
def make_body():
    # Outer shell
    body = (cq.Workplane("XY").box(OUT_X, OUT_Y, BODY_H, centered=(True, True, False))
            .edges("|Z").fillet(CORNER_R)
            .faces(">Z").edges().chamfer(TOP_EDGE_CHAMFER))

    # Cavity, open at the bottom, up to the bezel
    # Inside corner radius = CLR, so a board pushed into a corner still has
    # its full clearance (a printer can't make sharp inside corners anyway).
    cavity = (cq.Workplane("XY").box(CAV_X, CAV_Y, BEZEL_Z0, centered=(True, True, False))
              .edges("|Z").fillet(CLR))
    body = body.cut(cavity)

    # Ribs that locate the display in X (the cavity below is wider). In Y it sits
    # between the 6 o'clock wall and the antenna; the ribs stop short of the antenna.
    rib_h = BEZEL_Z0 - DISP_Z0
    rib_l = Y_TOP + CAV_Y / 2
    for sx in (+1, -1) if DISP_RIB_X > 0 else ():
        x0 = DISP_POCKET_X / 2 if sx > 0 else -CAV_X / 2
        body = body.union(box_at((DISP_RIB_X + 0.01, rib_l, rib_h), x0 - (0.01 if sx > 0 else 0), -CAV_Y / 2, DISP_Z0))

    # Display window with a bevelled outer edge
    wx, wy = WIN_OFF[0], DISP_CY + WIN_OFF[1]
    straight = box_at((WIN[0], WIN[1], BEZEL + 0.2), wx - WIN[0] / 2, wy - WIN[1] / 2, BEZEL_Z0 - 0.1)
    bevel = (cq.Workplane("XY").workplane(offset=BODY_H - WIN_CHAMFER).center(wx, wy)
             .rect(WIN[0], WIN[1])
             .workplane(offset=WIN_CHAMFER + 0.01)
             .rect(WIN[0] + 2 * WIN_CHAMFER, WIN[1] + 2 * WIN_CHAMFER)
             .loft(combine=True))
    body = body.cut(straight).cut(bevel)

    # Lug horns: 45° sloped top, so they print without support (body is printed upside down)
    for x0, sy in horn_positions():
        y0 = OUT_Y / 2 - 0.5
        y1 = OUT_Y / 2 + HORN_L
        pts = [(y0, 0), (y1, 0), (y1, HORN_TIP_H), (y0, HORN_TIP_H + (y1 - y0))]
        horn = cq.Workplane("YZ").polyline(pts).close().extrude(HORN_T).translate((x0, 0, 0))
        if sy < 0:
            horn = horn.mirror("XZ")
        body = body.union(horn)

    # Spring-bar holes (blind, from the strap side of each horn)
    for x0, sy in horn_positions():
        inner_x = x0 if x0 > 0 else x0 + HORN_T
        direction = (1, 0, 0) if x0 > 0 else (-1, 0, 0)
        start_x = inner_x - 0.01 * direction[0]
        y = sy * (OUT_Y / 2 + BAR_FROM_WALL)
        body = body.cut(cyl(BAR_HOLE_D, BAR_HOLE_DEPTH + 0.01, (start_x, y, BAR_Z), direction))

    # M2 pilot holes for the back plate, up into the horns
    for x0, sy in horn_positions():
        x = x0 + HORN_T / 2
        y = sy * (OUT_Y / 2 + SCREW_FROM_WALL)
        body = body.cut(cyl(SCREW_PILOT_D, SCREW_PILOT_DEPTH, (x, y, -0.01), (0, 0, 1)))

    # USB-C cutout on the 9 o'clock wall, centred on the XIAO's connector
    usb_y = Y_MIN + XIAO[1] / 2
    usb_z = LM_Z0 + USB_Z_ABOVE_BOARD
    usb = (cq.Workplane("YZ").workplane(offset=-OUT_X / 2 - 1)
           .center(usb_y, usb_z).slot2D(USB_W, USB_H).extrude(WALL + 1.01))   # wall only, not the display rib
    body = body.cut(usb)

    # Button holes on the 3 o'clock wall
    for y in BTN_YS:
        body = body.cut(cyl(BTN_HOLE_D, WALL + 2, (CAV_X / 2 - 1, y, BTN_Z), (1, 0, 0)))
    return body


def make_back():
    plate = (cq.Workplane("XY").box(OUT_X, OUT_Y, BACK, centered=(True, True, False))
             .edges("|Z").fillet(CORNER_R).translate((0, 0, -BACK)))
    for x0, sy in horn_positions():
        y0 = OUT_Y / 2 - 1.0 if sy > 0 else -OUT_Y / 2 - HORN_L
        tab = box_at((HORN_T, HORN_L + 1.0, BACK), x0, y0, -BACK).edges("|Z").fillet(1.0)
        plate = plate.union(tab)
    for x0, sy in horn_positions():
        x = x0 + HORN_T / 2
        y = sy * (OUT_Y / 2 + SCREW_FROM_WALL)
        plate = plate.cut(cyl(SCREW_CLEAR_D, BACK + 0.2, (x, y, -BACK - 0.1), (0, 0, 1)))
    return plate


def make_button_cap(y):
    """Modelled in place: flange inside the wall, shaft through it."""
    x_flange0 = CAV_X / 2 - CAP_FLANGE_T
    flange = cyl(CAP_FLANGE_D, CAP_FLANGE_T, (x_flange0, y, BTN_Z), (1, 0, 0))
    shaft = cyl(CAP_D, WALL + CAP_PROTRUDE, (CAV_X / 2, y, BTN_Z), (1, 0, 0))
    socket = box_at((CAP_SOCKET_D + 0.01, CAP_SOCKET, CAP_SOCKET),
                    x_flange0 - 0.01, y - CAP_SOCKET / 2, BTN_Z - CAP_SOCKET / 2)
    return flange.union(shaft).cut(socket)


def make_fit_coupon(body, back, cap):
    """Small chunks of the real parts, laid out flat for a ~10-15 min print."""
    pieces = []

    # 1. Bezel corner with the window corner and the display pocket corner
    #    (printed bezel-down, exactly like the real body).
    corner = body.intersect(box_at((OUT_X / 2 + 1 - 4, OUT_Y / 2 + 1 - 4, BODY_H - DISP_Z0 + 1.5),
                                   4, -OUT_Y / 2 - 1, DISP_Z0 - 1.5))
    corner = corner.rotate((0, 0, 0), (1, 0, 0), 180)
    pieces.append(corner)

    # 2. The 9 o'clock wall around the USB-C cutout, lying flat on its outside face
    usb_y = Y_MIN + XIAO[1] / 2
    usb_z = LM_Z0 + USB_Z_ABOVE_BOARD
    usb_wall = body.intersect(box_at((WALL + 0.5, USB_W + 8, USB_H + 8),
                                     -OUT_X / 2 - 0.25, usb_y - (USB_W + 8) / 2, usb_z - (USB_H + 8) / 2))
    usb_wall = usb_wall.rotate((0, 0, 0), (0, 1, 0), 90)
    pieces.append(usb_wall)

    # 3. The 3 o'clock wall around the top button hole, flat, plus a cap
    btn_y = BTN_YS[0]
    btn_wall = body.intersect(box_at((WALL + 0.5, 14, 14), CAV_X / 2 - 0.25, btn_y - 7, BTN_Z - 7))
    btn_wall = btn_wall.rotate((0, 0, 0), (0, 1, 0), -90)
    pieces.append(btn_wall)
    pieces.append(cap.rotate((0, 0, 0), (0, 1, 0), -90))

    # 4. One lug horn with its spring-bar and screw holes, printed upside down
    #    like the body, plus the matching back-plate tab.
    x0 = HORN_X
    horn = body.intersect(box_at((HORN_T + 6, HORN_L + 4, HORN_TIP_H + HORN_L + 2),
                                 x0 - 3, OUT_Y / 2 - 3, 0))
    horn = horn.rotate((0, 0, 0), (1, 0, 0), 180)
    pieces.append(horn)
    tab = back.intersect(box_at((HORN_T + 6, HORN_L + 6, BACK + 1), x0 - 3, OUT_Y / 2 - 4, -BACK - 0.5))
    pieces.append(tab)

    # Lay the pieces out in a row, each sitting on Z = 0
    placed = []
    x_cursor = 0.0
    for p in pieces:
        bb = p.val().BoundingBox()
        p = p.translate((x_cursor - bb.xmin, -bb.ymin - bb.ylen / 2, -bb.zmin))
        x_cursor += bb.xlen + 4.0
        placed.append(p.val())
    return cq.Workplane("XY").add(cq.Compound.makeCompound(placed))


# =============================================================================
# Checks
# =============================================================================
def overlap_volume(a, b):
    try:
        common = a.val().intersect(b.val())
        volume = abs(common.Volume())
        if not math.isfinite(volume):
            raise ValueError("non-finite intersection volume")
        return volume
    except Exception as error:
        raise RuntimeError("Geometry intersection failed; fit is not validated") from error


def min_distance(a, b):
    from OCP.BRepExtrema import BRepExtrema_DistShapeShape
    d = BRepExtrema_DistShapeShape(a.val().wrapped, b.val().wrapped)
    d.Perform()
    if not d.IsDone() or not math.isfinite(d.Value()) or d.Value() < 0:
        raise RuntimeError("Geometry distance failed; fit is not validated")
    return d.Value()


def report(body, back, caps, comps):
    ok = True
    print("\nCollision / clearance check")
    print(f"  {'part':<10} {'overlap body':>13} {'overlap back':>13} {'min gap to case':>16}")
    for name, solid in comps.items():
        ob = overlap_volume(solid, body)
        oback = overlap_volume(solid, back)
        gap = min(min_distance(solid, body), min_distance(solid, back))
        flag = "" if ob < 1e-3 and oback < 1e-3 else "  <-- COLLISION"
        if flag:
            ok = False
        print(f"  {name:<10} {ob:>11.3f}mm3 {oback:>11.3f}mm3 {gap:>14.2f}mm{flag}")

    names = list(comps)
    for i in range(len(names)):
        for j in range(i + 1, len(names)):
            v = overlap_volume(comps[names[i]], comps[names[j]])
            if v > 1e-3:
                ok = False
                print(f"  COLLISION: {names[i]} overlaps {names[j]} ({v:.2f} mm3)")

    for i, (cap, sw) in enumerate(zip(caps, (comps["button"], comps["button2"]))):
        oc = overlap_volume(cap, body)
        osw = overlap_volume(cap, sw)
        print(f"  button cap {i + 1}: overlap body {oc:.3f} mm3, switch {osw:.3f} mm3 (should be 0); "
              f"gap to switch {min_distance(cap, sw):.2f} mm")
        ok = ok and oc < 1e-3 and osw < 1e-3

    print("\nPrintable solids")
    for name, wp in [("body", body), ("back", back), ("button cap", caps[0])]:
        solid = wp.val()
        valid = solid.isValid()
        vol = solid.Volume() / 1000.0  # cm3
        print(f"  {name:<11} valid={valid}  volume {vol:5.2f} cm3  (~{vol * 1.27:4.1f} g PETG / {vol * 1.24:4.1f} g PLA, solid)")
        ok = ok and valid and math.isfinite(vol) and vol > 0

    print("\nSize")
    print(f"  case {OUT_X:.1f} x {OUT_Y:.1f} mm, lug-to-lug {OUT_Y + 2 * HORN_L:.1f} mm, "
          f"thickness {BODY_H + BACK:.1f} mm (body {BODY_H:.1f} + back {BACK:.1f})")
    print(f"  layers z0: battery {LB_Z0:.1f}  xiao/mpu {LM_Z0:.1f}  "
          f"display {DISP_Z0:.1f}  bezel {BEZEL_Z0:.1f}")
    print(f"  buttons: centres {BTN_YS[0]:.2f} / {BTN_YS[1]:.2f} mm from the middle, "
          f"{BTN_YS[0] - BTN_YS[1]:.1f} mm apart")
    return ok


# =============================================================================
# Main
# =============================================================================
def on_bed(wp):
    """Centre on X/Y and sit on Z = 0, ready for the slicer."""
    bb = wp.val().BoundingBox()
    return wp.translate((-bb.center.x, -bb.center.y, -bb.zmin))


def export(wp, name, print_wp, directory):
    """STEP in the assembled position (for CAD); STL in print orientation."""
    cq.exporters.export(wp, str(directory / f"{name}.step"))
    cq.exporters.export(print_wp, str(directory / f"{name}.stl"), tolerance=0.02, angularTolerance=0.15)


def build_validated_revision(output_dir):
    """No files are exported until every fit check has succeeded."""
    body = make_body()
    back = make_back()
    caps = [make_button_cap(y) for y in BTN_YS]
    cap = caps[0]
    comps = components()

    if not report(body, back, caps, comps):
        raise RuntimeError("FIT CHECK FAILED — no printable files published")
    output_dir.mkdir(exist_ok=True)
    (output_dir / "parts").mkdir(exist_ok=True)

    export(body, "body", on_bed(body.rotate((0, 0, 0), (1, 0, 0), 180)), output_dir)   # face down, no supports
    export(back, "back", on_bed(back), output_dir)                                     # flat
    export(cap, "button_cap", on_bed(cap.rotate((0, 0, 0), (0, 1, 0), -90)), output_dir)  # flange down
    cq.exporters.export(make_fit_coupon(body, back, cap), str(output_dir / "fit_coupon.stl"),
                        tolerance=0.02, angularTolerance=0.15)

    # Individual solids for renders, plus exact cross-sections (cut here, in
    # CadQuery, so the renderer doesn't have to do boolean cuts on meshes).
    all_parts = [("body", body), ("back", back), ("cap", caps[0]), ("cap2", caps[1]), *comps.items()]
    for name, wp in all_parts:
        cq.exporters.export(wp, str(output_dir / "parts" / f"{name}.stl"), tolerance=0.05, angularTolerance=0.2)
    for tag, y_cut in SECTIONS.items():
        keep = box_at((200, 200, 200), -100, y_cut - 200, -100)   # everything at y <= y_cut
        for name, wp in all_parts:
            cut = wp.intersect(keep)
            if cut.val().Volume() > 1e-3:
                cq.exporters.export(cut, str(output_dir / "parts" / f"{tag}__{name}.stl"),
                                    tolerance=0.05, angularTolerance=0.2)

    # Assembly for Onshape
    colors = {
        "display": (0.1, 0.1, 0.1), "antenna": (0.9, 0.7, 0.1),
        "xiao": (0.2, 0.6, 0.2), "mpu": (0.6, 0.2, 0.6), "battery": (0.8, 0.5, 0.1),
        "perfboard": (0.3, 0.7, 0.4), "motor": (0.7, 0.7, 0.7), "button": (0.9, 0.2, 0.2),
        "button2": (0.9, 0.2, 0.2),
    }
    assy = cq.Assembly()
    assy.add(body, name="body", color=cq.Color(0.82, 0.82, 0.85, 0.6))
    assy.add(back, name="back", color=cq.Color(0.4, 0.4, 0.45))
    for i, c in enumerate(caps):
        assy.add(c, name=f"button_cap_{i + 1}", color=cq.Color(1.0, 0.5, 0.0))
    for name, wp in comps.items():
        assy.add(wp, name=name, color=cq.Color(*colors[name]))
    if hasattr(assy, "export"):
        assy.export(str(output_dir / "assembly.step"))
    else:  # CadQuery < 2.5
        assy.save(str(output_dir / "assembly.step"))

    files = {}
    for path in sorted(output_dir.rglob("*")):
        if path.is_file():
            data = path.read_bytes()
            files[path.relative_to(output_dir).as_posix()] = {
                "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()
            }
    manifest = {
        "validated": True,
        "generator_sha256": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        "cadquery_version": getattr(cq, "__version__", None),
        "components": sorted(comps),
        "component_dimensions_mm": {name: [solid.val().BoundingBox().xlen, solid.val().BoundingBox().ylen, solid.val().BoundingBox().zlen] for name, solid in comps.items()},
        "print_quantities": {"body": 1, "back": 1, "button_cap": 2, "fit_coupon": 1},
        "files": files,
    }
    (output_dir / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")


def publish_revision(staging, destination):
    """Publish a complete directory, retaining the prior revision for recovery."""
    staging, destination = Path(staging), Path(destination)
    if not (staging / "manifest.json").is_file():
        raise RuntimeError("Missing validated output manifest")
    manifest = json.loads((staging / "manifest.json").read_text())
    if manifest.get("validated") is not True:
        raise RuntimeError("Refusing to publish an unvalidated revision")
    previous = None
    if destination.exists():
        previous = destination.with_name(destination.name + ".previous-" + uuid.uuid4().hex[:8])
        os.replace(destination, previous)
    try:
        os.replace(staging, destination)
    except Exception:
        if previous is not None:
            os.replace(previous, destination)
        raise
    return previous


def main():
    # Stage beside the output so directory renames stay on the same filesystem.
    with tempfile.TemporaryDirectory(prefix=".case-staging-", dir=OUT_DIR.parent) as temporary:
        staging = Path(temporary) / "revision"
        build_validated_revision(staging)
        previous = publish_revision(staging, OUT_DIR)
    print(f"Fit check passed. Published validated files to {OUT_DIR}")
    if previous is not None:
        print(f"Previous files retained at {previous}")


if __name__ == "__main__":
    main()
