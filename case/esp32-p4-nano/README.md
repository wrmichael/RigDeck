# Case for the Waveshare ESP32-P4-NANO, with room for a speaker

A two-part 3D-printed case for the [ESP32-P4-NANO](https://docs.waveshare.com/ESP32-P4-NANO) (50 x 50 mm, ESP32-C6
Wi-Fi) with a speaker pocket and grille in the lid.

| Base | Lid (upside down, as it prints) |
|---|---|
| ![Base](preview-base.png) | ![Lid](preview-lid.png) |

**First print (2026-12-26) and the changes from it:** the USB-A port stands on its side, so its opening is now 15 mm
high (it was 7 mm); the wall over the RJ45 and USB-A is 4 mm thick instead of 1.5 mm (it bowed); slots in the USB-C
wall reach the BOOT and RESET buttons with a pin. Not yet printed again.

**Before the first print:** The board size and mounting holes come from Waveshare's dimension drawing
(50 x 50 mm, holes 45.1 x 45.09 mm apart, 2.45 mm from the edges). The port positions along the edges, their
heights, the hole size and the speaker size are estimates (marked GUESS at the top of the `.scad` file). Print
the two test pieces first.

| File | What |
|---|---|
| `rigdeck-nano-case-test_base.stl` | Fit test: the board end of the base (posts, all port openings). |
| `rigdeck-nano-case-test_lid.stl` | Fit test: one end of the lid (grille, speaker rib, screw post). |
| `rigdeck-nano-case-base.stl` | Base. Prints floor down. |
| `rigdeck-nano-case-lid.stl` | Lid. Prints top face down. |
| `Audiowide-Regular.ttf` | The callsign font (SIL Open Font License), used by the `.scad` file. |
| `rigdeck-nano-case.scad` | OpenSCAD source; `part` = `base`, `lid`, `both`, `test_base` or `test_lid`. |

Outside about 126 x 55 x 49 mm.

- Base: the board on four 5 mm posts (M2.5 self-tapping screws). One long side: USB-C above the board, the
  microSD slot below it. Other long side: RJ45 and USB-A. Vent slots beside the board.
- Lid: a pocket for a 100 x 45 x 21 mm speaker (the 8 ohm 2 W one that comes with the 7B board) behind a hex
  grille, a locating lip, a notch for the speaker lead.
- Two M3 screws (about 30 mm, self-tapping) at the ends, through the lid's posts into the base's.
- BOOT and RESET: through two slots in the USB-C wall, with a pin (positions from the drawing, not yet printed).
- AC9HP engraved 0.6 mm deep in Audiowide on the end wall of the base. Your own callsign: set `callsign` in the
  `.scad` file (`""` for none) and export the base again.

![Callsign](preview-callsign.png)
