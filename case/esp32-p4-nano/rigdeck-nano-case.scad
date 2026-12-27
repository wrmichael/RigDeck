// RigDeck case for the Waveshare ESP32-P4-NANO (50 x 50 mm, ESP32-C6 Wi-Fi) with room for a speaker.
// Two parts: the base (board on four posts, port openings) and the lid (speaker pocket with a grille).
// Board measurements from Waveshare's dimension drawing (2026-12-26). Values marked GUESS are not on the
// drawing: check them with the fit-test parts first (part = "test_base" / "test_lid").
//
// Board coordinates (as the drawing's front view): bx 0..50 left to right, by 0..50 top to bottom;
// top edge = USB-C, bottom edge = RJ45 + USB-A. In the case the board's top edge faces the +Y ("north") wall.

use <Audiowide-Regular.ttf>   // font file next to this file (OFL)
callsign = "AC9HP";    // engraved 0.6 mm into the base end wall beside the vents, Audiowide ("" = none)
call_h = 9;
part = "base";          // "base", "lid", "both" (side by side), "test_base" (port walls only), "test_lid"

// ---------------- board ----------------
board     = 50;         // square
board_t   = 1.6;        // GUESS: PCB thickness
hole_off  = 2.45;       // hole centres from the edges (drawing)
hole_d    = 2.5;        // GUESS: mounting hole size; posts take an M2.5 self-tapping screw (2.1 mm pilot)
pilot_d   = 2.1;
post_h    = 5;          // board bottom above the floor (microSD socket and parts underneath)
post_d    = 6;

// ports, in board coordinates (x along the edge, from the left), heights above the board's top face
usbc   = [20.52, 29.48, 3.4];       // drawing: 20.52 from each side; height GUESS 3.4
rj45   = [5.5, 22.5, 13.6];         // GUESS from the drawing's picture: x 5.5..22.5, standard RJ45 13.6 high
usba   = [23.3, 30.3, 15.0];        // x 23.3..30.3 from the drawing; it stands on its side (tongue upright, first print 2026-12-26), about 14.5 high
btn    = [35.5, 41.3];              // BOOT and RESET push from the board's top edge (5.80 apart on the drawing; first print: no way in)
btn_slot = [5, 3];                  // slot size for a pin (width along the wall, height)
sd     = [6.51, 21.0, 2.2];         // underside; drawing's back view (mirrored): 6.51 from the edge = front x 6.51..21; height GUESS
port_m = 1.0;                       // clearance round each port opening

// ---------------- speaker (in the lid, facing the lid's top) ----------------
spk_l = 100; spk_w = 45; spk_d = 21;   // GUESS: the 45 x 100 mm speaker that comes with the 7B board
                                      // (Waveshare gives only "8 ohm 2 W" for the NANO's): measure yours

// ---------------- case ----------------
wall    = 2;
floor_t = 2;
gap     = 0.5;          // board edge to inner wall (north and south); RJ45 / USB-A reach into the south wall
inner_l = max(spk_l + 4, board + 12) + 2 * 9;   // inner length (x): the speaker plus a 9 mm screw post at each end
inner_w = max(spk_w + 4, board + 2 * gap);
board_x = 10;           // board's left edge from the inner west wall (clear of the screw post)
r       = 4;            // outer corner radius
base_h  = floor_t + post_h + board_t + max(rj45[2], usba[2]) + 4;   // base wall height: 4 mm of wall over the tallest port
                                    // (1.5 mm on the first print bowed up over the RJ45)
lid_h   = spk_d + 2 + 2;                                // lid: speaker depth + rib clearance + top
lip     = 2;            // the lid's inner lip that drops into the base
corner_post_d = 7;      // lid screws: M3 from the top, through the lid's posts into the base's (length: lid_h + 8 mm, ~M3 x 30)
$fn = 40;

ox = inner_l + 2 * wall; oy = inner_w + 2 * wall;
bz = floor_t + post_h;                     // board bottom face
screw_at = [[wall + 4.5, oy / 2], [ox - wall - 4.5, oy / 2]];   // the two lid screws, mid-width at the ends
function cx(bx) = wall + board_x + bx;     // board x -> case x
function cy(by) = wall + gap + (board - by);   // board y (0 = top edge) -> case y (south wall = 0)

module rbox(l, w, h, rr) { linear_extrude(h) offset(r = rr) offset(delta = -rr) square([l, w]); }

module base() {
    difference() {
        union() {
            difference() {
                rbox(ox, oy, base_h, r);
                translate([wall, wall, floor_t]) cube([inner_l, inner_w, base_h]);
            }
            for (h = [[hole_off, hole_off], [board - hole_off, hole_off], [hole_off, board - hole_off], [board - hole_off, board - hole_off]])
                translate([cx(h[0]), cy(h[1]), floor_t - 0.5]) cylinder(h = post_h + 0.5, d = post_d);
            for (c = screw_at) translate([c[0], c[1], floor_t - 0.5]) cylinder(h = base_h - floor_t + 0.5 - lip, d = corner_post_d);
        }
        for (h = [[hole_off, hole_off], [board - hole_off, hole_off], [hole_off, board - hole_off], [board - hole_off, board - hole_off]])
            translate([cx(h[0]), cy(h[1]), 0.6]) cylinder(h = post_h + floor_t, d = pilot_d);
        for (c = screw_at) translate([c[0], c[1], floor_t]) cylinder(h = base_h, d = 2.6);   // M3 self-tapping pilot
        top = bz + board_t;
        // north wall (board's top edge): USB-C above the board, microSD below it
        translate([cx(usbc[0]) - port_m, oy - wall - 1, top - port_m]) cube([usbc[1] - usbc[0] + 2 * port_m, wall + 2, usbc[2] + 2 * port_m]);
        for (b = btn) translate([cx(b) - btn_slot[0] / 2, oy - wall - 1, top + 1 - btn_slot[1] / 2]) cube([btn_slot[0], wall + 2, btn_slot[1]]);   // BOOT, RESET
        translate([cx(sd[0]) - port_m, oy - wall - 1, bz - sd[2] - port_m]) cube([sd[1] - sd[0] + 2 * port_m, wall + 2, sd[2] + port_m + 0.2]);
        // south wall (board's bottom edge): RJ45 and USB-A
        translate([cx(rj45[0]) - port_m, -1, top - 0.2]) cube([rj45[1] - rj45[0] + 2 * port_m, wall + 2, rj45[2] + port_m + 0.2]);
        translate([cx(usba[0]) - port_m, -1, top - 0.2]) cube([usba[1] - usba[0] + 2 * port_m, wall + 2, usba[2] + port_m + 0.2]);
        // vents in the long walls, beside the board (the empty end)
        for (x = [cx(board) + 8 : 5 : ox - wall - 10]) for (y = [-1, oy - wall - 1])
            translate([x, y, floor_t + 4]) cube([2.5, wall + 2, base_h - floor_t - 10]);
        // callsign on the outer +X end wall (readable from outside)
        if (callsign != "") translate([ox + 0.01, oy / 2, base_h / 2]) rotate([90, 0, 90]) mirror([0, 0, 1])
            linear_extrude(0.61) text(callsign, size = call_h, font = "Audiowide", halign = "center", valign = "center");
        // speaker wire / USB cable notch in the lip area is not needed: the speaker plugs onto the board's header
    }
}

module lid() {
    // printed top down: z = 0 is the lid's outer top face
    difference() {
        union() {
            rbox(ox, oy, 2, r);                                                    // top
            translate([0, 0, 0]) difference() {                                    // skirt
                rbox(ox, oy, lid_h - lip, r);
                translate([wall, wall, 2]) cube([inner_l, inner_w, lid_h]);
            }
            translate([wall + 0.3, wall + 0.3, lid_h - lip - 0.01]) difference() {  // lip into the base
                cube([inner_l - 0.6, inner_w - 0.6, lip]);
                translate([1.6, 1.6, -1]) cube([inner_l - 3.8, inner_w - 3.8, lip + 2]);
            }
            // lid posts over the base's corner posts (the screw runs through them)
            for (c = screw_at)
                translate([c[0], c[1], 0]) cylinder(h = lid_h, d = corner_post_d);
            // speaker ribs (speaker face on the lid's top, grille in front of it)
            sx = (ox - spk_l) / 2; sy = (oy - spk_w) / 2;
            for (p = [[sx - 2, sy - 2, spk_l + 4, 2], [sx - 2, sy + spk_w, spk_l + 4, 2], [sx - 2, sy, 2, spk_w], [sx + spk_l, sy, 2, spk_w]])
                translate([p[0], p[1], 1.5]) cube([p[2], p[3], 6]);
        }
        // grille over the speaker
        sx = (ox - spk_l) / 2; sy = (oy - spk_w) / 2;
        for (row = [0 : floor((spk_w - 8) / 5.4)]) for (col = [0 : floor((spk_l - 8) / 6.2)])
            translate([sx + 4 + col * 6.2 + (row % 2) * 3.1, sy + 4 + row * 5.4, -1]) cylinder(h = 4, r = 2.4, $fn = 6);
        // lid screw holes (countersunk from the top), over the base's corner posts
        for (c = screw_at) {
            translate([c[0], c[1], -1]) cylinder(h = lid_h + 2, d = 3.4);
            translate([c[0], c[1], -0.01]) cylinder(h = 1.8, d1 = 6.5, d2 = 3.4);
        }
        // wire notch in the speaker rib toward the board (speaker lead to the board's header)
        translate([(ox - spk_l) / 2 - 3, oy / 2 - 3, 1]) cube([4, 6, 8]);
    }
}

if (part == "base") base();
else if (part == "lid") lid();
else if (part == "both") { base(); translate([0, oy + 10, 0]) lid(); }
else if (part == "test_base")      // the board end, 12 mm high above the floor: posts, port walls (quick print)
    intersection() { base(); translate([-1, -1, -1]) cube([cx(board) + 6, oy + 2, base_h + 2]); }
else if (part == "test_lid")       // a strip of the lid: grille, rib and screw hole fit
    intersection() { lid(); translate([-1, -1, -1]) cube([30, oy + 2, lid_h + 2]); }
