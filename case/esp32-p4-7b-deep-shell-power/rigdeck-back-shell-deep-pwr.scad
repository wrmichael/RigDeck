// RigDeck back shell, deep version, with a power switch opening - for the Waveshare ESP32-P4-WIFI6-Touch-LCD-7B
// Remix of "Deep Back Shell for Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (RigDeck)" by Bruce (Printables 1941809,
// CC BY 4.0).
use <Audiowide-Regular.ttf>   // font file next to this file (logo/Audiowide-Regular.ttf in the RigDeck repo, OFL) Added 2026-12-26: sturdier screw posts (12 mm, flared, braced; one snapped at its base), and an opening in the +X (USB) wall for the board's own power switch ("Power button",
// item 12 on Waveshare's board layout), at the top-right corner, 10.68 mm from the top edge (Waveshare drawing). Its height (pwr_*) is NOT measured yet:
// print the fit-test piece (test_piece = true) first and move the opening to suit.
// Redrawn from Waveshare_7inusbotg.stl (same footprint, screw holes, recess and
// port cutouts), deepened to fit an LP103665 battery (65 x 36 x 10 mm) and the
// 45100 speaker (100 x 45 x ~21 mm) that ships with the board, with SD card access.
//
// Coordinates match the original STL: x in [-90.8, 84.2], y in [-35.2, 76.8],
// z = 0 at the back panel outer face, z = case_depth at the rim.
// The board/display seating (recess, port cutouts) is kept at the same distance
// from the rim as the original; the extra depth is added at the back.
//
// Print: rim up (back panel on the bed, open side up), per the user's practice.

// ---------------- parameters ----------------
case_depth   = 40;    // total depth (original shell: 18)
wall         = 2;     // side wall thickness
floor_t      = 2;     // back panel thickness
corner_r     = 7;     // outer corner radius
screw_bosses = true;  // bosses from back panel up to the board back at the 4 screw holes
                      // (turn off if your front piece has its own posts reaching the back)
boss_top_z   = 23.8;  // boss top height (lowered 4 mm 2026-12-03: screen sat 4 mm proud of the front flange)
boss_d       = 12;    // display mounting post outer diameter (10 in the original; a post snapped off at its base,
                      // 2026-12-26: 1.75 mm of wall round the 6.5 mm counterbore. 12 mm leaves 2.75 mm)
boss_flare_d = 18;    // the post widens to this at the floor ...
boss_flare_h = 4;     // ... over this height (no sharp corner where it broke)
boss_rib_h   = 8;     // four braces from the floor up the post
boss_rib_t   = 2;     // brace thickness
boss_rib_l   = 4;     // how far a brace reaches out past the flare
screw_hole_d = 3.0;   // through bore in posts / back panel
cbore_d      = 6.5;   // counterbore diameter (button-head screw head + driver clearance)
cbore_depth  = 20;    // counterbore depth from back panel outer face, into the post;
                      // leaves ~8 mm of post at the top so a short (8-12 mm) screw
                      // entering from the back can secure the front panel
sd_slot_x    = -2;    // TF card slot center x (moved 5 mm toward viewer's right from screen side, 2026-12-03 prototype check)
reset_hole_y = -14.7; // reset pushbutton hole center y, -X wall (was the 5x5 square cutout; made round 2026-12-08)
reset_hole_z = 27.5;  // reset hole center z (was 10..15 mm below rim, as the square hole)
reset_hole_d = 5;     // round reset hole diameter
gps_ant      = true;  // GPS antenna pocket in the +Y (top) wall inner face (GT-U7 option, added 2026-12-08)
gps_dep      = [37.5, 5, 15, 15];  // 15 x 15 mm pocket (x0, z0, w, h), centered over the battery recess (center x 45), low on the solid wall below the vent slots
gps_dep_depth = 1;    // 1 mm deep into the 2 mm wall
callsign     = "AC9HP"; // engraved 0.6 mm into the back panel's outer face in Audiowide ("" = none)
call_h       = 9;     // letter height
call_w       = 50;    // widest the callsign may be (mm, grille edge to screw holes): a longer one is drawn smaller
// Audiowide's width of each character at size 10 (measured), so a long callsign is drawn smaller to fit call_w
aw_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/-";
aw_w = [11.25, 10.88, 10.12, 11.0, 10.25, 9.88, 11.12, 11.38, 3.62, 9.88, 11.0, 9.88, 12.88, 11.38, 11.62, 11.0, 11.62,
        11.12, 10.62, 9.88, 11.25, 10.75, 13.62, 10.75, 10.62, 9.75, 12.5, 4.75, 10.25, 9.75, 10.5, 10.25, 10.12, 8.75,
        10.12, 10.12, 7.12, 7.75];
function aw_one(c) = let(k = search(c, aw_chars)) (len(k) > 0 && is_num(k[0])) ? aw_w[k[0]] : 13.6;
function aw_width(s, i = 0) = i >= len(s) ? 0 : aw_one(s[i]) + aw_width(s, i + 1);
call_xy      = [55, 8];  // centre on the back panel, clear of the grilles
hex_vents    = true;  // hex grille in back panel (speaker + vent band)
// power switch opening in the +X wall (board's own switch, below the USB-C ports) - POSITION TO BE MEASURED
pwr_switch   = true;
pwr_y        = -14;   // opening centre along the wall (y, same axis as usbA[]): 10.68 mm from the board's top edge (Waveshare drawing), top-right corner, above the USB ports
pwr_z        = 29;    // opening centre height (z): the same height as the USB slot (z 25..33); not measured
// The switch is worked by a separate slider (part = "slider"): a plate that runs in a track on the inside of the
// wall, a ridged nub through a slot to the outside, and a riser with a fork that reaches in to the switch's lever.
sw_travel    = 3;     // GUESS: the switch lever's travel along the wall (y)
sw_reach     = 4;     // GUESS: from the wall's inner face to the lever tip (how far the riser reaches in)
sw_lever     = [1.6, 2.0];  // GUESS: lever size (along the wall, height): the fork's gap is this + 0.4
stem         = [4, 3];      // nub through the wall slot (along y, height z)
plate        = [16, 11, 1.6];   // slider plate (along y, height z, thickness)
pwr_r        = 1;     // slot corner radius
part         = "shell";   // "shell", "slider" or "both" (the shell with the slider beside it, one plate)
test_piece   = false; // true = only the +X end of the shell (USB slot + power switch opening), a short fit-test print

// ---------------- fixed geometry (measured from the original STL / board) ----------------
ox0 = -90.8; ox1 = 84.2; oy0 = -35.2; oy1 = 76.8;          // outer footprint (175 x 112; -X side widened 3 mm 2026-12-08 so the right-side bezel is 5 mm)
recess = [-85.8, -26.2, 79.2, 73.8];                        // display recess x0,y0,x1,y1
recess_depth = 3;                                           // recess ledge below rim
recess_r = 1;                                               // recess corner radius (nearly square, so the display seats from the bezel side)
screw_holes = [[-80.8,-21.2],[-80.8,67.8],[75.2,-20.2],[75.2,68.8]];  // dia 3.0
// port cutouts, z measured down from the rim (rim-relative, as in the original)
usbA = [14.8, 67.8, 7, 15];    // +X wall: y0,y1, z_top_below_rim, z_bot_below_rim (his USB-A access; y0 extended 2026-12-04 so slot reaches 62 mm from +Y edge, was 59)
usbA_step_len = 20;           // from the slot's left (low-y) edge, the bottom is cut deeper for this length
usbA_step_extra = 2;          // extra bottom depth over that length (total slot depth there = 10 mm)
usbA_step_blend = 6;          // length over which the deeper bottom ramps back up to the main slot bottom

// battery pocket (LP103665: 65 x 36 x 10, over the board's reserved battery area)
batt = [25, -4, 65, 63];       // pocket inner x0,y0,x1,y1 (40 x 67)
// speaker pocket (45100: 100 x 45 x ~21)
spk  = [-76, -14, 24, 31];     // pocket inner x0,y0,x1,y1 (100 x 45)

$fn = 48;

// ---------------- helpers ----------------
module rrect(x0, y0, x1, y1, r) {
    hull() for (x = [x0+r, x1-r]) for (y = [y0+r, y1-r]) translate([x, y]) circle(r);
}
module rprism(x0, y0, x1, y1, r, z0, z1) {
    translate([0, 0, z0]) linear_extrude(z1 - z0) rrect(x0, y0, x1, y1, r);
}
// rounded rectangular hole through an X-facing wall, spanning world x in [x, x+10]
module xhole(x, y0, y1, z0, z1, r) {
    translate([x, 0, 0]) rotate([0, 90, 0]) linear_extrude(10)
        hull() for (yy = [y0+r, y1-r]) for (zz = [z0+r, z1-r]) translate([-zz, yy]) circle(r);
}
// rounded rectangular hole through a Y-facing wall, spanning world y in [y, y+10]
module yhole(y, x0, x1, z0, z1, r) {
    translate([0, y, 0]) rotate([-90, 0, 0]) linear_extrude(10)
        hull() for (xx = [x0+r, x1-r]) for (zz = [z0+r, z1-r]) translate([xx, -zz]) circle(r);
}
module hexhole(x, y, r) {
    translate([x, y, -1]) linear_extrude(floor_t + 2) circle(r, $fn = 6);
}
module hexgrid(x0, y0, x1, y1, ex0 = 999, ey0 = 999, ex1 = -999, ey1 = -999) {
    pitch_x = 6.2; pitch_y = 5.4;
    for (row = [0 : floor((y1 - y0) / pitch_y)])
        for (col = [0 : floor((x1 - x0) / pitch_x)]) {
            x = x0 + col * pitch_x + (row % 2) * pitch_x / 2;
            y = y0 + row * pitch_y;
            if (x < x1 && !(x > ex0 && x < ex1 && y > ey0 && y < ey1)) hexhole(x, y, 2.6);
        }
}
module rib_rect(x0, y0, x1, y1, w, z1) {   // 4 low walls forming a pocket, sunk 1mm into the floor, up to z1
    translate([x0-w, y0-w, floor_t-1]) cube([x1-x0+2*w, w, z1-floor_t+1]);
    translate([x0-w, y1,   floor_t-1]) cube([x1-x0+2*w, w, z1-floor_t+1]);
    translate([x0-w, y0,   floor_t-1]) cube([w, y1-y0, z1-floor_t+1]);
    translate([x1,   y0,   floor_t-1]) cube([w, y1-y0, z1-floor_t+1]);
}

// ---------------- shell ----------------
module shell() {
difference() {
    union() {
        difference() {
            // outer body
            rprism(ox0, oy0, ox1, oy1, corner_r, 0, case_depth);
            // main cavity (below the recess ledge)
            rprism(ox0+wall, oy0+wall, ox1-wall, oy1-wall, corner_r-wall, floor_t, case_depth-recess_depth);
            // display recess (top 3 mm)
            rprism(recess[0], recess[1], recess[2], recess[3], recess_r, case_depth-recess_depth, case_depth+1);
            // +X wall: USB-A access cutout (kept from the original, rim-relative)
            xhole(ox1-5, usbA[0], usbA[1], case_depth-usbA[3], case_depth-usbA[2], 2);
            // USB-A slot: deeper bottom for the first usbA_step_len from the left edge,
            // squared off where it meets the main (USB-C) opening with the same
            // 1.5 mm corner radius as the SD slot
            xhole(ox1-5, usbA[0], usbA[0]+usbA_step_len,
                  case_depth-usbA[3]-usbA_step_extra, case_depth-usbA[2], 1.5);
            // +X wall: power switch opening (below the USB-C ports)
            if (pwr_switch)   // slot for the slider's nub: the nub's length plus the travel
                xhole(ox1-5, pwr_y-(stem[0]+sw_travel)/2-0.3, pwr_y+(stem[0]+sw_travel)/2+0.3, pwr_z-stem[1]/2-0.3, pwr_z+stem[1]/2+0.3, pwr_r);
            // -X wall: round reset-button hole, 5 mm dia, centered where the
            // original 5x5 square cutout was (y -14.7, z 27.5)
            translate([ox0-5, reset_hole_y, reset_hole_z]) rotate([0, 90, 0]) cylinder(h = 10, d = reset_hole_d);
            // +Y wall: SD (TF) card access slot, 20 x 10 mm
            yhole(oy1-5, sd_slot_x-10, sd_slot_x+10, 21.5, 31.5, 1.5);
            // +Y wall: vent slots (as original, rim-relative z 3..15 below rim),
            // kept clear of the SD slot so the wall around it stays solid
            for (x = [-80 : 4.1 : 76])
                if (x+2.7 < sd_slot_x-15 || x > sd_slot_x+15)
                    translate([x, oy1-5, case_depth-15]) cube([2.7, 10, 12]);
            // back panel: speaker grille + vent band (hex holes)
            if (hex_vents) {
                hexgrid(spk[0]+3, spk[1]+3, spk[2]-3, spk[3]-3);          // over the speaker
                hexgrid(ox0+8, 49, ox1-8, 61, -13.3, 42, 6.7, 69);        // vent band (as original, clear of centered keyhole)
                if (callsign != "") translate([call_xy[0], call_xy[1], -0.01]) mirror([1, 0, 0])
                    linear_extrude(0.61) text(callsign, size = min(call_h, call_w * 10 / max(1, aw_width(callsign))), font = "Audiowide", halign = "center", valign = "center");
            }
            // keyhole (wall mount), centered horizontally (x = -3.3, footprint
            // center; moved from x = -50 on 2026-12-19 so it hangs level),
            // kept high at y = 50 clear of the speaker: circle + slot toward +Y
            translate([-3.3, 50, -1]) cylinder(h = floor_t+2, d = 12);
            translate([-3.3-2.75, 50, -1]) cube([5.5, 16.6, floor_t+2]);
            // GPS antenna pocket (GT-U7 option): 15 x 15 x 1 mm depression in the
            // inside face of the +Y (top) wall, centered over the battery recess,
            // low on the solid wall below the vent slots
            if (gps_ant)
                translate([gps_dep[0], oy1-wall-0.5, gps_dep[1]])
                    cube([gps_dep[2], gps_dep_depth+0.5, gps_dep[3]]);
        }
        // screw bosses (added after the cavity cut)
        if (screw_bosses) for (p = screw_holes) translate([p[0], p[1], floor_t-1]) {
            cylinder(h = boss_top_z - floor_t + 1, d = boss_d);
            cylinder(h = boss_flare_h + 1, d1 = boss_flare_d, d2 = boss_d);          // flared base
            // braces on the diagonals, except the one pointing into the case (it would reach the speaker pocket)
            for (a = [45 : 90 : 315]) if (cos(a - atan2(20.8 - p[1], -3.3 - p[0])) < 0.9) rotate([0, 0, a])
                hull() {
                    translate([0, -boss_rib_t/2, 0]) cube([boss_flare_d/2 + boss_rib_l, boss_rib_t, 1]);
                    translate([0, -boss_rib_t/2, 0]) cube([boss_d/2, boss_rib_t, boss_rib_h + 1]);
                }
        }
        // the slider's track on the inside of the +X wall: two rails with lips over the plate's edges,
        // open at both ends (slide the slider in from the end before the board goes in)
        if (pwr_switch) for (sgn = [-1, 1]) {
            xi = ox1 - wall; L = plate[0] + sw_travel + 6; g = plate[2] + 0.4; hz = plate[1] / 2 + 0.3;
            translate([xi - g - 1.4, pwr_y - L/2, sgn > 0 ? pwr_z + hz : pwr_z - hz - 2]) cube([g + 1.4 + 0.01, L, 2]);
            translate([xi - g - 1.4, pwr_y - L/2, sgn > 0 ? pwr_z + hz - 1.5 : pwr_z - hz]) cube([1.4, L, 1.5]);
        }
        // speaker pocket ribs (speaker face sits on the back panel, grille below)
        rib_rect(spk[0], spk[1], spk[2], spk[3], 2, 8);
        // battery pocket ribs
        rib_rect(batt[0], batt[1], batt[2], batt[3], 2, 6);
    }
    // screw holes through back panel (+ bosses), counterbored at the back panel
    // for a button-head screw entering from the back
    for (p = screw_holes) {
        translate([p[0], p[1], -1]) cylinder(h = case_depth + 2, d = screw_hole_d);
        translate([p[0], p[1], -1]) cylinder(h = cbore_depth + 1, d = cbore_d);
    }
    // wire notches in pocket ribs
    translate([-54, spk[1]-2.1, floor_t]) cube([4, 2.2, 6.1]);        // speaker wires -> SPK header (-Y side)
    translate([40, batt[1]-2.1, floor_t]) cube([4, 2.2, 4.1]);        // battery wires -> BAT connector (-Y side)
}
}

// the slider, printed lying on its plate's outer face: plate, nub (comes out through the wall by 1.5 mm, ridged)
// and the riser with a fork around the switch lever
module slider() {
    g = sw_lever[0] + 0.4;
    translate([-plate[0]/2, -plate[1]/2, 0]) cube([plate[0], plate[1], plate[2]]);
    // nub on the outer face (z < 0 here): wall thickness + 1.5 mm out, three ridges
    translate([-stem[0]/2, -stem[1]/2, -(wall + 1.5)]) cube([stem[0], stem[1], wall + 1.5]);
    for (i = [-1, 0, 1]) translate([i * 1.3 - 0.3, -stem[1]/2 - 0.01, -(wall + 1.9)]) cube([0.6, stem[1] + 0.02, 0.5]);
    // riser: two fingers from the inner face, the gap between them takes the lever
    for (sgn = [-1, 1]) translate([sgn > 0 ? g/2 : -g/2 - 1.6, -(sw_lever[1] + 2)/2, plate[2]])
        cube([1.6, sw_lever[1] + 2, sw_reach - 0.4 + 0.5]);
}

if (part == "slider") translate([0, 0, plate[1] / 2]) rotate([90, 0, 0]) slider();   // printed on its long edge: no overhangs
else if (part == "both") { shell(); translate([0, oy0 - 12, plate[1] / 2]) rotate([90, 0, 0]) slider(); }   // one plate: the slider beside the shell
else if (test_piece)   // the +X end only: 14 mm of the wall with the USB slot and the power switch opening, on its back
    intersection() { shell(); translate([ox1-14, oy0-1, -1]) cube([15, oy1-oy0+2, case_depth+2]); }
else shell();
