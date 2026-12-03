# Case for the Waveshare ESP32-P4-WIFI6-DEV-KIT (headless RigDeck)

A two-part 3D-printed case for the [ESP32-P4-WIFI6-DEV-KIT](https://docs.waveshare.com/ESP32-P4-WIFI6-DEV-KIT)
(Waveshare SKU 32054), the 85 x 56.5 mm board with four USB-A ports.

![Preview](preview.png)

**Not yet test-fitted on a board.** The positions come from Waveshare's dimension drawing and 3D model of the
board (2025-11-12); every component was checked against the case in that model. Please report a fit problem.

## Files

| File | What |
|---|---|
| `rigdeck-p4kit-base.stl` | Base: floor, walls with the port openings, four standoffs. Prints floor down. |
| `rigdeck-p4kit-lid-plain.stl` | Lid without lettering. Prints face down. |
| `rigdeck-p4kit-lid-AC9HP.stl` | Lid with a callsign engraved in Audiowide (example). Prints face down. |
| `make_case.py` | Makes both parts; a lid with your own callsign: `python3 make_case.py N0CALL` |

Outside size 90.3 x 62.4 x 26.6 mm. Both STL files are already in print orientation; no supports are needed.

## What it has

- Base: the board on four standoffs, 4 mm above the floor; vent slots in the floor.
- Ethernet end: openings for the RJ45 and both stacked USB-A ports (notches open at the top, so the board drops in;
  tabs on the lid close them).
- Long side: both USB-C ports (room for the plug's moulding), the 3.5 mm audio jack, a window for the power LED.
- Other end: the microSD slot (room for a fingertip) and pin holes for the BOOT and RST buttons.
- Lid: two rows of vent slots, a locating lip on three sides, four posts that press the board down, and the
  callsign engraved 0.6 mm deep (61 x 11 mm for five characters).

## Printing and assembly

- PETG or PLA, 0.2 mm layers. For coloured letters, change filament after the lid's first 0.6 mm (3 layers at
  0.2 mm): the engraved letters then show the second colour.
- Set the USB jumper on the board (direct port or the three hub ports) before closing the case.
- Four **M2.5 x 20 mm** pan-head screws go through the lid, the board and into the standoffs (2.2 mm pilot holes:
  the screws cut their own thread).

## Making your own lid

`make_case.py` needs Python 3 with numpy and Pillow. It uses the Audiowide font in `logo/` (SIL Open Font
License) unless another font file is given: `python3 make_case.py N0CALL path/to/font.ttf`. `-` makes the plain lid.
