# Case for the Waveshare ESP32-P4-WIFI6-DEV-KIT (headless RigDeck)

A two-part 3D-printed case for the [ESP32-P4-WIFI6-DEV-KIT](https://docs.waveshare.com/ESP32-P4-WIFI6-DEV-KIT)
(Waveshare SKU 32054), the 85 x 56.5 mm board with four USB-A ports.

![Preview](preview.png)

**Not yet test-fitted on a board.** The positions come from Waveshare's dimension drawing and 3D model of the
board (2025-11-12); every component was checked against the case in that model. Please report a fit problem.

## Files

| File | What |
|---|---|
| `rigdeck-p4kit-base.stl` | Base: floor, walls with the port openings, four standoffs with pins. Prints floor down. |
| `rigdeck-p4kit-lid-plain.stl` | Lid without lettering. Prints top face down. |
| `rigdeck-p4kit-lid-AC9HP.stl` | Lid with a callsign engraved in Audiowide (example). Prints top face down. |
| `rigdeck-p4kit-both.stl`, `rigdeck-p4kit-both-plain.stl` | Base and lid on one plate (with / without the callsign). |
| `rigdeck-p4kit-test_lid.stl` | Fit test: the SD end of the lid with two snap tabs, to try on the base. |
| `rigdeck-p4kit-case.scad` | OpenSCAD source; `part` = `base`, `lid`, `both`, `test_lid` or `in_place` (assembled). |
| `Audiowide-Regular.ttf` | The callsign font (SIL Open Font License), used by the `.scad` file. |

Your own callsign: [wrmichael.github.io/RigDeck/case](https://wrmichael.github.io/RigDeck/case/) makes the STL or
`.scad` file, or set `callsign` in the `.scad` file (`""` for none). A long callsign is drawn smaller to fit.

Outside size 90.3 x 62.4 x 26.6 mm. The STL files are already in print orientation; no supports are needed.

## What it has

- Base: the board on four standoffs, 4 mm above the floor, with a pin through each of the board's mounting holes;
  vent slots in the floor.
- Ethernet end: openings for the RJ45 and both stacked USB-A ports (notches open at the top, so the board drops in;
  tabs on the lid close them).
- Long side: both USB-C ports (room for the plug's moulding), the 3.5 mm audio jack, a window for the power LED.
- Other end: the microSD slot (room for a fingertip) and pin holes for the BOOT and RST buttons.
- Lid: snaps on, no screws: four tabs with a bead click into a groove inside the long walls (as the NANO case).
  Four posts under the lid press the board down onto its pins when the lid is on. Two rows of vent slots, a locating
  lip at the SD end, and the callsign engraved 0.6 mm deep. To open it, lift one long side.

The board has no room for clips at its sides (0.5 to 0.8 mm from the walls), so the lid holds it down.

## Printing and assembly

- PETG or PLA, 0.2 mm layers. For coloured letters, change filament after the lid's first 0.6 mm (3 layers at
  0.2 mm): the engraved letters then show the second colour.
- Set the USB jumper on the board (direct port or the three hub ports) before closing the case.
- Put the board on the pins, then press the lid on until all four tabs click.
- The pins' size (`pin_d`, 2.3 mm) is an estimate. The snap is the NANO case's, which works on a printed case.

## Earlier version

Before 2026-12-27 this case was made by a Python script (`make_case.py`, in the repository's history) and closed
with four M2.5 x 20 mm screws through the lid and the board.
