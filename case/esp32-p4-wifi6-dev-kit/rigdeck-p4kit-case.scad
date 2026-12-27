// RigDeck case for the Waveshare ESP32-P4-WIFI6-DEV-KIT (headless RigDeck), two parts: base and lid, no screws.
// The lid snaps on (four tabs with a bead that click into a groove inside the long walls); the board sits on four
// standoffs with a pin through each mounting hole, and four posts under the lid press it down when the lid is on.
// Positions from Waveshare's dimension drawing and 3D model of the board (2025-11-12), as in make_case.py (the
// earlier version of this case, with four M2.5 screws). Board frame: corner (0,0), board top z = 0, x along the
// 85 mm edge (Ethernet / USB-A end at x = 85), y = 0 at the USB-C edge.

use <Audiowide-Regular.ttf>   // font file next to this file (OFL)
callsign = "AC9HP";    // engraved 0.6 mm into the lid's top in Audiowide ("" = none)
call_h = 11;
call_w = 70;           // widest the callsign may be (mm): a longer one is drawn smaller
aw_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-";
aw_w = [11.25, 10.88, 10.12, 11.0, 10.25, 9.88, 11.12, 11.38, 3.62, 9.88, 11.0, 9.88, 12.88, 11.38, 11.62, 11.0, 11.62,
        11.12, 10.62, 9.88, 11.25, 10.75, 13.62, 10.75, 10.62, 9.75, 12.5, 4.75, 10.25, 9.75, 10.5, 10.25, 10.12, 8.75,
        10.12, 10.12, 7.12, 7.75];
function aw_one(c) = let(k = search(c, aw_chars)) (len(k) > 0 && is_num(k[0])) ? aw_w[k[0]] : 13.6;
function aw_width(s, i = 0) = i >= len(s) ? 0 : aw_one(s[i]) + aw_width(s, i + 1);
part = "base";         // "base", "lid", "both" (one plate), "test_lid" (one end of the lid, to try the snap)

W = 2.0;                                        // wall thickness
XI0 = -0.8; XI1 = 85.5; YI0 = -1.4; YI1 = 57.0; // inner cavity (board 0..85 x 0..56.5; parts stick out to -0.29, 86.89, -0.95)
XO0 = XI0 - W; XO1 = XI1 + W; YO0 = YI0 - W; YO1 = YI1 + W;
FLOOR_TOP = -5.6; FLOOR_BOT = -7.6;             // standoffs 4 mm: board bottom at -1.6; parts under the board reach -4.05
WALL_TOP = 17.0;                                // tallest part (USB-A) 16.0
LID_TOP = 19.0;
HOLES = [[3.5, 3.5], [61.5, 3.5], [3.5, 52.5], [61.5, 52.5]];
board_t = 1.6;
pin_d   = 2.3;          // GUESS: pins through the mounting holes (the holes take M2.5 screws: about 2.7 mm)
// snap: as the NANO case (printed and working, 2026-12-27)
snap_z = 2.0;           // groove centre below the rim
snap_d = 0.6;           // groove depth / bead height
tab_t  = 1.4;           // tab thickness (it flexes)
tab_l  = 18;            // tab length along the wall
tab_h  = snap_z + 1.6;  // tab height below the lid plate
fit    = 0.25;          // clearance between the tabs / lips and the walls
tabs   = [[20, 0], [64, 0], [20, 1], [64, 1]];   // x centre, side (0: USB-C side, 1: header side)
$fn = 48;

module box(x0, x1, y0, y1, z0, z1) translate([x0, y0, z0]) cube([x1 - x0, y1 - y0, z1 - z0]);

module base() {
    difference() {
        box(XO0, XO1, YO0, YO1, FLOOR_BOT, WALL_TOP);
        box(XI0, XI1, YI0, YI1, FLOOR_TOP, WALL_TOP + 1);
        // Ethernet end (x = 85.5 .. 87.5): RJ45, two stacked USB-A (open to the top: the lid closes them)
        box(XI1 - 0.1, XO1 + 0.1, 37.35, 54.25, -0.4, WALL_TOP + 1);
        box(XI1 - 0.1, XO1 + 0.1, 19.05, 35.05, -0.4, WALL_TOP + 1);
        box(XI1 - 0.1, XO1 + 0.1, 1.05, 17.05, -0.4, WALL_TOP + 1);
        // long side (y = -3.4 .. -1.4): USB-C x2 (room for the plug's moulding), power LED, audio jack
        for (c = [11.41, 27.21]) box(c - 6.25, c + 6.25, YO0 - 0.1, YI0 + 0.1, 1.17 - 3.5, 1.17 + 3.5);
        box(18.5, 20.5, YO0 - 0.1, YI0 + 0.1, -0.6, 1.4);
        box(49.6, 57.6, YO0 - 0.1, YI0 + 0.1, -1.1, 5.9);
        // SD end (x = -2.8 .. -0.8): microSD slot under the board with room for a finger, BOOT and RST pin holes
        box(XO0 - 0.1, XI0 + 0.1, 21.5, 35.8, -4.6, -0.6);
        box(XO0 - 0.1, XI0 + 0.1, 7.68, 10.68, -0.1, 2.9);
        box(XO0 - 0.1, XI0 + 0.1, 13.28, 16.28, -0.1, 2.9);
        // floor vents
        for (i = [0 : 7]) box(20.0, 58.0, 12.0 + i * 4.4, 13.8 + i * 4.4, FLOOR_BOT - 0.1, FLOOR_TOP + 0.1);
        // snap groove inside the long walls, under each tab
        for (t = tabs) box(t[0] - tab_l / 2 - 1, t[0] + tab_l / 2 + 1, t[1] ? YI1 - 0.01 : YI0 - snap_d,
                           t[1] ? YI1 + snap_d : YI0 + 0.01, WALL_TOP - snap_z - 0.6, WALL_TOP - snap_z + 0.6);
    }
    for (h = HOLES) translate([h[0], h[1], FLOOR_TOP - 0.3]) {
        cylinder(h = -1.6 - FLOOR_TOP + 0.3, r = 2.75);                      // standoff, board bottom at -1.6
        translate([0, 0, -1.6 - FLOOR_TOP + 0.29]) {                         // pin through the board's hole
            cylinder(h = board_t + 0.31, d = pin_d);
            translate([0, 0, board_t + 0.3]) cylinder(h = 0.8, d1 = pin_d, d2 = pin_d - 1.0);
        }
    }
}

// the lid where it sits on the base (z from WALL_TOP up); lid_print() turns it over for printing
module lid_in_place() {
    G = fit; LIP = 2.5; T = 1.6;
    difference() {
        union() {
            box(XO0, XO1, YO0, YO1, WALL_TOP, LID_TOP);
            box(XI0 + G, XI0 + G + T, YI0 + G + tab_t + 1, YI1 - G - tab_t - 1, WALL_TOP - LIP, WALL_TOP + 0.01);  // locating lip, SD end
            // tabs with a bead on the outside, at the groove's height
            for (t = tabs) {
                y0 = t[1] ? YI1 - G - tab_t : YI0 + G;
                box(t[0] - tab_l / 2, t[0] + tab_l / 2, y0, y0 + tab_t, WALL_TOP - tab_h, WALL_TOP + 0.01);
                yb = t[1] ? YI1 - G : YI0 + G - snap_d;
                box(t[0] - tab_l / 2 + 1, t[0] + tab_l / 2 - 1, yb, yb + snap_d, WALL_TOP - snap_z - 0.5, WALL_TOP - snap_z + 0.5);
            }
            // close the notches above the RJ45 and each USB-A stack
            box(XI1, XO1, 37.55, 54.05, 13.85, WALL_TOP + 0.01);
            box(XI1, XO1, 19.25, 34.85, 16.4, WALL_TOP + 0.01);
            box(XI1, XO1, 1.25, 16.85, 16.4, WALL_TOP + 0.01);
            // posts that press the board down at its holes
            for (h = HOLES) translate([h[0], h[1], 0]) cylinder(h = WALL_TOP + 0.01, r = 2.75);
        }
        for (h = HOLES) translate([h[0], h[1], -0.01]) cylinder(h = 1.6, d = pin_d + 0.6);   // room for the pin's tip
        // vents: two rows of slots above the processor area, leaving the middle for the callsign
        for (i = [0 : 9]) {
            box(10.0 + i * 5.0, 12.0 + i * 5.0, 40.0, 49.0, WALL_TOP - 0.1, LID_TOP + 0.1);
            box(10.0 + i * 5.0, 12.0 + i * 5.0, 7.5, 13.5, WALL_TOP - 0.1, LID_TOP + 0.1);
        }
        if (callsign != "") translate([(XO0 + XO1) / 2, 26.75, LID_TOP - 0.6])
            linear_extrude(0.7) text(callsign, size = min(call_h, call_w * 10 / max(1, aw_width(callsign))),
                                     font = "Audiowide", halign = "center", valign = "center");
    }
}
module lid_print() translate([0, YO0 + YO1, LID_TOP]) rotate([180, 0, 0]) lid_in_place();   // top face on the bed

if (part == "base") translate([0, 0, -FLOOR_BOT]) base();
else if (part == "lid") lid_print();
else if (part == "both") { translate([0, 0, -FLOOR_BOT]) base(); translate([0, YO1 - YO0 + 10, 0]) lid_print(); }
else if (part == "in_place") { base(); %lid_in_place(); }   // assembled, to look at
else if (part == "test_lid")   // the SD end of the lid with two tabs, to try the snap on the base
    intersection() { lid_print(); translate([XO0 - 1, YO0 - 10, -1]) cube([33, YO1 - YO0 + 20, 30]); }
