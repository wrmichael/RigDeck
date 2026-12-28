// RigDeck case for the Waveshare ESP32-P4-NANO (50 x 50 mm, ESP32-C6 Wi-Fi), with a small speaker beside the board.
// Two parts: the base (board on four posts, port openings, speaker pocket with a grille in the floor) and a flat
// lid that snaps on (four tabs with a bead that click into a groove inside the base's walls; no screws).
// Board measurements from Waveshare's dimension drawing; changes from the first print (2026-12-26) noted below.
// Values marked GUESS are not on the drawing: print the test parts first (part = "test_base" / "test_lid").
//
// Board coordinates (as the drawing's front view): bx 0..50 left to right, by 0..50 top to bottom;
// top edge = USB-C, bottom edge = RJ45 + USB-A. In the case the board's top edge faces the +Y ("north") wall.

use <Audiowide-Regular.ttf>   // font file next to this file (OFL)
callsign = "AC9HP";    // engraved 0.6 mm into the lid's top in Audiowide ("" = none)
call_h = 9;
call_w = 49;            // widest the callsign may be (mm, across the lid): a longer one is drawn smaller
// Audiowide's width of each character at size 10 (measured), so a long callsign is drawn smaller to fit call_w
aw_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-";
aw_w = [11.25, 10.88, 10.12, 11.0, 10.25, 9.88, 11.12, 11.38, 3.62, 9.88, 11.0, 9.88, 12.88, 11.38, 11.62, 11.0, 11.62,
        11.12, 10.62, 9.88, 11.25, 10.75, 13.62, 10.75, 10.62, 9.75, 12.5, 4.75, 10.25, 9.75, 10.5, 10.25, 10.12, 8.75,
        10.12, 10.12, 7.12, 7.75];
function aw_one(c) = let(k = search(c, aw_chars)) (len(k) > 0 && is_num(k[0])) ? aw_w[k[0]] : 13.6;
function aw_width(s, i = 0) = i >= len(s) ? 0 : aw_one(s[i]) + aw_width(s, i + 1);
part = "base";         // "base", "lid", "both" (side by side), "test_base" (board end), "test_lid" (one end of the lid),
                       // "test_speaker" (the speaker pocket with its clips)

// ---------------- board ----------------
board     = 50;
board_t   = 1.6;        // GUESS: PCB thickness
hole_off  = 2.45;       // hole centres from the edges (drawing)
pilot_d   = 2.1;        // board_hold = "screws": M2.5 self-tapping screws into the posts
board_hold = "clips";   // "clips": the board snaps in (pins in its holes, two clips on one side, two lips on the other);
                        // "screws": four M2.5 screws into the posts, as before
pin_d     = 1.9;        // pins through the board's mounting holes (2.3 was too thick on the first print: Wayne broke them off)
clip_by   = [14, 36];   // along the board's east and west edges (board y), where the clips and lips hold it
clip_w    = 6;          // clip / lip width along the edge
clip_t    = 0.7;        // clip thickness (it flexes away from the board as the board goes in; 1.0 was too stiff, first print)
clip_gap  = 0.4;        // clip to the board's edge (0.15 on the first print: too tight)
clip_lip  = 0.4;        // how far the clip's hook and the wall's lip reach over the board's edge
post_h    = 5;          // board bottom above the floor (microSD socket and parts underneath)
post_d    = 6;

// ports, in board coordinates (x along the edge, from the left), heights above the board's top face
usbc   = [20.52, 29.48, 3.4];       // drawing: 20.52 from each side; height GUESS 3.4 (fitted on the first print)
rj45   = [5.5, 22.5, 13.6];         // x from the drawing's picture; fitted on the first print
usba   = [23.3, 30.3, 15.0];        // stands on its side (tongue upright, first print): about 14.5 high
btn    = [35.5, 41.3];              // BOOT and RESET push out of the board's top edge (5.80 apart on the drawing)
btn_slot = [5, 3];                  // slot for a pin (width along the wall, height)
sd     = [6.51, 21.0, 2.2];         // underside; 6.51 from the edge (drawing); fitted on the first print
port_m = 1.0;                       // clearance round each port opening

// ---------------- speaker (on the floor beside the board, facing down onto a grille) ----------------
spk = [27, 21, 15];     // GUESS from Wayne's photo of the printed case (2026-12-27, against the 50 mm board): across (x),
                        // along (y), depth; the first guess (28 x 40) left it loose. Measure yours and set it here.
spk_t = 5.5;            // GUESS: the speaker's thickness; the clips' hooks catch its top edge at this height
spk_gap = 0.9;          // clearance round the speaker in its pocket (0.4: it almost fitted, first print)
spk_clip_w = 8;         // two clips, in the middle of the long sides, that flex out and click over the speaker

// ---------------- case ----------------
wall    = 2;
floor_t = 2;
feet_h  = 0;            // printed feet under the floor (1.5 before 2026-12-28): with them only the feet touch the bed
                        // and the floor prints over air (rough, even with supports: Wayne's print). 0 = the floor
                        // lies on the bed; stick four rubber feet on the marks (they also lift the grille off the table)
pad_d   = 10;           // the marks for stick-on rubber feet: shallow round recesses in the floor's outer face
pad_t   = 0.4;
gap     = 0.5;          // board edge to the inner walls
board_x = 1;            // board's left edge from the inner west wall
mid     = 3;            // space between the board and the speaker pocket (the speaker lead runs here)
inner_l = board_x + board + mid + spk[0] + 2 * spk_gap + 2.5;
inner_w = board + 2 * gap;
r       = 4;
base_h  = floor_t + post_h + board_t + max(rj45[2], usba[2]) + 4;   // 4 mm of wall over the tallest port
                                    // (1.5 mm on the first print bowed up over the RJ45)
lid_t   = 2.4;          // lid plate
// snap: a groove inside the base walls near the rim, tabs on the lid with a bead that clicks into it
snap_z   = 2.0;         // groove centre below the rim
snap_d   = 0.6;         // groove depth into the wall / bead height
tab_t    = 1.4;         // tab thickness (it flexes)
tab_l    = 18;          // tab length along the wall
tab_h    = snap_z + 1.6;// tab height below the plate
fit      = 0.25;        // clearance between the tabs and the walls
$fn = 40;

ox = inner_l + 2 * wall; oy = inner_w + 2 * wall;
bz = floor_t + post_h;                        // board bottom face
function cx(bx) = wall + board_x + bx;        // board x -> case x
function cy(by) = wall + gap + (board - by);  // board y (0 = top edge) -> case y (south wall = 0)
spx0 = wall + board_x + board + mid;           // speaker pocket, inside
spy0 = (oy - spk[1]) / 2 - spk_gap;
feet_at = [[7, 7], [ox - 7, 7], [7, oy - 7], [ox - 7, oy - 7]];   // feet / rubber-foot marks
holes = [[hole_off, hole_off], [board - hole_off, hole_off], [hole_off, board - hole_off], [board - hole_off, board - hole_off]];
tabs = [[ox * 0.3, 0], [ox * 0.7, 0], [ox * 0.3, 1], [ox * 0.7, 1]];   // x centre, side (0 south, 1 north)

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
            if (board_hold == "clips") {
                // pins through the board's holes (the board cannot slide), pointed so it finds them
                for (h = holes) translate([cx(h[0]), cy(h[1]), bz - 0.01]) {
                    cylinder(h = board_t + 0.3, d = pin_d);
                    translate([0, 0, board_t + 0.3]) cylinder(h = 0.8, d1 = pin_d, d2 = pin_d - 1.0);
                }
                // east edge (toward the speaker): two clips standing up from the floor, a hook over the board's edge
                for (b = clip_by) translate([cx(board) + clip_gap, cy(b) - clip_w / 2, floor_t - 0.5]) {
                    cube([clip_t, clip_w, bz - floor_t + 0.5 + board_t + 0.15 + 1.2]);
                    // hook: flat underneath (holds the board), sloped on top (the board pushes the clip aside)
                    translate([0, 0, bz - floor_t + 0.5 + board_t + 0.15]) hull() {
                        translate([-(clip_gap + clip_lip), 0, 0]) cube([clip_gap + clip_lip + 0.01, clip_w, 0.4]);
                        translate([0, 0, 1.19]) cube([0.01, clip_w, 0.01]);
                    }
                }
                // west edge: two fixed lips on the wall; the board goes in west edge first, under them
                for (b = clip_by) translate([wall - 0.01, cy(b) - clip_w / 2, bz + board_t + 0.15])
                    hull() {
                        cube([board_x + clip_lip + 0.01, clip_w, 0.6]);
                        translate([0, 0, 1.6]) cube([0.01, clip_w, 0.01]);
                    }
            }
            // speaker pocket: a low wall round it (the speaker lies face down on the grille)
            translate([spx0 - 1.2, spy0 - 1.2, floor_t - 0.5]) {
                W = spk[0] + 2 * spk_gap; L = spk[1] + 2 * spk_gap;
                difference() {
                    cube([W + 2.4, L + 2.4, 4.5]);
                    translate([1.2, 1.2, -1]) cube([W, L, 7]);
                    translate([-1, 1.2 + L / 2 - 2, 2]) cube([3, 4, 5]);       // notch for the lead, toward the board
                    // the wall cut away round each clip (0.6 mm slots), so the clip can flex
                    for (y = [-1, L + 1.2]) translate([1.2 + W / 2 - spk_clip_w / 2 - 0.6, y, 0.5]) cube([spk_clip_w + 1.2, 2.2, 5]);
                }
                // the clips: standing from the floor, a hook over the speaker's top edge, sloped on top so it pushes in
                for (side = [0, 1]) translate([1.2 + W / 2 - spk_clip_w / 2, side ? L + 1.2 : 0, 0]) {
                    cube([spk_clip_w, 1.2, 0.5 + spk_t + 2.2]);
                    translate([0, side ? 0 : 1.2, 0.5 + spk_t + 0.15]) hull() {
                        cube([spk_clip_w, 0.01, 1.8]);
                        translate([0, side ? -0.8 : 0.8 - 0.01, 0]) cube([spk_clip_w, 0.01, 0.6]);
                    }
                }
            }
            // feet (only when feet_h > 0)
            if (feet_h > 0) for (p = feet_at) translate([p[0], p[1], -feet_h]) cylinder(h = feet_h + 0.01, d = 8);
        }
        // marks for stick-on rubber feet
        if (feet_h == 0) for (p = feet_at) translate([p[0], p[1], -0.01]) cylinder(h = pad_t + 0.01, d = pad_d);
        if (board_hold == "screws") for (h = holes) translate([cx(h[0]), cy(h[1]), 0.6]) cylinder(h = post_h + floor_t, d = pilot_d);
        top = bz + board_t;
        // north wall (board's top edge): USB-C above the board, BOOT / RESET slots, microSD below the board
        translate([cx(usbc[0]) - port_m, oy - wall - 1, top - port_m]) cube([usbc[1] - usbc[0] + 2 * port_m, wall + 2, usbc[2] + 2 * port_m]);
        for (b = btn) translate([cx(b) - btn_slot[0] / 2, oy - wall - 1, top + 1 - btn_slot[1] / 2]) cube([btn_slot[0], wall + 2, btn_slot[1]]);
        translate([cx(sd[0]) - port_m, oy - wall - 1, bz - sd[2] - port_m]) cube([sd[1] - sd[0] + 2 * port_m, wall + 2, sd[2] + port_m + 0.2]);
        // south wall (board's bottom edge): RJ45 and USB-A
        translate([cx(rj45[0]) - port_m, -1, top - 0.2]) cube([rj45[1] - rj45[0] + 2 * port_m, wall + 2, rj45[2] + port_m + 0.2]);
        translate([cx(usba[0]) - port_m, -1, top - 0.2]) cube([usba[1] - usba[0] + 2 * port_m, wall + 2, usba[2] + port_m + 0.2]);
        // speaker grille in the floor
        for (row = [0 : floor((spk[1] - 6) / 5.2)]) for (col = [0 : floor((spk[0] - 6) / 6)])
            translate([spx0 + spk_gap + 3 + col * 6 + (row % 2) * 3, spy0 + spk_gap + 3 + row * 5.2, -feet_h - 1])
                cylinder(h = floor_t + feet_h + 2, r = 2.2, $fn = 6);
        // snap groove inside the long walls, under each tab
        for (t = tabs) translate([t[0] - tab_l / 2 - 1, t[1] ? oy - wall - 0.01 : wall - snap_d, base_h - snap_z - 0.6])
            cube([tab_l + 2, snap_d + 0.01, 1.2]);
    }
}

module lid() {
    // printed top face down: z = 0 is the lid's outer top face
    difference() {
        union() {
            rbox(ox, oy, lid_t, r);
            for (t = tabs) {
                y0 = t[1] ? oy - wall - fit - tab_t : wall + fit;
                translate([t[0] - tab_l / 2, y0, lid_t - 0.01]) cube([tab_l, tab_t, tab_h]);
                // bead on the outside of the tab, at the groove's height
                translate([t[0] - tab_l / 2 + 1, t[1] ? oy - wall - fit : wall + fit - snap_d, lid_t + snap_z - 0.5])
                    cube([tab_l - 2, snap_d, 1.0]);
            }
            // locating ribs at the ends (keep the lid from sliding along)
            for (x = [wall + fit, ox - wall - fit - 1.2]) translate([x, oy / 2 - 10, lid_t - 0.01]) cube([1.2, 20, 2]);
        }
        // vent slots over the board
        for (i = [0 : 6]) translate([cx(8) + i * 5.5, wall + 10, -1]) cube([2.2, inner_w - 20, lid_t + 2]);
        // callsign over the speaker end, read from above (the lid prints face down: mirrored here)
        if (callsign != "") translate([spx0 + spk[0] / 2 + spk_gap, oy / 2, -0.01]) mirror([1, 0, 0]) rotate([0, 0, 90])
            linear_extrude(0.61) text(callsign, size = min(call_h, spk[0] - 6, call_w * 10 / max(1, aw_width(callsign))), font = "Audiowide", halign = "center", valign = "center");
    }
}

if (part == "base") base();
else if (part == "lid") lid();
else if (part == "both") { base(); translate([0, oy + 10, -feet_h]) lid(); }   // one plate: both on the bed, 10 mm apart
else if (part == "test_base")   // the board end: posts, every port opening, one snap groove
    intersection() { base(); translate([-1, -1, -feet_h - 1]) cube([cx(board) + 4, oy + 2, base_h + feet_h + 2]); }
else if (part == "test_speaker")   // the speaker pocket and its clips only, to try the fit
    intersection() { base(); translate([spx0 - 3, spy0 - 3, -feet_h - 1]) cube([spk[0] + 2 * spk_gap + 6, spk[1] + 2 * spk_gap + 6, 20]); }
else if (part == "test_lid")    // one end of the lid with two tabs, to try the snap in the test base
    intersection() { lid(); translate([-1, -1, -1]) cube([ox * 0.3 + tab_l / 2 + 3, oy + 2, 20]); }
