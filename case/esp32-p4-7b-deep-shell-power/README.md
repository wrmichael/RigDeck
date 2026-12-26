# Deep back shell with a power switch opening, for the ESP32-P4-WIFI6-Touch-LCD-7B

Remix of [Deep Back Shell for Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (RigDeck)](https://www.printables.com/model/1941809)
by Bruce, CC BY 4.0. This remix is CC BY 4.0 as well.

![Preview](preview.png)

Changes from the original:
- An opening in the USB wall for the board's own power switch, below the USB-C ports.
- Sturdier screw posts (one snapped off at its base): 12 mm instead of 10 mm, widening to 18 mm at the floor,
  with four braces.

**Not yet printed.** The position of the power switch opening is an estimate (`pwr_y`, `pwr_z` in the `.scad`
file). Print `rigdeck-7b-back-shell-deep-pwr-test.stl` (only the USB end) first and move the opening to suit.

| File | What |
|---|---|
| `rigdeck-7b-back-shell-deep-pwr-test.stl` | Fit test: the USB end only. |
| `rigdeck-7b-back-shell-deep-pwr.stl` | The whole shell. |
| `rigdeck-back-shell-deep-pwr.scad` | OpenSCAD source (`test_piece = true` makes the fit-test piece). |
