# Case for the Waveshare ESP32-P4-NANO, with a small speaker

A two-part 3D-printed case for the [ESP32-P4-NANO](https://docs.waveshare.com/ESP32-P4-NANO) (50 x 50 mm, ESP32-C6
Wi-Fi): the board and a small speaker side by side in the base, and a flat lid that snaps on (no screws).

| Base | Lid |
|---|---|
| ![Base](preview-base.png) | ![Lid](preview-lid.png) |

Outside about 90 x 55 x 31 mm with the lid on (the first version was 126 x 55 x 49).

**Second version, printed 2026-12-27: it works.** The board size and mounting holes come from Waveshare's dimension drawing. The
first print (2026-12-26) showed the USB-A port stands on its side (its opening is now 15 mm high) and that 1.5 mm of
wall over the RJ45 bowed (now 4 mm). Estimates, marked GUESS in the `.scad` file: the speaker's size (27 x 21 mm,
about 5.5 mm thick, from a photo of the second print, where the first guess of 28 x 40 mm left it loose: measure yours
and set `spk` and `spk_t`), the BOOT / RESET slot positions, the PCB thickness. Print the two
test pieces first: they also show whether the snap is too tight or too loose (`snap_d`, `fit`).

| File | What |
|---|---|
| `rigdeck-nano-case-test_base.stl` | Fit test: the board end of the base (posts, all port openings, snap groove). |
| `rigdeck-nano-case-test_lid.stl` | Fit test: one end of the lid with two snap tabs. |
| `rigdeck-nano-case-base.stl` | Base. Prints floor down. |
| `rigdeck-nano-case-lid.stl` | Lid. Prints top face down, tabs up. |
| `rigdeck-nano-case-both.stl` | Base and lid on one plate, 10 mm apart, both on the bed. |
| `rigdeck-nano-case-lid-plain.stl` | Lid without a callsign. |
| `rigdeck-nano-case-both-plain.stl` | Base and lid on one plate, lid without a callsign. |
| `rigdeck-nano-case.scad` | OpenSCAD source; `part` = `base`, `lid`, `both`, `test_base` or `test_lid`. |
| `Audiowide-Regular.ttf` | The callsign font (SIL Open Font License), used by the `.scad` file. |

- Base: the board on four 5 mm posts, snapped in with no screws: a pin on each post goes through the board's
  mounting hole, two lips on the west wall hold one edge and two clips the other. Put the board in west edge first,
  under the lips, then press the other edge down until the clips click over it; to take it out, push the clips
  toward the speaker. Not yet printed: the pins' size (`pin_d`, 2.3 mm) and the clips are estimates.
  `board_hold = "screws"` in the `.scad` file gives the posts for four M2.5 self-tapping screws instead. USB-C wall: USB-C above the board, two slots for
  a pin to press BOOT and RESET, the microSD slot below the board. Other long side: RJ45 and USB-A.
- Speaker: lies face down in a pocket beside the board, over a hex grille in the floor. Stick four rubber feet (up to 10 mm across) on the
  round marks under the corners: they lift the case so the sound gets out. (Until 2026-12-28 the feet were printed on the
  floor; then only the feet touched the bed and the floor printed rough, even with supports. Now the floor lies on the
  bed and needs no supports. `feet_h` in the `.scad` file brings the printed feet back.) Two clips in the middle of the pocket's long sides flex out and click over its top edge
  (added 2026-12-27; not yet printed: try `rigdeck-nano-case-test_speaker.stl` first). A notch in the pocket wall
  for the lead to the board's speaker header.
- Lid: snaps on with four tabs that click into a groove inside the long walls; vent slots over the board; AC9HP
  engraved 0.6 mm deep in Audiowide. Your own callsign: [wrmichael.github.io/RigDeck/case](https://wrmichael.github.io/RigDeck/case/) makes the STL or `.scad` file, or set `callsign` in the `.scad` file (`""` for none). A long callsign is drawn smaller to fit (`call_w`).
  To open it, lift one long side.
