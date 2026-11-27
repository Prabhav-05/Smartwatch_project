# Smartwatch case

Parametric case model in CadQuery. `watch_case.py` builds every part, checks
that no component collides with the case, and exports print and CAD files to
`out/`. `render_previews.py` makes PNG views in `out/renders/`.

- **Size:** 46.7 × 44.5 mm, 18.3 mm thick, 57.5 mm lug to lug.
- **Layers:**
  - Display.
  - XIAO + MPU.
  - Battery (turned 12-to-6 along the 9 o'clock wall), then a strip with the motor and the motor perfboard.
  - The two buttons span the two lower layers.
  - The 40 × 15 mm antenna stands on edge along the 12 o'clock wall, full height, unfolded.
- **Two buttons** on the 3 o'clock side, one in each corner:
  - Top: press = next page, hold = the page's action.
  - Bottom: press = previous page, hold = back to the clock (on Music: next track).
- **No RTC board.** The phone keeps the time (see `firmware/smartwatch/clock.h`); that freed a whole layer.

```
python watch_case.py        # build + fit check (needs: pip install cadquery)
python render_previews.py   # optional PNGs (needs OpenSCAD)
```

To change a size, edit the parameters at the top of `watch_case.py` and re-run.

## Files in `out/`

**To print, hand over only the four `.stl` files.**
- They are already in print orientation and sit on the bed: import them and slice, no rotating.
- The `.step` files are for CAD.
- `assembly.step` also contains placeholder blocks for the electronics. Don't print it.

| File | What it's for |
|---|---|
| `fit_coupon.stl` | Test pieces: print first |
| `body.stl` | One-piece body and bezel, face down |
| `back.stl` | Back plate, flat |
| `button_cap.stl` | Push-button cap, flange down: **print 2** |
| `body.step`, `back.step`, `button_cap.step` | The same parts for CAD, in their assembled positions |
| `assembly.step` | Open in Onshape: the case plus a coloured block for every component |

## Check it in Onshape before printing

1. **Import:** Create a document, then use **Import** with `out/assembly.step`. You get a Part Studio and an Assembly with every part in place.
2. **Measure:** Use the **Measure** tool to check gaps, and **Section view** to look inside.
3. **Compare against your real parts:**
   - Where the screen window sits over your display's visible area.
   - The USB-C slot against the XIAO's connector.
   - Both buttons against your switches.
   - The strap width between the lugs.

## Print settings (FDM)

- **Material:** PETG if possible. PLA softens around 55–60 °C, so a watch left in the sun or a hot car can warp.
- **Basics:** 0.4 mm nozzle, 0.2 mm layers, 3 perimeters, 20–30 % infill, **no supports**.
- **Orientation:** keep every STL exactly as exported.
  - Body: face (bezel) **down** on the bed.
  - Back plate: flat.
  - Button caps (2): flange down.
- **Order on the day:**
  1. Print `fit_coupon.stl` first (about 15 min).
  2. Check it:
     - Does the display corner drop into the pocket?
     - Does a USB-C cable plug pass through the slot?
     - Does the button cap slide freely in its hole?
     - Does a switch's square tip drop into the socket on the back of the cap?
     - Does an M2 screw bite into the lug?
     - Does a spring bar click into the lug hole?
  3. If something is off, change one parameter, re-export, then print the real parts.

## Hardware

- **Screws:** 4 × M2 × 6 mm, self-tapping or machine screws. They cut their own thread in the 1.6 mm pilot holes.
- **Spring bars:** 2 × 22 mm (usually included with a strap).
- **Fixing parts in place:** double-sided foam tape and/or hot glue. Every part sits in a pocket with 0.5 mm of play; nothing is a press-fit.

## Assembly order

1. Fit both button caps from the inside. Push each switch's square tip into the socket on the back of its cap, then glue the switch in place: one in the 12 o'clock corner (top) and one in the 6 o'clock corner (bottom).
   - Keep glue off the cap so it can still move.
   - Wire the top switch between D10 (GPIO10) and GND.
   - Wire the bottom switch between D0 (GPIO2, deep-sleep wake) and GND.
2. Stick the antenna on its edge along the inside of the 12 o'clock wall, from the back up to the bezel.
   - Don't fold or crease it: that can crack the trace and detune it.
   - Keep the cable end toward 9 o'clock (the XIAO side).
3. Drop the display in from the back, face down onto the bezel.
4. Add the XIAO (USB-C pushed against the 9 o'clock slot) and the MPU beside it, with foam tape between layers.
5. Lay the battery along the 9 o'clock wall. Put the coin motor (12 o'clock end) and the motor perfboard in the strip between the battery and the switches. The motor rests on the back plate so you feel the buzz on your wrist.
6. Screw on the back plate.

## Sizes

Every component size in `watch_case.py` is measured from the real parts.
- **Display:** 34 mm wide (along the 128 pixels) × 38 mm tall, with the 9 mm connector strip at 6 o'clock.
  - The window comes from the measured glass margins (`GLASS_TOP`, `GLASS_SIDE`, `GLASS_BOTTOM` = 0.4 / 0.15 / 9 mm).
  - It stays `WIN_INSET` (0.5 mm) inside the glass edge, so no PCB shows even if the display sits off-centre in its pocket.
- **Antenna:** 40 × 15 mm.
- **Switches:** 10 × 10 × 8 mm, with a 3.5 mm square tip standing 3 mm proud of the body. The cap's 3.9 mm socket fits over it.
- **Coin motor:** 10 × 3 mm.
- **Motor perfboard:** 16 × 11 mm. Lay the 2N2222 and the diode flat.
- **Strap:** 22 mm.


## Validated output revisions

The generator now treats failed geometry operations as failed validation. It
exports into a staging directory only after every collision/clearance check
passes, writes `manifest.json` with source/output hashes, and publishes the
complete revision. The previous `out/` is retained as `out.previous-<id>` for
recovery. Failed checks/exports leave the current print files untouched.
The source must be rebuilt and physically checked before printing; no existing
CAD files were regenerated merely by installing this validation change.
