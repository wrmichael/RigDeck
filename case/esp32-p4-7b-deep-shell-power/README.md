# Deep back shell with a power switch slider, for the ESP32-P4-WIFI6-Touch-LCD-7B

Remix of [Deep Back Shell for Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (RigDeck)](https://www.printables.com/model/1941809)
by Bruce, CC BY 4.0. This remix is CC BY 4.0 as well.

![Back](preview.png)

Changes from the original:
- A slider for the board's own power switch (top-right corner of the board, 10.68 mm from its top edge, on the
  USB side). The slider is a separate part: a plate that runs in a track on the inside of the wall, a ridged nub
  that comes out through a slot in the wall, and a riser with a fork that reaches in to the switch's lever.
  Slide it into the track from one end before the board goes in.
- Sturdier screw posts (one snapped off at its base): 12 mm instead of 10 mm, widening to 18 mm at the floor,
  with four braces.
- AC9HP engraved 0.6 mm deep in Audiowide on the back. Your own callsign: [wrmichael.github.io/RigDeck/case](https://wrmichael.github.io/RigDeck/case/) makes the STL or `.scad` file, or set `callsign` in the `.scad` file
  (`""` for none). A long callsign is drawn smaller to fit (`call_w`).

![Slider](preview-slider.png)

**Not yet printed.** The switch's height in the case, its lever size and travel, and how far the riser must
reach in are estimates (`pwr_z`, `sw_travel`, `sw_reach`, `sw_lever` in the `.scad` file). Print the fit-test
piece and the slider first.

| File | What |
|---|---|
| `rigdeck-7b-back-shell-deep-pwr-test.stl` | Fit test: the USB end only (slot and track). |
| `rigdeck-7b-power-slider.stl` | The slider. Prints on its long edge. |
| `rigdeck-7b-back-shell-deep-pwr.stl` | The whole shell. |
| `rigdeck-7b-back-shell-deep-pwr-plain.stl` | The whole shell without a callsign. |
| `rigdeck-7b-back-shell-deep-pwr-with-slider.stl` | The shell and the slider on one plate. |
| `rigdeck-7b-back-shell-deep-pwr-with-slider-plain.stl` | The same, without a callsign. |
| `rigdeck-back-shell-deep-pwr.scad` | OpenSCAD source (`test_piece = true`: fit-test piece; `part = "slider"`: the slider; `part = "both"`: shell and slider on one plate). |
| `Audiowide-Regular.ttf` | The callsign font (SIL Open Font License), used by the `.scad` file. |
