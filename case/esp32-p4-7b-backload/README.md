# RigDeck 7B case, loaded from the back (snap-on cover, battery door)

**Fixed 2026-12-27:** the first files (2026-12-26) were a mirror image of the case: the ports, the microSD slot,
the buttons, the power slider and the battery door were on the wrong side (Bruce's test print). Print the case body and
the cover from the files dated 2026-12-27 or later. Later the same day (Bruce's second test print): a solid
4 mm border round the battery door, no vent holes cut by it; the pillars that press the screen module no longer reach
into the case body's walls (their wide foot kept the cover from going on).

For the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B. First test prints 2026-12-27. Values marked GUESS in the .scad file
are not measured; print the two test pieces first.

- **Case body** (`rigdeck-7b-backload-body.stl`, called the front frame until 2026-12-28): the main enclosure, its four walls and a 1.6 mm lip that holds the screen's glass at the front. The screen
  goes in from the back. The body has the USB-A / USB-C slot, the microSD slot, vents, and a track for the power
  slider. BOOT and RESET are two push buttons in the end wall, set 4.39 mm and 9.07 mm from the board's top edge
  (Waveshare's drawing): each is a tongue cut free on three sides, with a nub inside that presses the board's button.
- **Back cover** (`rigdeck-7b-backload-cover-*.stl`): snaps onto the case body with six tabs, no screws. Four posts press
  the screen module forward at its mounting points. A screw can still go through each post if you want it tighter.
  The cover has the speaker pocket and grille, vents, a keyhole for a wall hook (slotted both ways, so the case hangs
  either edge up: the screen can be turned in Settings, Orientation), and your callsign along both long edges, one
  turned each way, so one reads upright whichever edge is up.
- **Battery door** (`rigdeck-7b-backload-door.stl`): over the battery pocket (LP103665, 65 x 36 x 10 mm). A tongue at
  one end goes under the cover, and a latch at the other end clicks under the opening's edge. Lift it at the finger
  notch to change the battery without taking the cover off.
- **Battery box** (part of the back cover, 2026-12-29): the pocket's walls are 14 mm tall (6 mm before), with three bars
  across the side toward the display, so the battery cannot drop onto the back of the board. A 14 mm wide slot in one
  end wall, open toward the board, lets the battery's wires and plug through. From the bars to the door is 13 mm, for a
  10 mm battery: put soft foam, up to 3 mm, between the battery and the door. Not yet printed.
- **Power slider** (`rigdeck-7b-backload-slider.stl`): the same slider as the deep shell's. Fit it before the screen
  goes in: knob (the end with three ridges) out through the slot in the USB wall, prongs toward the board, then press
  the plate straight in until both rails' sloped lips snap over its edges. Set it to the board switch's position
  before the board goes in, so the switch lever sits between the prongs. (Case bodies printed before 2026-12-27 have
  square lips the plate cannot pass: shave one lip with a knife.)

`rigdeck-7b-backload-cover-set-*.stl` puts the cover, the door and the slider on one plate.

Fit check: set `part = "fit_check"` in the `.scad` and preview it (F5): the case body, the cover, the door and the
slider in its track, in color, cut through the slider (`fit_cut = false` shows the whole case). `part = "in_place"`
shows it assembled with the cover and door see-through. The back cover's post by the power switch has a notch, 0.5 mm
clear of the slider's track (2026-12-28: it came down 2.6 mm onto the track's upper rail and the slider plate).

Test pieces: `test_usb_end` (the case body's USB end: port slots and the slider track) and `test_corner` (a front corner:
how the glass sits under the lip), and `test_batt` (the battery box alone, to try the battery and the door in).

Print: the case body on its front face, the cover and the door on their outer faces. The bars of the battery box are
40 mm bridges. No supports are needed, except
possibly the port slots' tops.

Made from the measurements of the deep back shell in [../esp32-p4-7b-deep-shell-power](../esp32-p4-7b-deep-shell-power), a remix of
Bruce's "Deep Back Shell for Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (RigDeck)" (Printables 1941809, CC BY 4.0).
This case is CC BY 4.0 as well. Font: Audiowide (OFL).

To change the callsign, set `callsign` in `rigdeck-7b-backload.scad` (`""` for none) and export with `part = "cover"`
or `"cover_set"`.
